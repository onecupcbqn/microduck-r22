#include "shutdown_bus.h"
#include <string.h>
static void put32(uint8_t *p,uint32_t x) {
    for(unsigned i=0;i<4;++i)p[i]=(uint8_t)(x>>(8*i));
}
static uint32_t get32(const uint8_t *p) {
    return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);
}
static bool token_valid(const uint8_t *p) {
    if(!p)return false;
    uint8_t any=0;for(unsigned i=0;i<16;++i)any|=p[i];return any!=0;
}
uint32_t sd_crc32c(const uint8_t *p,size_t n) {
    uint32_t c=UINT32_MAX;
    for(size_t i=0;i<n;++i) {
        c^=p[i];
        for(unsigned j=0;j<8;++j)c=(c>>1)^(UINT32_C(0x82f63b78)&(0u-(c&1u)));
    }
    return ~c;
}
bool sd_init(sd_context *p,sd_config c) {
    if(!p || !c.minimum_guard_ms || !c.maximum_RX_age_ms ||
       c.maximum_final_age_ms<=c.minimum_guard_ms ||
       c.maximum_final_age_ms>=UINT32_C(0x80000000) ||
       c.maximum_RX_age_ms>=UINT32_C(0x80000000))return false;
    memset(p,0,sizeof(*p));p->cfg=c;return true;
}
bool sd_arm(sd_context *p,uint32_t session,const uint8_t nonce[16],uint32_t now) {
    if(!p || !session || !token_valid(nonce))return false;
    /* A retried negotiation cannot refresh an old transaction's timestamps
       or restart an accepted final's guard. A disarmed token is not reusable. */
    if(p->session==session && memcmp(p->nonce,nonce,16)==0)return p->armed;
    p->session=session;p->armed_at=now;memcpy(p->nonce,nonce,16);
    p->armed=true;p->final_seen=false;return true;
}
void sd_disarm(sd_context *p) {p->armed=p->final_seen=false;}
bool sd_encode(uint8_t out[SD_PAYLOAD_SIZE],uint8_t kind,uint32_t sid,const uint8_t token[16]) {
    if(!out || !sid || !token_valid(token) ||
       (kind!=SD_KIND_ACK && kind!=SD_KIND_KERNEL_FINAL))return false;
    memcpy(out,"DKSD",4);out[4]=1;out[5]=kind;out[6]=SD_PAYLOAD_SIZE;out[7]=0;
    put32(out+8,sid);memcpy(out+12,token,16);put32(out+28,sd_crc32c(out,28));
    return true;
}
sd_result sd_receive(sd_context *p,const uint8_t *b,size_t n,bool transport,
                     uint32_t now,uint32_t rx) {
    if(!p || !p->armed || !b || !transport || n!=SD_PAYLOAD_SIZE ||
       memcmp(b,"DKSD",4) || (get32(b+4)&UINT32_C(0xffff00ff))!=((SD_PAYLOAD_SIZE<<16)|1u) ||
       get32(b+28)!=sd_crc32c(b,28) || get32(b+8)!=p->session ||
       memcmp(b+12,p->nonce,16) ||
       (uint32_t)(now-rx)>p->cfg.maximum_RX_age_ms ||
       (uint32_t)(rx-p->armed_at)>=UINT32_C(0x80000000))return SD_REJECTED;
    if(b[5]==SD_KIND_ACK)return SD_ACK_RECEIVED;
    if(b[5]!=SD_KIND_KERNEL_FINAL || !p->cfg.kernel_path_qualified)return SD_REJECTED;
    if(p->final_seen)return SD_DUPLICATE;
    p->final_seen=true;p->final_received_at=rx;return SD_FINAL_RECEIVED;
}
sd_result sd_receive_for_power(sd_context *p,pm_context *power,
                     const uint8_t *b,size_t n,bool transport,
                     uint32_t now,uint32_t rx) {
    if (!power || !p || !power->request_sent || p->session != power->session)
        return SD_REJECTED;
#ifdef BODY_LIFECYCLE
    if(n==SD_PAYLOAD_SIZE && b && b[5]==SD_KIND_KERNEL_FINAL && !power->ack_received)return SD_REJECTED;
#endif
    sd_result r = sd_receive(p,b,n,transport,now,rx);
    if (r == SD_ACK_RECEIVED && !pm_shutdown_ack_at(power,p->session,now))
        return SD_REJECTED;
    return r;
}
bool sd_apply_to_power(sd_context *p,pm_context *power,uint32_t now) {
    if(!power)return false;
    pm_tick(power,now);
    if(!p || !p->armed || !p->cfg.kernel_path_qualified || !p->final_seen)return false;
    /* Never keep a premature/mismatched FINAL for a later request delivery. */
    if(!power->request_sent || p->session!=power->session) {
        p->final_seen=false;return false;
    }
    uint32_t age=(uint32_t)(now-p->final_received_at);
    if(age>p->cfg.maximum_final_age_ms) {p->final_seen=false;return false;}
    if(age<p->cfg.minimum_guard_ms)return false;
    return pm_confirm_final_frame(power,p->session);
}
