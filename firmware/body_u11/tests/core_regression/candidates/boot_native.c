#include "boot_native.h"
#include "shutdown_bus.h"
#define WORDS (BOOT_PAGE_BYTES/4u)
#define MAGIC 0x544f424du
static bool blank(const volatile uint32_t *p){
    for(unsigned i=0;i<WORDS;++i)if(p[i]!=UINT32_MAX)return false;
    return true;
}
boot_result boot_native_next(boot_store_ops o,const volatile uint32_t *store,uint32_t *epoch){
    if(epoch)*epoch=0;
    if(!epoch||!store||!o.program64||!o.erase_page)return BOOT_IO;
    bool valid[2]={false};uint32_t bases[2]={0};
    for(unsigned page=0;page<2;++page){
        const volatile uint32_t *p=store+page*WORDS;
        uint32_t h[4]={p[0],p[1],p[2],p[3]};
        if((h[0]&h[1]&h[2]&h[3])==UINT32_MAX){if(!blank(p))return BOOT_CORRUPT;}
        else{
            if(h[1]!=~h[0]||h[2]!=sd_crc32c((const uint8_t *)h,8)||h[3]!=MAGIC)return BOOT_CORRUPT;
            valid[page]=true;bases[page]=h[0];
        }
    }
    if(!valid[0]&&!valid[1])return BOOT_UNPROVISIONED;
    unsigned active=valid[1]&&(!valid[0]||bases[1]>bases[0])?1u:0u;
    if(valid[0]&&valid[1]){
        uint32_t other=bases[1u-active];
        if(other>UINT32_MAX-BOOT_SLOTS||bases[active]!=other+BOOT_SLOTS)return BOOT_CORRUPT;
    }
    const volatile uint32_t *p=store+active*WORDS;unsigned next=0;
    for(unsigned slot=0;slot<BOOT_SLOTS;++slot){
        if((p[4+slot*2]&p[5+slot*2])!=UINT32_MAX)next=slot+1;
    }
    uint32_t base=bases[active];
    if(next>=BOOT_SLOTS){
        if(base>UINT32_MAX-2u*BOOT_SLOTS)return BOOT_EXHAUSTED;
        active=1u-active;p=store+active*WORDS;base+=BOOT_SLOTS;next=0;
        uint32_t h[4]={base,~base,0,MAGIC};h[2]=sd_crc32c((const uint8_t *)h,8);
        if(!o.erase_page(o.user,active)||!blank(p)||
           !o.program64(o.user,active*BOOT_PAGE_BYTES,(uint64_t)h[1]<<32|h[0])||
           !o.program64(o.user,active*BOOT_PAGE_BYTES+8,(uint64_t)h[3]<<32|h[2]))return BOOT_IO;
        for(unsigned i=0;i<4;++i)if(p[i]!=h[i])return BOOT_IO;
    }
    if(base>UINT32_MAX-next-1u)return BOOT_EXHAUSTED;
    uint32_t at=active*BOOT_PAGE_BYTES+BOOT_HEADER_BYTES+next*8u;
    if(!o.program64(o.user,at,0)||p[4+next*2]||p[5+next*2])return BOOT_IO;
    *epoch=base+next+1u;return BOOT_OK;
}
