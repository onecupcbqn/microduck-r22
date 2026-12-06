#include "boot_native.h"
#include "shutdown_bus.h"
#include "voltage_control.h"
#define WORDS (BOOT_PAGE_BYTES/4u)
#define MAGIC 0x544f424du
#define VALUE_MASK 0x3fffu
/* scan() returns the consumed slot count and whether a valid rail record exists. */
#define SCAN_TAGGED (1u<<8)
_Static_assert(BOOT_SLOTS<SCAN_TAGGED, "slot count must fit below the tag bit");
/* Bind records to their slot generation as well as their data. */
static uint32_t code(uint32_t epoch,uint16_t mv){return 0x80000000u|(epoch<<14)|mv;}

static bool blank(const volatile uint32_t *p,unsigned n){
    while(n--)if(*p++!=UINT32_MAX)return false;
    return true;
}

static bool rail_value(uint32_t v){return v>=7000 && v<=VC_SERVO_COMMAND_MAX_MV;}

/* Visit slots in physical order. Nonblank includes incomplete writes. A rail
 * word and its inverse have constant Hamming weight: a partially programmed
 * rail codeword cannot be decoded as a different valid voltage. */
static unsigned scan(const volatile uint32_t *p,uint32_t base,uint16_t *mv){
    unsigned next=0,tagged=0;
    for(unsigned slot=0;slot<BOOT_SLOTS;++slot,p+=2){
        const uint32_t a=p[0],b=p[1];
        if((a&b)!=UINT32_MAX)next=slot+1;
        uint16_t value=(uint16_t)(a&VALUE_MASK);
        if(b==~a && a==code(base+slot+1u,value) && (!value || rail_value(value))){
            *mv=value;
            tagged=SCAN_TAGGED;
        }
    }
    return next|tagged;
}

__attribute__((noinline)) static void header(uint32_t h[4],uint32_t base){
    h[0]=base;h[1]=~base;h[2]=sd_crc32c((const uint8_t *)h,8);h[3]=MAGIC;
}

/* Running saves pass no erase operation. Do not begin mutating the page if it
 * needs a slow erase. The legacy interface keeps its original erase/readback. */
static boot_result clear_page(boot_store_ops o,const volatile uint32_t *store,unsigned page,bool skip_blank){
    const volatile uint32_t *p=store+page*WORDS;
    if(skip_blank && blank(p,WORDS))return BOOT_OK;
    if(!o.erase_page)return BOOT_DEFERRED;
    return o.erase_page(o.user,page) && blank(p,WORDS)?BOOT_OK:BOOT_IO;
}

boot_result boot_native_append(boot_store_ops o,const volatile uint32_t *store,
                               uint32_t *epoch,uint16_t *setting_mv,bool save){
    if(epoch)*epoch=0;
    if(!epoch||!store||!o.program64||(!o.erase_page&&!save)||(save&&(!setting_mv||!rail_value(*setting_mv))))return BOOT_IO;
    unsigned valid=0,bad=0;uint32_t bases[2];
    for(unsigned page=0;page<2;++page){
        const volatile uint32_t *p=store+page*WORDS;
        uint32_t h[4];header(h,p[0]);bases[page]=h[0];
        if(h[1]==p[1] && h[2]==p[2] && h[3]==p[3])valid|=1u<<page;
        else if(!blank(p,WORDS))bad=1;
    }
    if(!valid)return bad?BOOT_CORRUPT:BOOT_UNPROVISIONED;
    unsigned active=valid==2 || (valid==3 && bases[1]>bases[0]);
    const unsigned other=1u-active;
    uint32_t base=bases[active];
    const volatile uint32_t *p=store+active*WORDS,*q=store+other*WORDS;
    uint16_t last=0;
    if(valid==3){
        if(base-bases[other]!=BOOT_SLOTS)return BOOT_CORRUPT;
        if(setting_mv)scan(q+4,bases[other],&last);
    }
    unsigned status=scan(p+4,base,&last);
    bool active_tag=status>=SCAN_TAGGED;
    unsigned next=status&(SCAN_TAGGED-1u);
    if(bad){
        if(!setting_mv)return BOOT_CORRUPT;
        /* A torn new header with no slots cannot have issued any epoch.
         * An interrupted erase can instead leave retired records in place.
         * Recognize the erased bits of the older header and exclude an issued
         * successor epoch by checking the per-slot generation stamp. */
        if(next!=BOOT_SLOTS || !blank(q+4,WORDS-4)){
            if(!active_tag || base<BOOT_SLOTS)return BOOT_CORRUPT;
            uint32_t h[4];header(h,base-BOOT_SLOTS);
            for(unsigned i=0;i<4;++i)if(h[i]&~q[i])return BOOT_CORRUPT;
            uint16_t unused=0;
            if(scan(q+4,base+BOOT_SLOTS,&unused)>=SCAN_TAGGED)return BOOT_CORRUPT;
        }
    }
    if(save && last==*setting_mv){*epoch=base+next;return BOOT_OK;}
    if(next>=BOOT_SLOTS){
        if(base>UINT32_MAX-2u*BOOT_SLOTS)return BOOT_EXHAUSTED;
        /* Never erase the only verified copy if every new-page slot was torn. */
        if(last && !active_tag)return BOOT_CORRUPT;
        active=other;p=q;base+=BOOT_SLOTS;next=0;
        uint32_t h[4];header(h,base);
        boot_result r=clear_page(o,store,active,setting_mv!=0);
        if(r!=BOOT_OK)return r;
        if(!o.program64(o.user,active*BOOT_PAGE_BYTES,(uint64_t)h[1]<<32|h[0])||
           !o.program64(o.user,active*BOOT_PAGE_BYTES+8,(uint64_t)h[3]<<32|h[2]))return BOOT_IO;
        for(unsigned i=0;i<4;++i)if(p[i]!=h[i])return BOOT_IO;
    }
    uint32_t new_epoch=base+next+1u;
    if(new_epoch<=base)return BOOT_EXHAUSTED;
    /* Copy the previous setpoint into every new boot record, including the
     * first record of a new page. Legacy zero markers retain their meaning. */
    if(save)last=*setting_mv;
    uint32_t a=0,b=0;
    if(setting_mv){a=code(new_epoch,last);b=~a;}
    uint32_t at=active*BOOT_PAGE_BYTES+BOOT_HEADER_BYTES+next*8u;
    if(!o.program64(o.user,at,(uint64_t)b<<32|a)||p[4+next*2]!=a||p[5+next*2]!=b)return BOOT_IO;
    /* The current boot record is read back before retiring the only older
     * page. At this point PWM and shared UART are still off at cold boot. */
    if(!save && setting_mv){
        boot_result r=clear_page(o,store,1u-active,true);
        if(r!=BOOT_OK)return r;
    }
    *epoch=new_epoch;
    if(setting_mv)*setting_mv=last;
    return BOOT_OK;
}

boot_result boot_native_next(boot_store_ops o,const volatile uint32_t *store,uint32_t *epoch){
    return boot_native_append(o,store,epoch,0,false);
}
