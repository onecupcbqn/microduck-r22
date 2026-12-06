#include "voltage_control.h"
#include <assert.h>
#include <stdio.h>

static vc_config config(void)
{
    /* Existing positional initializer: synthetic, NOT board calibration. */
    vc_config c = {8176,9721,8600,9300,2000,30,20,150,2400,true};
    return c;
}

static void sample(vc_context *v, uint32_t t, uint32_t out)
{
    vc_tick_feedback(v,t,true,7400,true,t,out);
}

static void hold_check(vc_context *v, uint64_t base, int32_t trim, uint16_t ticks)
{
    vc_outputs o=vc_get(v);
    assert(v->applied_uV==base && o.feedback_trim_uV==trim && o.high_ticks==ticks);
    assert(o.boost_enable && o.sample_hold);
}

int main(void)
{
    vc_context v;
    vc_config c=config();
    assert(VC_SERVO_COMMAND_MAX_MV==9300);
    assert(!vc_enable_feedback(NULL,true));
    c.calibration_qualified=false;
    assert(vc_init(&v,c));
    assert(vc_enable_feedback(&v,true));
    assert(!vc_arm(&v,0) && !vc_get(&v).boost_enable);
    c=config();c.period_ticks=100;
    assert(vc_init(&v,c) && !vc_enable_feedback(&v,true));
    c=config();c.request_min_mV=8200;
    assert(vc_init(&v,c) && !vc_enable_feedback(&v,true));
    c=config();c.request_max_mV=9301;
    assert(!vc_init(&v,c));
    c=config();
    assert(vc_init(&v,c) && !vc_enable_feedback(&v,false));
    assert(vc_enable_feedback(&v,true));
    assert(vc_get(&v).high_ticks==2400); /* No idle PWM jump. */
    assert(vc_arm(&v,0) && !vc_enable_feedback(&v,true));
    assert(!vc_request(&v,9301) && !vc_request(&v,9500));
    assert(vc_request(&v,9300));
    for(uint32_t t=5;t<=100;t+=5)
        vc_tick_feedback(&v,t,true,7400,false,t,8200);
    assert(v.state==VC_SETTLING && !vc_get(&v).boost_enable);
    for(uint32_t t=105;t<=700;t+=5) sample(&v,t,8200);
    assert(v.state==VC_ACTIVE && v.applied_uV==9250000);
    int32_t before=v.feedback_trim_uV;
    uint16_t before_ticks=vc_get(&v).high_ticks;
    for(uint32_t t=705;t<=900;t+=5) sample(&v,t,9100);
    assert(v.feedback_trim_uV>before && vc_get(&v).high_ticks<before_ticks);
    before=v.feedback_trim_uV;before_ticks=vc_get(&v).high_ticks;
    for(uint32_t t=905;t<=1100;t+=5) sample(&v,t,9400);
    assert(v.feedback_trim_uV<before && vc_get(&v).high_ticks>before_ticks);

    /* Every failure holds both PWM components and preserves the common rail. */
    uint64_t base=v.applied_uV;
    int32_t trim=v.feedback_trim_uV;
    uint16_t ticks=vc_get(&v).high_ticks;
    assert(vc_request(&v,8600)); /* An invalid read also freezes this new ramp. */
    vc_tick_feedback(&v,1105,true,7400,true,1084,9000);hold_check(&v,base,trim,ticks);
    vc_tick_feedback(&v,1110,true,7400,true,1111,9000);hold_check(&v,base,trim,ticks);
    vc_tick_feedback(&v,1115,true,7400,true,1115,0);hold_check(&v,base,trim,ticks);
    vc_tick_feedback(&v,1120,true,7400,true,1120,18001);hold_check(&v,base,trim,ticks);
    vc_tick_feedback(&v,1125,false,7400,true,1125,9000);hold_check(&v,base,trim,ticks);
    vc_tick_feedback(&v,1130,true,8500,true,1130,9000);hold_check(&v,base,trim,ticks);
    sample(&v,1151,9000);hold_check(&v,base,trim,ticks); /* >20 ms tick gap. */
    vc_tick(&v,1156,true,7400);hold_check(&v,base,trim,ticks);
    sample(&v,121156,9000);hold_check(&v,base,trim,ticks); /* Shutdown wait/pause. */
    sample(&v,121161,9000);
    assert(v.applied_uV==base-10000 && v.feedback_trim_uV==trim);
    assert(vc_get(&v).boost_enable && !vc_get(&v).sample_hold);

    /* Time wrap, trim/physical endpoint saturation and immediate unwinding. */
    uint32_t now=UINT32_MAX-50;
    assert(vc_init(&v,config()) && vc_enable_feedback(&v,true) && vc_arm(&v,now));
    assert(vc_request(&v,9300));
    for(unsigned k=0;k<3200;++k){now+=5;sample(&v,now,7000);}
    assert(v.feedback_trim_uV==350000 && vc_get(&v).feedback_saturated);
    ticks=vc_get(&v).high_ticks;
    for(unsigned k=0;k<40;++k){now+=5;sample(&v,now,9600);}
    assert(v.feedback_trim_uV<350000 && vc_get(&v).high_ticks>ticks);
    for(unsigned k=0;k<3200;++k){now+=5;sample(&v,now,12000);}
    assert(v.feedback_trim_uV==-350000 && vc_get(&v).feedback_saturated);
    trim=v.feedback_trim_uV;
    for(unsigned k=0;k<40;++k){now+=5;sample(&v,now,7000);}
    assert(v.feedback_trim_uV>trim); /* No hidden integral beyond limit. */
    assert(vc_get(&v).boost_enable && vc_get(&v).requested_mV==9300);
    /* At the low target the calibrated PWM endpoint bounds negative trim. */
    c=config();c.request_min_mV=8500;
    assert(vc_init(&v,c) && vc_enable_feedback(&v,true) && vc_arm(&v,now));
    for(unsigned k=0;k<4000;++k){now+=5;sample(&v,now,12000);}
    assert(vc_get(&v).high_ticks==2400 && vc_get(&v).feedback_saturated);
    assert(v.feedback_trim_uV==-274000); /* Physical endpoint anti-windup. */

    /* Old API stays feedforward-only when the optional mode is never enabled. */
    assert(vc_init(&v,config()) && vc_arm(&v,0) && vc_request(&v,9300));
    for(uint32_t t=5;t<=700;t+=5) vc_tick(&v,t,true,7400);
    assert(vc_get(&v).applied_mV==9300 && !v.feedback_enabled);
    printf("PASS focused feedback API: qualification, inverse PWM, 9300 request cap, "
           "stale/invalid/gap/pause hold, shared BOOST_EN, wrap, anti-windup, old API; "
           "sizeof(vc_context)=%zu\n",sizeof(v));
    return 0;
}
