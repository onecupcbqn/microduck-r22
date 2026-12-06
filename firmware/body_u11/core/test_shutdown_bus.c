#include "shutdown_bus.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static const uint8_t token[16]={1,3,5,7,9,11,13,15,17,19,21,23,25,27,29,31};
static void start(sd_context *s,pm_context *p,bool qualified,uint32_t t) {
    assert(pm_init(p,(pm_config){qualified,20,5,1000}));pm_host_booted(p);
    assert(pm_mark_request_sent(p,pm_request_shutdown(p,t)));
    assert(sd_init(s,(sd_config){20,50,200,qualified}));
    assert(sd_arm(s,p->session,token,t));
}
int main(void) {
    uint8_t b[SD_PAYLOAD_SIZE],x[SD_PAYLOAD_SIZE+1],other[16];
    sd_context s;pm_context p;
    assert(sd_crc32c((const uint8_t *)"123456789",9)==UINT32_C(0xe3069283));
    start(&s,&p,true,100);
    assert(sd_encode(b,SD_KIND_ACK,p.session,token));
    assert(sd_receive(&s,b,sizeof b,true,200,200)==SD_ACK_RECEIVED);
    assert(!sd_apply_to_power(&s,&p,10000)&&!pm_get_outputs(&p).main_power_kill);
    assert(p.state==PM_SHUTDOWN_OVERDUE && pm_get_outputs(&p).host_power_required);
    start(&s,&p,true,100);
    assert(sd_encode(b,SD_KIND_KERNEL_FINAL,p.session,token));
    for(unsigned byte=0;byte<SD_PAYLOAD_SIZE;++byte) {
        for(unsigned bit=0;bit<8;++bit) {
            memcpy(x,b,sizeof b);x[byte]^=(uint8_t)(1u<<bit);
            assert(sd_receive(&s,x,sizeof b,true,300,300)==SD_REJECTED);
            assert(!sd_apply_to_power(&s,&p,350));
        }
    }
    for(size_t n=0;n<SD_PAYLOAD_SIZE;++n)
        assert(sd_receive(&s,b,n,true,300,300)==SD_REJECTED);
    memcpy(x,b,sizeof b);x[SD_PAYLOAD_SIZE]=0;
    assert(sd_receive(&s,x,sizeof x,true,300,300)==SD_REJECTED);
    assert(sd_receive(&s,b,sizeof b,false,300,300)==SD_REJECTED);
    assert(sd_receive(&s,b,sizeof b,true,300,99)==SD_REJECTED); /* Before arm. */
    assert(sd_receive(&s,b,sizeof b,true,1000,300)==SD_REJECTED); /* Stale DMA. */
    assert(sd_receive(&s,b,sizeof b,true,300,301)==SD_REJECTED); /* Future time. */
    assert(sd_encode(x,SD_KIND_KERNEL_FINAL,p.session+1,token));
    assert(sd_receive(&s,x,SD_PAYLOAD_SIZE,true,300,300)==SD_REJECTED);
    memcpy(other,token,16);other[0]^=0x80;
    assert(sd_encode(x,SD_KIND_KERNEL_FINAL,p.session,other));
    assert(sd_receive(&s,x,SD_PAYLOAD_SIZE,true,300,300)==SD_REJECTED);
    assert(sd_receive(&s,b,sizeof b,true,300,300)==SD_FINAL_RECEIVED);
    assert(!sd_apply_to_power(&s,&p,319));
    assert(sd_arm(&s,p.session,token,319)); /* Retry must not reset the guard. */
    assert(sd_receive(&s,b,sizeof b,true,319,319)==SD_DUPLICATE);
    assert(sd_apply_to_power(&s,&p,320)&&pm_get_outputs(&p).main_power_kill);

    start(&s,&p,false,100);
    assert(sd_receive(&s,b,sizeof b,true,300,300)==SD_REJECTED);
    assert(!sd_apply_to_power(&s,&p,400));
    start(&s,&p,true,100);
    assert(sd_receive(&s,b,sizeof b,true,300,300)==SD_FINAL_RECEIVED);
    assert(!sd_apply_to_power(&s,&p,501)); /* Old final cannot cut a reboot. */
    assert(!s.final_seen&&!pm_get_outputs(&p).main_power_kill);
    assert(sd_receive(&s,b,sizeof b,true,510,510)==SD_FINAL_RECEIVED);
    sd_disarm(&s);assert(!sd_apply_to_power(&s,&p,530));
    assert(!sd_arm(&s,p.session,token,530));

    uint32_t arm=UINT32_MAX-30u;
    start(&s,&p,true,arm);
    assert(sd_receive(&s,b,sizeof b,true,UINT32_MAX-5u,UINT32_MAX-5u)==SD_FINAL_RECEIVED);
    assert(!sd_apply_to_power(&s,&p,10));
    assert(sd_apply_to_power(&s,&p,20));
    start(&s,&p,true,100);p.request_sent=false;
    assert(sd_receive(&s,b,sizeof b,true,300,300)==SD_FINAL_RECEIVED);
    assert(!sd_apply_to_power(&s,&p,320)&&!pm_get_outputs(&p).main_power_kill);
    assert(!s.final_seen);
    assert(pm_mark_request_sent(&p,p.session));
    assert(!sd_apply_to_power(&s,&p,321)); /* Delivery cannot promote old final. */
    assert(sd_receive(&s,b,sizeof b,true,330,330)==SD_FINAL_RECEIVED);
    assert(sd_apply_to_power(&s,&p,350));
    puts("PASS: ACK never cuts;256 single-bit corruptions, partial/foreign/stale/replayed frames, nonce, guard, wrap and unqualified path");
    return 0;
}
