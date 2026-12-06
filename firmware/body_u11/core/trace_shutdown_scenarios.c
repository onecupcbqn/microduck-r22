#include "power_control.h"
#include "completion_pattern.h"
#include "voltage_control.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static bool raw_level(unsigned c,unsigned t,unsigned start) {
    if(c==2 || c==8) return false; /* ACK only; physical UV test */
    if(c==3) return true; /* Stuck high from start. */
    if(c==4) return t>=750; /* Short to active after request. */
    if(c==5) return t>=750 && t<755; /* Glitch. */
    return t>=start && (t<start+100 || t>=start+200);
}
int main(int argc,char **argv) {
    const char *names[]={"normal_final","late_final","ack_only","stuck_high",
      "short_after_arming","glitch","read_failure","unqualified_path","uv_without_final"};
    assert(argc==2 || argc==3);bool long_run=argc==3;
    if(long_run)assert(strcmp(argv[2],"--long")==0);
    unsigned c=0;
    for(;c<9;++c) if(strcmp(argv[1],names[c])==0) break;
    assert(c<9);
    if(long_run)assert(c<2);
    unsigned start=long_run ? (c==1?18000:8000) : (c==1?850:750);
    unsigned stop=long_run ? 20000:1200;
    pm_context p;cp_context cp;vc_context vc;
    assert(pm_init(&p,(pm_config){c!=7,20,5,200}));cp_reset(&cp);
    pm_host_booted(&p);
    assert(vc_init(&vc,(vc_config){8176,9721,8600,9300,2000,30,20,150,2400,true}));
    assert(vc_arm(&vc,0));
    puts("time_ms,request,ack,raw_final,valid,pattern_confirmed,kill,boost_enable,pwm_high_ticks");
    unsigned cut_at=0;
    for(unsigned t=1;t<=stop;++t) {
        if(t==500) {assert(pm_mark_request_sent(&p,pm_request_shutdown(&p,t)));cp_reset(&cp);}
        if(t==600) assert(pm_shutdown_ack(&p,p.session));
        bool raw=raw_level(c,t,start),valid=!(c==6 && t>=970);
        bool final=false;
        if(t>=500) {
            final=cp_sample(&cp,t,valid,raw);
            pm_sample_completion_checked(&p,t,valid,final);
        }
        vc_tick(&vc,t,true,7400);
        pm_outputs q=pm_get_outputs(&p);vc_outputs v=vc_get(&vc);
        if(q.main_power_kill && !cut_at)cut_at=t;
        if(!q.main_power_kill && t>30)assert(v.boost_enable);
        printf("%u,%u,%u,%u,%u,%u,%u,%u,%u\n",t,t>=500,t>=600,
          raw,valid,final,q.main_power_kill,v.boost_enable,v.high_ticks);
    }
    if(c<2)assert(cut_at==start+250);
    else assert(!cut_at);
    return 0;
}
