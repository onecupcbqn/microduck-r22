#include "button_control.h"
#include "power_control.h"
#include "voltage_control.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static key_config cfg(void){key_config c={2000,20,20,40,20};return c;}
static unsigned shorts,longs;
static void take(key_event e){if(e==KEY_SHORT)++shorts;if(e==KEY_LONG)++longs;}
static void segment(key_context *k,uint32_t *t,unsigned count,bool pressed,bool valid){
    for(unsigned i=0;i<count;++i){++*t;take(key_sample(k,*t,valid,pressed));}
}
static int replay(const char *path)
{
    FILE *f=fopen(path,"r");assert(f);char line[256];assert(fgets(line,sizeof line,f));
    key_context k;assert(key_init(&k,cfg()));unsigned s=0,l=0;
    while(fgets(line,sizeof line,f)){
        unsigned t,p;assert(sscanf(line,"%u,%u",&t,&p)==2);
        key_event e=key_sample(&k,t,true,p!=0);
        if(e==KEY_SHORT){++s;printf("SHORT,%u\n",t);}
        if(e==KEY_LONG){++l;printf("LONG,%u\n",t);}
    }
    fclose(f);printf("EVENT_COUNTS,%u,%u\n",s,l);return 0;
}
int main(int argc,char **argv)
{
    if(argc==3 && strcmp(argv[1],"--replay")==0)return replay(argv[2]);
    key_context k;uint32_t t=0;assert(key_init(&k,cfg()));
    segment(&k,&t,3000,true,true);assert(!shorts&&!longs); /* Boot-held ignored. */
    segment(&k,&t,50,false,true);segment(&k,&t,100,true,true);
    segment(&k,&t,30,false,true);assert(shorts==1 && longs==0);
    segment(&k,&t,2200,true,true);assert(shorts==1 && longs==1);
    segment(&k,&t,100,false,true);assert(shorts==1 && longs==1); /* No extra pause. */
    segment(&k,&t,2,true,true);segment(&k,&t,50,false,true);assert(shorts==1);
    segment(&k,&t,1900,true,true);segment(&k,&t,100,true,false);
    segment(&k,&t,500,true,true);segment(&k,&t,100,false,true);assert(longs==1);
    /* Wrap-safe duration recognition. */
    assert(key_init(&k,cfg()));t=UINT32_MAX-1000u;
    segment(&k,&t,50,false,true);segment(&k,&t,2200,true,true);
    segment(&k,&t,30,false,true);assert(longs==2 && shorts==1);
    /* Integration: pause or a normal shutdown request must preserve the
       shared regulator. UART ACK still must not authorize a main CUT. */
    pm_context pm;pm_config pc={false,20,10,1000};assert(pm_init(&pm,pc));pm_host_booted(&pm);
    vc_context vc;vc_config c={8176,9721,8600,9300,2000,30,20,150,2400,true};
    assert(vc_init(&vc,c)&&vc_arm(&vc,0));
    for(uint32_t n=1;n<=500;++n)vc_tick(&vc,n,true,7400);
    assert(vc_get(&vc).boost_enable);uint16_t duty=vc_get(&vc).high_ticks;
    pm_toggle_pause(&pm);assert(pm_get_outputs(&pm).host_power_required);
    assert(!pm_get_outputs(&pm).motor_commands_permitted);
    uint32_t session=pm_request_shutdown(&pm,500);
    assert(pm_mark_request_sent(&pm,session)&&pm_shutdown_ack(&pm,session));
    for(uint32_t n=501;n<10000;++n){
        pm_sample_completion(&pm,n,true);vc_tick(&vc,n,true,7400);
        assert(pm_get_outputs(&pm).host_power_required && !pm_get_outputs(&pm).main_power_kill);
        assert(vc_get(&vc).boost_enable && vc_get(&vc).high_ticks==duty);
    }
    assert(pm_get_outputs(&pm).shutdown_overdue);
    puts("PASS: boot-held/glitch/short/long/gap/wrap classification; pause, ACK and overdue shutdown retain shared supply");
    return 0;
}
