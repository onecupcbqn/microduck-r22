#include "link.h"
#include <string.h>
static uint8_t capture[104];static uint16_t captured_n;static unsigned frames;
static void receive(void *u,uint8_t src,uint8_t dst,uint8_t kind,uint16_t seq,const uint8_t *p,uint16_t n,uint32_t rx){
    (void)u;(void)src;(void)dst;(void)kind;(void)seq;(void)rx;
    memcpy(capture,p,n);captured_n=n;++frames;
}
int codec_decode(const uint8_t *wire,uint16_t n,uint8_t *out){
    link_parser p;frames=0;captured_n=0;link_init(&p,receive,0);
    for(unsigned i=0;i<n;i++)link_feed(&p,wire[i],i*10u);
    if(frames!=1)return -1;
    memcpy(out,capture,captured_n);return captured_n;
}
