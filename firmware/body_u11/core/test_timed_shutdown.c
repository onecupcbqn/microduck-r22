#include "shutdown_bus.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

enum { DELAY_MS = 120000 };
static const uint8_t nonce[16] = { 1,2,3,4,5,6,7,8,9 };
static pm_context fresh(bool timed, bool qualified) {
    pm_context p;
    assert(pm_init(&p,(pm_config){qualified,20,5,1000}));
    if (timed) assert(pm_enable_prototype_timer(&p,DELAY_MS));
    pm_host_booted(&p);
    return p;
}
static sd_context arm(pm_context *p,uint32_t now) {
    sd_context s;
    assert(sd_init(&s,(sd_config){20,100,1000,p->cfg.completion_path_qualified}));
    uint32_t id=pm_request_shutdown(p,now);
    assert(pm_mark_request_sent(p,id));
    assert(sd_arm(&s,id,nonce,now));
    return s;
}
static void frame(uint8_t b[SD_PAYLOAD_SIZE],pm_context *p,uint8_t kind) {
    assert(sd_encode(b,kind,p->session,nonce));
}
int main(void) {
    uint8_t b[SD_PAYLOAD_SIZE], bad[SD_PAYLOAD_SIZE];
    pm_context p=fresh(true,false);
    sd_context s=arm(&p,100);
    /* No delivery/ACK or wrong/stale/invalid frame never starts a countdown. */
    frame(b,&p,SD_KIND_ACK);memcpy(bad,b,sizeof(b));bad[15]^=1;
    assert(sd_receive_for_power(&s,&p,bad,sizeof(bad),true,105,105)==SD_REJECTED);
    assert(sd_receive_for_power(&s,&p,b,sizeof(b),false,105,105)==SD_REJECTED);
    assert(sd_receive_for_power(&s,&p,b,sizeof(b),true,1000,105)==SD_REJECTED);
    assert(!pm_shutdown_ack_at(&p,p.session+1,105));
    assert(!pm_shutdown_ack_at(&p,p.session,99));
    pm_tick(&p,200000);assert(!pm_get_outputs(&p).main_power_kill);

    /* Timer starts at actual validated receipt, not request transmission. */
    assert(sd_receive_for_power(&s,&p,b,sizeof(b),true,200001,200000)==SD_ACK_RECEIVED);
    pm_tick(&p,200001+DELAY_MS-1);assert(!pm_get_outputs(&p).main_power_kill);
    assert(!pm_get_outputs(&p).motor_commands_permitted);
    /* Duplicate request/ACK cannot keep extending shutdown. */
    assert(pm_request_shutdown(&p,300000)==p.session);
    assert(sd_receive_for_power(&s,&p,b,sizeof(b),true,300000,300000)==SD_ACK_RECEIVED);
    pm_tick(&p,200001+DELAY_MS);assert(p.state==PM_TIMED_CUT);
    assert(pm_get_outputs(&p).main_power_kill);
    assert(!pm_get_outputs(&p).host_power_required);
    assert(pm_request_shutdown(&p,400000)==0);
    pm_sample_completion(&p,400000,true);assert(p.state==PM_TIMED_CUT);

    /* Explicit opt-in only; legacy receipt and a disabled timer keep power. */
    p=fresh(false,false);s=arm(&p,0);frame(b,&p,SD_KIND_ACK);
    assert(sd_receive_for_power(&s,&p,b,sizeof(b),true,5,5)==SD_ACK_RECEIVED);
    pm_tick(&p,DELAY_MS+100);assert(!pm_get_outputs(&p).main_power_kill);
    p=fresh(true,false);s=arm(&p,0);assert(pm_shutdown_ack(&p,p.session));
    pm_tick(&p,DELAY_MS+100);assert(!pm_get_outputs(&p).main_power_kill);

    /* A later qualified FINAL can still cut early and records confirmed CUT. */
    p=fresh(true,true);s=arm(&p,0);frame(b,&p,SD_KIND_ACK);
    assert(sd_receive_for_power(&s,&p,b,sizeof(b),true,5,5)==SD_ACK_RECEIVED);
    frame(b,&p,SD_KIND_KERNEL_FINAL);
    assert(sd_receive_for_power(&s,&p,b,sizeof(b),true,100,100)==SD_FINAL_RECEIVED);
    assert(!sd_apply_to_power(&s,&p,119));
    assert(sd_apply_to_power(&s,&p,120));assert(p.state==PM_POWER_CUT);
    pm_tick(&p,DELAY_MS+10);assert(p.state==PM_POWER_CUT);

    /* Millisecond counter wrap and late ACKs, compared with independent time. */
    for (uint32_t k=0;k<1024;++k) {
        uint32_t start=UINT32_MAX-k*1000;
        p=fresh(true,false);s=arm(&p,start);frame(b,&p,SD_KIND_ACK);
        uint32_t ack=start+k+1;
        assert(sd_receive_for_power(&s,&p,b,sizeof(b),true,ack,ack)==SD_ACK_RECEIVED);
        for (uint32_t elapsed=0;elapsed<DELAY_MS;elapsed+=997) {
            pm_tick(&p,ack+elapsed);assert(!pm_get_outputs(&p).main_power_kill);
        }
        pm_tick(&p,ack+DELAY_MS-1);assert(!pm_get_outputs(&p).main_power_kill);
        pm_tick(&p,ack+DELAY_MS);assert(p.state==PM_TIMED_CUT);
    }
    p=fresh(true,false);s=arm(&p,0);pm_emergency_cut(&p);
    pm_tick(&p,DELAY_MS+10);assert(p.state==PM_EMERGENCY_CUT);
    assert(!pm_enable_prototype_timer(&p,DELAY_MS));
    assert(pm_init(&p,(pm_config){false,20,5,1000}));
    assert(!pm_enable_prototype_timer(&p,0));
    assert(!pm_enable_prototype_timer(&p,UINT32_C(0x80000000)));
    puts("PASS: prototype ACK/countdown integration, strict/final modes, 1024 wrap traces");
    return 0;
}
