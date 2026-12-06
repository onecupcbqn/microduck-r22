/* v2 body envelope: escape FA/FC/F3/3D/7D instead of doubling every byte.
 * ABI and payload schema remain identical to the predecessor core. */
#include "link.h"
#include "shutdown_bus.h"
#include <string.h>
static uint16_t get16(const uint8_t *p){return (uint16_t)p[0]|(uint16_t)((uint16_t)p[1]<<8);}
static uint32_t get32(const uint8_t *p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static bool special(uint8_t b){return b==0xf3u||b==0x3du||b==0xfau||b==0xfcu||b==0x7du;}
void link_reset(link_parser *p){p->state=0;p->half=0;p->length=0;}
void link_init(link_parser *p,link_callback fn,void *u){memset(p,0,sizeof(*p));p->receive=fn;p->user=u;}
#ifdef BODY_LIFECYCLE
__attribute__((noinline))
#endif
void link_feed(link_parser *p,uint8_t b,uint32_t now){
    if(p->state&&(uint32_t)(now-p->last_byte_us)>1000u){++p->errors;link_reset(p);}
    p->last_byte_us=now;
    if(b==0xf3u){p->state=1;p->half=0;p->length=0;return;}
    if(p->state==1){p->state=b==0x3cu?2u:0u;return;}
    if(p->state!=2)return;
    if(b==0x3du){
        uint16_t n=p->length;
        if(!p->half&&n>=12u&&p->raw[0]==2u&&get16(p->raw+6)==n-12u&&
           get32(p->raw+n-4u)==sd_crc32c(p->raw,n-4u)){
            ++p->frames;
            if(p->receive)p->receive(p->user,p->raw[1],p->raw[2],p->raw[3],get16(p->raw+4),p->raw+8,(uint16_t)(n-12u),now);
        }else ++p->errors;
        link_reset(p);return;
    }
    if(p->half){
        b^=0x20u;p->half=0;
        if(!special(b)){++p->errors;link_reset(p);return;}
    }else{
        if(b==0x7du){p->half=1;return;}
        if(b==0xfau||b==0xfcu){++p->errors;link_reset(p);return;}
    }
    if(p->length>=LINK_MAX_RAW){++p->errors;link_reset(p);return;}
    p->raw[p->length++]=b;
}
uint16_t link_encode(uint8_t *out,uint16_t capacity,uint8_t src,uint8_t dst,uint8_t kind,uint16_t seq,const uint8_t *payload,uint16_t n){
    if(!out||n>LINK_MAX_PAYLOAD||(n&&!payload))return 0;
    uint8_t raw[LINK_MAX_RAW]={2,src,dst,kind,(uint8_t)seq,(uint8_t)(seq>>8),(uint8_t)n,(uint8_t)(n>>8)};
    if(n)memcpy(raw+8,payload,n);
    uint32_t crc=sd_crc32c(raw,n+8u);
    for(unsigned i=0;i<4;i++)raw[n+8u+i]=(uint8_t)(crc>>(8*i));
#ifdef BODY_LIFECYCLE
    /* A full-size caller can fit even a frame made entirely of escapes. */
    if(capacity<LINK_MAX_WIRE){
#endif
        unsigned need=3;
        for(unsigned i=0;i<n+12u;i++)need+=special(raw[i])?2u:1u;
        if(need>capacity)return 0;
#ifdef BODY_LIFECYCLE
    }
#endif
    unsigned at=0;out[at++]=0xf3;out[at++]=0x3c;
    for(unsigned i=0;i<n+12u;i++){
        if(special(raw[i])){out[at++]=0x7d;out[at++]=(uint8_t)(raw[i]^0x20u);}
        else out[at++]=raw[i];
    }
    out[at++]=0x3d;return (uint16_t)at;
}
