#include "shutdown_bus.h"
#include "voltage_control.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

/* Payload-decoder integration fixture. No physical UART, real servo outer
 * framing, or Linux final hook is represented by these generated events. */
int main(int argc,char **argv) {
    static const char *names[]={"normal_final","late_final","ack_only",
        "corrupt_final","stale_final","wrong_transaction","partial_final",
        "foreign_source","unqualified_path","not_delivered"};
    assert(argc==2);
    unsigned c=0;for(;c<10;++c)if(strcmp(argv[1],names[c])==0)break;
    assert(c<10);
    unsigned final_at=c==1?18000:800,stop=c==1?20000:1200;
    pm_context power;sd_context bus;vc_context voltage;
    uint8_t token[16]={0x91,2,3,4,5,6,7,8,9,10,11,12,13,14,15,0x21};
    assert(pm_init(&power,(pm_config){c!=8,20,5,200}));
    assert(sd_init(&bus,(sd_config){20,50,200,c!=8}));
    assert(vc_init(&voltage,(vc_config){8176,9721,8600,9300,2000,30,20,150,2400,true}));
    assert(vc_arm(&voltage,0));pm_host_booted(&power);
    uint32_t sid=0;unsigned first_cut=0;
    puts("time_ms,request,ack,final_payload,receive_result,kill,boost_enable,pwm_high_ticks,overdue");
    for(unsigned t=1;t<=stop;++t) {
        if(t==500) {
            sid=pm_request_shutdown(&power,t);
            if(c!=9)assert(pm_mark_request_sent(&power,sid));
            assert(sd_arm(&bus,sid,token,t));
        }
        uint8_t payload[SD_PAYLOAD_SIZE];
        sd_result received=SD_REJECTED;bool final_payload=false;
        if(t==600) {
            assert(sd_encode(payload,SD_KIND_ACK,sid,token));
            received=sd_receive(&bus,payload,sizeof payload,true,t,t);
            assert(received==SD_ACK_RECEIVED);
            if(c!=9)assert(pm_shutdown_ack(&power,sid));
        }
        if(t==final_at && c!=2) {
            final_payload=true;
            uint8_t other[16];memcpy(other,token,16);other[0]^=(c==5);
            assert(sd_encode(payload,SD_KIND_KERNEL_FINAL,sid,other));
            if(c==3)payload[15]^=0x01;
            received=sd_receive(&bus,payload,c==6?12:sizeof payload,c!=7,t,c==4?t-100:t);
        }
        if(c==0 && t==final_at+5) { /* Duplicate must not restart guard. */
            assert(sd_encode(payload,SD_KIND_KERNEL_FINAL,sid,token));
            assert(sd_receive(&bus,payload,sizeof payload,true,t,t)==SD_DUPLICATE);
        }
        sd_apply_to_power(&bus,&power,t);
        vc_tick(&voltage,t,true,7400);
        pm_outputs p=pm_get_outputs(&power);vc_outputs v=vc_get(&voltage);
        if(p.main_power_kill && !first_cut)first_cut=t;
        if(!p.main_power_kill && t>30)assert(v.boost_enable);
        if(t>=700 && !p.main_power_kill)assert(p.shutdown_overdue);
        printf("%u,%u,%u,%u,%u,%u,%u,%u,%u\n",t,t>=500,power.ack_received,
               final_payload,(unsigned)received,p.main_power_kill,v.boost_enable,
               v.high_ticks,p.shutdown_overdue);
    }
    if(c<2)assert(first_cut==final_at+20);
    else assert(!first_cut);
    return 0;
}
