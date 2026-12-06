#include "voltage_control.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static vc_config config(void)
{
    /* Nominal endpoints used ONLY by host tests, not board qualification. */
    vc_config c = {8176,9721,8600,9300,2000,30,20,150,2400,true};
    return c;
}
static void trace(vc_config c)
{
    vc_context v; assert(vc_init(&v,c)); assert(vc_arm(&v,0));
    puts("time_ms,requested_mV,applied_mV,high_ticks,period_ticks,boost_enable");
    for (uint32_t t=0;t<=1600;++t) {
        if(t==450)assert(vc_request(&v,9300));
        if(t==1050)assert(vc_request(&v,8600));
        vc_tick(&v,t,true,7400);
        vc_outputs o=vc_get(&v);
        printf("%u,%u,%u,%u,%u,%u\n",t,o.requested_mV,o.applied_mV,
               o.high_ticks,v.cfg.period_ticks,o.boost_enable?1:0);
    }
}
int main(int argc,char **argv)
{
    if((argc==2 || argc==4) && strcmp(argv[1],"--trace")==0){
        vc_config tc=config();
        if(argc==4){tc.high_duty_low_mV=(uint32_t)strtoul(argv[2],NULL,10);
                    tc.low_duty_high_mV=(uint32_t)strtoul(argv[3],NULL,10);}
        trace(tc);return 0;
    }
    vc_context v;vc_config c=config();
    assert(!vc_init(NULL,c));
    c.request_max_mV=9800;c.low_duty_high_mV=10000;
    assert(!vc_init(&v,c));
    c.request_max_mV=9301;assert(!vc_init(&v,c));
    c.request_max_mV=VC_SERVO_COMMAND_MAX_MV;
    assert(vc_init(&v,c));
    assert(!vc_request(&v,9500));assert(!vc_request(&v,9800));assert(!vc_request(&v,10000));
    assert(!vc_request(&v,9400));assert(vc_request(&v,9300));
    c=config();
    assert(!vc_get(NULL).valid && !vc_get(NULL).boost_enable &&
           vc_get(NULL).high_ticks==UINT16_MAX);
    c.calibration_qualified=false;assert(vc_init(&v,c));assert(!vc_arm(&v,0));
    assert(!vc_get(&v).boost_enable && vc_get(&v).high_ticks==2400);
    c=config();assert(vc_init(&v,c));assert(vc_arm(&v,0));assert(!vc_arm(&v,1));
    vc_tick(&v,20,true,7400);vc_tick(&v,30,true,7400);
    assert(vc_get(&v).boost_enable);
    uint16_t low_voltage_ticks=vc_get(&v).high_ticks;
    assert(vc_request(&v,9300));
    for(uint32_t t=31;t<=900;++t)vc_tick(&v,t,true,7400);
    assert(vc_get(&v).applied_mV==9300);
    assert(vc_get(&v).high_ticks<low_voltage_ticks); /* Correct inverse polarity. */
    uint64_t held=v.applied_uV;uint16_t held_ticks=vc_get(&v).high_ticks;
    assert(!vc_request(&v,9301));assert(!vc_request(&v,8599));
    assert(vc_get(&v).high_ticks==held_ticks);
    assert(vc_request(&v,8600));
    vc_tick(&v,1900,true,7400); /* Long gap: no catch-up step. */
    assert(v.applied_uV==held && vc_get(&v).boost_enable && vc_get(&v).sample_hold);
    vc_tick(&v,1901,false,7400);assert(v.applied_uV==held);
    vc_tick(&v,1902,true,8500);assert(v.applied_uV==held); /* Boost cannot buck. */
    vc_tick(&v,1903,true,7400);assert(v.applied_uV==held-2000);
    /* A stale ADC must not qualify enable even if wall-clock settling elapsed. */
    assert(vc_init(&v,config()));assert(vc_arm(&v,0));
    for(uint32_t t=1;t<=100;++t)vc_tick(&v,t,false,7400);
    assert(!vc_get(&v).boost_enable);
    for(uint32_t t=101;t<=129;++t)vc_tick(&v,t,true,7400);
    assert(!vc_get(&v).boost_enable);
    vc_tick(&v,130,true,7400);assert(vc_get(&v).boost_enable);
    /* Timer wrap and random request/gap/freshness sequences preserve slew,
       valid command bounds, and active shared-rail enable. */
    uint32_t seed=0x3a5f17u,checks=0,active_checks=0;
    for(unsigned run=0;run<64;++run){
        uint32_t now=UINT32_MAX-40u;
        assert(vc_init(&v,config()));assert(vc_arm(&v,now));
        for(unsigned k=0;k<500;++k){
            seed=seed*1664525u+1013904223u;
            uint32_t target=8600u+(seed%701u);assert(vc_request(&v,target));
            uint32_t dt=(seed>>16)%25u+1u;now+=dt;
            bool fresh=(seed&7u)!=0;bool active=v.state==VC_ACTIVE;
            uint64_t old=v.applied_uV;
            vc_tick(&v,now,fresh,7400);
            uint64_t movement=v.applied_uV>old?v.applied_uV-old:old-v.applied_uV;
            assert(movement<=(uint64_t)2000*dt);
            if(!fresh||dt>20)assert(movement==0);
            if(active){assert(vc_get(&v).boost_enable);++active_checks;}
            assert(v.applied_uV>=8176000 && v.applied_uV<=9300000);
            assert(vc_get(&v).high_ticks<=2400);
            ++checks;
        }
    }
    assert(active_checks>1000);
    printf("PASS: voltage polarity/range, boot qualification, stale/gap hold, no active rail cut; %u randomized steps (%u active)\n",checks,active_checks);
    return 0;
}
