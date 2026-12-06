#include "uv_shutdown.h"
#include "power_control.h"
#include <assert.h>
#include <stdio.h>
static uv_config config(void) {return (uv_config){7200,7000,50,200,10,500,true};}
int main(void) {
    uv_context u;assert(uv_init(&u,config()));
    for(uint32_t t=0;t<1000;++t)uv_tick(&u,t,true,7400);
    assert(!u.warning&&!u.shutdown_requested);
    for(uint32_t t=1000;t<1020;++t)uv_tick(&u,t,true,6800);
    uv_tick(&u,1020,true,7400);assert(!u.shutdown_requested); /* Short sag. */
    for(uint32_t t=1021;t<=1250;++t)uv_tick(&u,t,true,6900);
    assert(u.warning&&u.shutdown_requested&&!u.ADC_fault);
    for(uint32_t t=1251;t<=1500;++t)uv_tick(&u,t,true,7500);
    assert(u.shutdown_requested); /* Load removal can recover the battery. */
    pm_context p;assert(pm_init(&p,(pm_config){false,20,5,1000}));
    pm_host_booted(&p);uint32_t s=pm_request_shutdown(&p,1500);
    assert(pm_mark_request_sent(&p,s)&&pm_shutdown_ack(&p,s));
    for(uint32_t t=1500;t<5000;++t)pm_sample_completion_checked(&p,t,true,false);
    assert(!pm_get_outputs(&p).main_power_kill&&pm_get_outputs(&p).host_power_required);
    assert(uv_init(&u,config()));
    for(uint32_t t=0;t<=500;++t)uv_tick(&u,t,false,0);
    assert(u.ADC_fault&&u.shutdown_requested); /* Request, never direct CUT. */
    assert(uv_init(&u,config()));uv_tick(&u,0,true,7400);uv_tick(&u,1000,true,7400);
    assert(u.ADC_fault&&u.shutdown_requested);
    assert(uv_init(&u,config()));
    for(uint32_t d=0;d<=201;++d)uv_tick(&u,UINT32_MAX-100u+d,true,6900);
    assert(u.shutdown_requested);
    uv_config c=config();c.ADC_qualified=false;assert(!uv_init(&u,c));
    puts("PASS: early UV warning/request, sag rejection, invalid ADC, wrap; normal shutdown still waits for final");
    return 0;
}
