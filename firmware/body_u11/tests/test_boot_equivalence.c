#include "boot_native.h"
#include "shutdown_bus.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    uint32_t words[BOOT_STORE_BYTES/4];
    unsigned op, fail, bits;
} flash_model;
static bool read_at(void *u,uint32_t at,uint8_t *out,uint16_t n) {
    flash_model *f=u;
    if(at+n>sizeof(f->words))return false;
    memcpy(out,(uint8_t *)f->words+at,n);return true;
}
static bool program(void *u,uint32_t at,uint64_t value) {
    flash_model *f=u;bool ok=++f->op!=f->fail;
    assert(at+8<=sizeof(f->words)&&at%8==0);
    for(unsigned i=0;i<(ok?64:f->bits)&&i<64;i++)
        if(!(value&(UINT64_C(1)<<i)))f->words[at/4+i/32]&=~(UINT32_C(1)<<(i%32));
    return ok;
}
static bool erase(void *u,uint32_t page){
    flash_model *f=u;bool ok=++f->op!=f->fail;assert(page<2);
    memset((uint8_t*)f->words+page*BOOT_PAGE_BYTES,255,ok?BOOT_PAGE_BYTES:f->bits/8);
    return ok;
}
static boot_store_ops ops(flash_model *f){return (boot_store_ops){f,read_at,program,erase};}
static unsigned cases;
static flash_model compare(flash_model original){
    flash_model native=original;uint32_t a,b;
    boot_result ref=boot_store_next(ops(&original),&a);
    assert(boot_native_next(ops(&native),native.words,&b)==ref && a==b);
    assert(!memcmp(&original,&native,sizeof(native)));cases++;return original;
}
int main(void){
    flash_model f={0};memset(f.words,255,sizeof(f.words));
    compare(f);assert(boot_store_provision(ops(&f),true)==BOOT_OK);
    for(unsigned i=0;i<800;i++){
        f.op=0;flash_model trouble=f;
        if(i%BOOT_SLOTS==0)for(unsigned op=1;op<=4;op++)for(unsigned bits=0;bits<=64;bits++){
            trouble=f;trouble.fail=op;trouble.bits=bits;trouble=compare(trouble);
            trouble.op=trouble.fail=0;compare(trouble);
        }
        trouble=f;trouble.words[i%1024]^=1u<<(i%32);compare(trouble);f=compare(f);
    }
    printf("%u decisions, epochs and resulting journal images agree\n",cases);
}
