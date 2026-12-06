#include "hub.h"
#include "lease.h"
#include <string.h>
static body_hub hub;
static unload_lease lease;
static uint8_t regs[128][256];
static uint32_t last_ms,faults;
static int rd(void *u,uint8_t a,uint8_t r,uint8_t *p,uint16_t n){
    (void)u;if((faults&1u&&a==0x19)||(faults&2u&&a==0x68))return -1;
    memcpy(p,regs[a]+r,n);return 0;
}
static int wr(void *u,uint8_t a,uint8_t r,uint8_t v){(void)u;if(!(faults&4u))regs[a][r]=v;return 0;}
extern boot_store_ops test_boot_ops(void);
int fx_store_start(uint32_t ms,uint32_t us,int qualified,int timer){
    memset(regs,0,sizeof(regs));regs[0x19][0]=0x1e;regs[0x68][0]=0x0f;regs[0x19][0x7c]=3;last_ms=ms;faults=0;
    return hub_start_from_store(&hub,test_boot_ops(),ms,us,qualified,timer,true,rd,wr,0);
}
uint32_t fx_boot(void){return hub.sensor.boot;}
int fx_init(uint32_t boot,uint32_t ms,uint32_t us,int qualified,int timer){
    memset(&lease,0,sizeof(lease));
    memset(regs,0,sizeof(regs));regs[0x19][0]=0x1e;regs[0x68][0]=0x0f;regs[0x19][0x7c]=3;
    regs[0x19][0x16]=0xa8;regs[0x19][0x17]=0x2a; /* +1g Z */
    regs[0x68][2]=0x9a;regs[0x68][3]=0x19; /* approx +100 dps X */
    last_ms=ms;faults=0;return hub_init(&hub,boot,ms,us,qualified,timer,true,rd,wr,0);
}
void fx_tick(uint32_t ms,uint32_t us){
    if(ms!=last_ms){
        last_ms=ms;
        if(ms%10u==0&&!(faults&8u))body_drdy(&hub.sensor,3,ms);
        if(ms%5u==0&&!(faults&16u)){
            body_adc(&hub.sensor,1656,1514,3300000,!(faults&32u),ms);
            hub.sensor.vdda_mv=3300;hub.sensor.ntc_adc=2048;hub.sensor.current_adc=248;
        }
    }
    hub_tick(&hub,ms,us);
    unload_tick(&lease);
}
int fx_lease_init(int qualified,int reply_us){
    unload_config c={0};c.qualified=qualified!=0;c.reply_max_us=(uint16_t)reply_us;
    for(unsigned i=0;i<UNLOAD_COUNT;i++)c.ids[i]=(uint8_t)(i+1);
    return unload_init(&lease,&hub,c);
}
void fx_feed(uint8_t b,uint32_t rx_us){unload_feed(&lease,b,rx_us);}
int fx_take(uint8_t *out){return unload_take_tx(&lease,out);}
void fx_done(int drained){unload_tx_done(&lease,drained!=0);}
uint32_t fx_request(void){return hub_shutdown_request(&hub);}
void fx_fault(uint32_t f){faults=f;}
void fx_reg(uint8_t a,uint8_t r,uint8_t v){regs[a][r]=v;}
int fx_kill(void){return pm_get_outputs(&hub.power).main_power_kill;}
int fx_state(void){return hub.power.state;}
int fx_ack(void){return hub.power.ack_received;}
int fx_armed(void){return hub.shutdown.armed;}
int fx_final(void){return hub.shutdown.final_seen;}
uint32_t fx_ack_at(void){return hub.power.prototype_ack_at;}
uint32_t fx_rejected(void){return hub.rejected;}
uint32_t fx_accepted(void){return hub.accepted;}
uint32_t fx_cancelled(void){return hub.cancelled;}
void fx_uart_fault(void){unload_uart_fault(&lease);}
int fx_lease_active(void){return lease.active;}
int fx_lease_status(void){return lease.status;}
int fx_lease_acked(void){return lease.acked;}
int fx_lease_attempted(void){return lease.attempted;}
int fx_request_sent(void){return hub.power.request_sent;}
void fx_key(uint32_t now,int valid,int pressed){unload_key_sample(&lease,now,valid!=0,pressed!=0);}
int fx_event(void){return (int)lease.event_id;}
void fx_event_limit(void){lease.event_id=0xffffffffu;}
void fx_pause(void){pm_toggle_pause(&hub.power);unload_tick(&lease);}
void fx_adc(uint16_t bat,uint16_t servo,uint32_t sampled){body_adc(&hub.sensor,bat,servo,3300000,1,sampled);}
uint16_t fx_ram_bytes(void){return sizeof(hub);}
int fx_encode(uint8_t *out,int src,int dst,int kind,uint16_t seq,const uint8_t *payload,uint16_t n){return link_encode(out,LINK_MAX_WIRE,src,dst,kind,seq,payload,n);}
