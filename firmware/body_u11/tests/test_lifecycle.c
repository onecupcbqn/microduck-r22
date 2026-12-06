/* Run against the same portable cores with BODY_LIFECYCLE and BODY_REQUIRE_LEASE. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "lease.h"

static body_hub h;
static unload_lease l;
static uint8_t wire[LINK_MAX_WIRE],reply[LINK_MAX_WIRE];
static const uint8_t token[16]={1,9,3,4,5};
static uint32_t at;
void board_voltage_status(uint8_t out[16]){memcpy(out,"VOLT",4);memcpy(out+12,&h.clicks,4);}
static int rd(void *u,uint8_t a,uint8_t r,uint8_t *data,uint16_t n){
    (void)u;(void)a;(void)r;(void)data;(void)n;return -1;
}
static int wr(void *u,uint8_t a,uint8_t r,uint8_t v){
    (void)u;(void)a;(void)r;(void)v;return -1;
}
static void reset(uint32_t now,bool final,bool stop){
    at=now;assert(hub_init(&h,0xbabe,now,now*1000,final,false,false,rd,wr,0));
    unload_config cfg={.ids={14,15},.qualified=stop,.reply_max_us=400};
    assert(unload_init(&l,&h,cfg)&&l.roster_count==2);
}
static void key(bool pressed,unsigned duration){
    for(unsigned i=0;i<duration;i++,at++){
        h.now_ms=at;h.now_us=at*1000;unload_key_sample(&l,at,true,pressed);
    }
}
static void bus(unsigned kind,const uint8_t *p,uint16_t n){
    uint16_t bytes=link_encode(wire,sizeof wire,LINK_HOST,LINK_BODY,kind,1,p,n);
    for(unsigned i=0;i<bytes;i++){h.now_us+=10;unload_feed(&l,wire[i],h.now_us);}
}
static void gap(uint32_t us){h.now_us+=us;unload_tick(&l);}
static void p32(uint8_t *p,uint32_t v){memcpy(p,&v,4);}
static void final_handshake(bool qualified,bool stop){
    reset(1000,qualified,stop);key(false,60);key(true,2100);key(false,30);
    assert(h.power.session==1 && h.power.state==PM_SHUTDOWN_WAIT);
    uint8_t lease[]={2,0,0xf8,0x2a,0,0,0,0,0,0,0,0};
    bus(LEASE_KIND,lease,sizeof lease);
    gap(299);assert(!unload_take_tx(&l,reply));gap(1);
    if(stop){
        for(int i=0;i<2;i++){
            assert(unload_take_tx(&l,reply)==11 && reply[3]==14+i);
            unload_tx_done(&l,true);gap(450);
        }
        assert(l.status==UL_MISSING_ACK);
    }else assert(l.status==UL_BLOCKED);
    assert(unload_take_tx(&l,reply)>11);unload_tx_done(&l,true);
    uint8_t ready[36]={'D','K','R','D',1,1,36};p32(ready+8,h.sensor.boot);p32(ready+12,1);
    memcpy(ready+16,token,16);p32(ready+32,sd_crc32c(ready,32));bus(LINK_READY,ready,36);
    assert(h.shutdown.armed && h.power.request_sent);
    uint8_t packet[32];assert(sd_encode(packet,SD_KIND_KERNEL_FINAL,1,token));bus(LINK_FINAL,packet,32);
    assert(!h.shutdown.final_seen);
    assert(sd_encode(packet,SD_KIND_ACK,1,token));bus(LINK_ACK,packet,32);assert(h.power.ack_received);
    hub_tick(&h,h.now_ms+180000,h.now_us+180000000);
    assert(h.power.state==PM_SHUTDOWN_OVERDUE); /* no timeout cut, including after ACK */
    uint8_t foreign[16]={8};sd_encode(packet,SD_KIND_KERNEL_FINAL,1,foreign);bus(LINK_FINAL,packet,32);assert(!h.shutdown.final_seen);
    sd_encode(packet,SD_KIND_KERNEL_FINAL,1,token);bus(LINK_FINAL,packet,32);
    assert(h.shutdown.final_seen==qualified);
    hub_tick(&h,h.now_ms+19,h.now_us+19999);assert(!pm_get_outputs(&h.power).main_power_kill);
    hub_tick(&h,h.now_ms+1,h.now_us+1);assert(pm_get_outputs(&h.power).main_power_kill==qualified);
}
int main(void){
    for(int wrap=0;wrap<2;wrap++){
        reset(wrap?UINT32_MAX-2000:10,false,false);
        key(true,7100);assert(h.power.state==PM_RUNNING && !h.clicks); /* boot press */
        key(false,45);key(true,21);key(false,25);assert(h.clicks==1 && h.power.state==PM_RUNNING);
        assert(!hub_sync_action(&h,h.sensor.boot+1,1,1)&&!hub_sync_action(&h,h.sensor.boot,0,1));
        assert(hub_sync_action(&h,h.sensor.boot,1,1)&&h.power.state==PM_PAUSED&&h.mode_synced);
        assert(hub_sync_action(&h,h.sensor.boot,1,1)&&h.power.state==PM_PAUSED);
        key(true,21);key(false,25);assert(h.clicks==2 && h.power.state==PM_PAUSED&&!h.mode_synced);
        assert(hub_sync_action(&h,h.sensor.boot,2,0)&&h.power.state==PM_RUNNING);
        key(true,2000);assert(!h.power.session);key(true,1);assert(h.power.session==1);
        key(true,3899);assert(!pm_get_outputs(&h.power).main_power_kill);
        key(false,30);assert(!pm_get_outputs(&h.power).main_power_kill && h.clicks==2);
        key(true,6000);assert(!pm_get_outputs(&h.power).main_power_kill);
        key(true,1);assert(h.power.state==PM_EMERGENCY_CUT);
    }
    reset(0,false,false);key(false,45);key(true,5999);key(false,1);key(true,100);
    assert(!pm_get_outputs(&h.power).main_power_kill);
    reset(0,false,false);key(false,45);key(true,5900);at+=25;key(true,7100);
    assert(!pm_get_outputs(&h.power).main_power_kill);
    reset(0,false,false);key(false,45);key(true,5900);reset(at,false,false);key(true,7100);
    assert(!pm_get_outputs(&h.power).main_power_kill);
    final_handshake(true,true);final_handshake(true,false);final_handshake(false,false);
    puts("PASS click-only events, startup/release/gap/wrap, 2s request, 6s override, two-servo attempts, missed STOP acknowledgement, token and quiet cutoff");
}
