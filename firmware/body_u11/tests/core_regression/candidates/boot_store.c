#include "boot_store.h"
#include "shutdown_bus.h"
#include <string.h>
#define BOOT_MAGIC 0x544f424du
static uint32_t get32(const uint8_t *p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static void put32(uint8_t *p,uint32_t n){for(unsigned i=0;i<4;++i)p[i]=(uint8_t)(n>>(8*i));}
static uint64_t get64(const uint8_t *p){uint64_t n=0;for(unsigned i=0;i<8;++i)n|=(uint64_t)p[i]<<(8*i);return n;}
static bool all_ff(const uint8_t *p,unsigned n){while(n--)if(*p++!=0xffu)return false;return true;}
static bool ops_valid(boot_store_ops *o){return o->read&&o->program64&&o->erase_page;}
static bool page_blank(boot_store_ops *o,unsigned page,bool *blank){
    uint8_t p[8];*blank=true;
    for(unsigned i=0;i<BOOT_PAGE_BYTES;i+=8){if(!o->read(o->user,page*BOOT_PAGE_BYTES+i,p,8))return false;if(!all_ff(p,8))*blank=false;}
    return true;
}
static bool write_header(boot_store_ops *o,unsigned page,uint32_t base){
    uint8_t p[16],check[16];put32(p,base);put32(p+4,~base);put32(p+8,sd_crc32c(p,8));put32(p+12,BOOT_MAGIC);
    uint32_t at=page*BOOT_PAGE_BYTES;
    return o->program64(o->user,at,get64(p))&&o->program64(o->user,at+8,get64(p+8))&&
        o->read(o->user,at,check,16)&&memcmp(p,check,16)==0;
}
boot_result boot_store_provision(boot_store_ops o,bool authorized){
    if(!authorized||!ops_valid(&o))return BOOT_IO;
    for(unsigned page=0;page<2;++page){bool blank;if(!page_blank(&o,page,&blank))return BOOT_IO;if(!blank)return BOOT_NOT_BLANK;}
    return write_header(&o,0,0)?BOOT_OK:BOOT_IO;
}
boot_result boot_store_next(boot_store_ops o,uint32_t *epoch){
    if(epoch)*epoch=0;
    if(!epoch||!ops_valid(&o))return BOOT_IO;
    uint32_t base[2]={0};bool valid[2]={false},blank[2]={false};
    for(unsigned page=0;page<2;++page){
        uint8_t h[16];if(!o.read(o.user,page*BOOT_PAGE_BYTES,h,16))return BOOT_IO;
        if(all_ff(h,16)){
            if(!page_blank(&o,page,&blank[page]))return BOOT_IO;
            if(!blank[page])return BOOT_CORRUPT;
        }else{
            base[page]=get32(h);
            valid[page]=get32(h+4)==~base[page]&&get32(h+8)==sd_crc32c(h,8)&&get32(h+12)==BOOT_MAGIC;
            if(!valid[page])return BOOT_CORRUPT; // conservative: never guess a lost epoch
        }
    }
    if(!valid[0]&&!valid[1])return BOOT_UNPROVISIONED;
    unsigned active=valid[1]&&(!valid[0]||base[1]>base[0])?1u:0u;
    if(valid[0]&&valid[1]){
        unsigned other=1u-active;
        if(base[other]>UINT32_MAX-BOOT_SLOTS||base[active]!=base[other]+BOOT_SLOTS)return BOOT_CORRUPT;
    }
    int last=-1;
    for(unsigned slot=0;slot<BOOT_SLOTS;++slot){
        uint8_t p[8];if(!o.read(o.user,active*BOOT_PAGE_BYTES+BOOT_HEADER_BYTES+slot*8,p,8))return BOOT_IO;
        // Any partially programmed slot is consumed; never reprogram an ECC word.
        if(!all_ff(p,8))last=(int)slot;
    }
    unsigned next=(unsigned)(last+1);
    if(next>=BOOT_SLOTS){
        if(base[active]>UINT32_MAX-2u*BOOT_SLOTS)return BOOT_EXHAUSTED;
        unsigned other=1u-active;bool erased;
        if(!o.erase_page(o.user,other)||!page_blank(&o,other,&erased)||!erased)return BOOT_IO;
        uint32_t new_base=base[active]+BOOT_SLOTS;
        if(!write_header(&o,other,new_base))return BOOT_IO;
        active=other;base[active]=new_base;next=0;
    }
    if(base[active]>UINT32_MAX-next-1u)return BOOT_EXHAUSTED;
    uint32_t at=active*BOOT_PAGE_BYTES+BOOT_HEADER_BYTES+next*8;
    uint8_t p[8];
    if(!o.program64(o.user,at,0)||!o.read(o.user,at,p,8))return BOOT_IO;
    for(unsigned i=0;i<8;++i)if(p[i])return BOOT_IO;
    *epoch=base[active]+next+1u;return BOOT_OK;
}
