#include "boot_native.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    uint32_t w[BOOT_STORE_BYTES/4];
    unsigned operations, programs, erases, cut, progress;
} device;

static bool read_bytes(void *arg,uint32_t at,uint8_t *out,uint16_t n){
    device *d=arg;assert(at+n<=sizeof d->w);memcpy(out,(uint8_t*)d->w+at,n);return true;
}
static bool program(void *arg,uint32_t at,uint64_t data){
    device *d=arg;assert(at%8==0&&at+8<=sizeof d->w);
    assert(d->w[at/4]==UINT32_MAX&&d->w[at/4+1]==UINT32_MAX);
    ++d->programs;
    bool complete=++d->operations!=d->cut;
    unsigned bits=complete?64:d->progress;
    for(unsigned i=0;i<bits && i<64;++i)
        if(!(data&(UINT64_C(1)<<i)))d->w[at/4+i/32]&=~(UINT32_C(1)<<(i%32));
    return complete;
}
static bool erase(void *arg,uint32_t page){
    device *d=arg;assert(page<2);++d->erases;
    bool complete=++d->operations!=d->cut;
    unsigned n=complete?BOOT_PAGE_BYTES:d->progress;
    assert(n<=BOOT_PAGE_BYTES);memset((uint8_t*)d->w+page*BOOT_PAGE_BYTES,255,n);
    return complete;
}
static boot_store_ops ops(device *d){return (boot_store_ops){d,read_bytes,program,erase};}
static boot_result append(device *d,uint32_t *epoch,uint16_t *val,bool save){
    return boot_native_append(ops(d),d->w,epoch,val,save);
}
static void start(device *d){memset(d,0,sizeof *d);memset(d->w,255,sizeof d->w);}
static uint16_t boot(device *d,uint32_t *epoch){
    uint16_t mv=UINT16_MAX;assert(append(d,epoch,&mv,false)==BOOT_OK);return mv;
}
static void store(device *d,uint16_t mv){
    uint32_t scratch;
    assert(append(d,&scratch,&mv,true)==BOOT_OK);
}
static void verify_interrupted(device original,unsigned op,unsigned progress){
    device d=original;d.cut=d.operations+op;d.progress=progress;
    uint32_t epoch=0,minimum=0;uint16_t target=9200;
    assert(boot(&original,&minimum)==8650);
    assert(append(&d,&epoch,&target,true)==BOOT_IO);
    d.cut=0;uint16_t recovered=0;
    boot_result result=append(&d,&epoch,&recovered,false);

    assert(result==BOOT_OK);
    assert(recovered==8650 || recovered==9200);
    assert(epoch>=minimum && epoch!=UINT32_MAX);
}
int main(void){
    device d;start(&d);uint32_t epoch=0;
    uint16_t mv=0;assert(append(&d,&epoch,&mv,false)==BOOT_UNPROVISIONED);
    assert(boot_store_provision(ops(&d),true)==BOOT_OK);
    for(unsigned i=1;i<=3;++i){assert(boot_native_next(ops(&d),d.w,&epoch)==BOOT_OK && epoch==i);}
    assert(boot(&d,&epoch)==0 && epoch==4);
    store(&d,8650);
    unsigned writes=d.programs;for(unsigned i=0;i<100;++i)store(&d,8650);
    assert(writes==d.programs);
    assert(boot(&d,&epoch)==8650 && epoch==6); /* cut immediately after commit */
    mv=9400;assert(append(&d,&epoch,&mv,true)!=BOOT_OK);
    /* A valid inverse pair copied to a different generation/slot is invalid. */
    device displaced=d;
    unsigned end=(BOOT_HEADER_BYTES+6*8)/4;
    displaced.w[end]=d.w[end-2]; displaced.w[end+1]=d.w[end-1];
    assert(boot(&displaced,&epoch)==8650 && epoch==8);
    for(unsigned bit=0;bit<=64;++bit)verify_interrupted(d,1,bit);
    assert(boot(&d,&epoch)==8650);
    if(epoch&1)assert(boot(&d,&epoch)==8650);
    /* No reboot during this run. A blank alternate page permits the first
     * rollover using only three program operations; the second must defer. */
    device first_roll={0};
    boot_store_ops running=ops(&d);running.erase_page=NULL;
    unsigned erases=d.erases;
    while(epoch<2*BOOT_SLOTS){
        mv=(epoch%2==0)?8651:8650;
        assert(boot_native_append(running,d.w,&epoch,&mv,true)==BOOT_OK);
        if(epoch==BOOT_SLOTS+1u)first_roll=d;
    }
    assert(d.erases==erases);
    unsigned previous=d.operations;mv=9200;
    assert(boot_native_append(running,d.w,&epoch,&mv,true)==BOOT_DEFERRED);
    assert(d.operations==previous);
    /* Startup can prepare the retired page before PWM is enabled. A partial
     * erase at this point must not hide or reissue the surviving generation. */
    for(unsigned n=0;n<=BOOT_PAGE_BYTES;n++){
        device interrupted=first_roll;
        interrupted.cut=interrupted.operations+2;interrupted.progress=n;
        assert(append(&interrupted,&epoch,&mv,false)==BOOT_IO);
        interrupted.cut=0;
        assert(boot(&interrupted,&epoch)==8651 && epoch==BOOT_SLOTS+3u);
    }
    device before_shutdown=d;
    assert(boot(&before_shutdown,&epoch)==8650); /* deferred target was never committed */
    /* A real FINAL may still erase the nonblank page with the boost already off. */
    for(unsigned b=0;b<=64;++b) {
        verify_interrupted(d,2,b);
        verify_interrupted(d,3,b);
        verify_interrupted(d,4,b);
    }
    for(unsigned n=0;n<=BOOT_PAGE_BYTES;n++)verify_interrupted(d,1,n);
    store(&d,9300);
    assert(boot(&d,&epoch)==9300 && epoch==2*BOOT_SLOTS+2);
    /* Erased/corrupt active header with an issued successor epoch cannot be
     * mistaken for a retired-page erase. Do not reuse its issued epoch. */
    memset(first_roll.w+BOOT_PAGE_BYTES/4,255,BOOT_HEADER_BYTES);
    assert(append(&first_roll,&epoch,&mv,false)==BOOT_CORRUPT);
    puts("PASS boot migration, change -> hard cut -> restore, 100 duplicate saves/no writes, rail ceiling, zero active erases, deferred/save-on-final, torn slot/rollover/cold cleanup, corruption refusal.");
}
