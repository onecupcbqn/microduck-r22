#include "hub.h"
#include <string.h>
#ifdef BODY_LIFECYCLE
#include "aligned_fields.h"
#define get32 get_aligned32
#else
static uint32_t get32(const uint8_t *p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
#endif
#ifndef BODY_REQUIRE_LEASE
static void put32(uint8_t *p,uint32_t v){for(unsigned i=0;i<4;++i)p[i]=(uint8_t)(v>>(8*i));}
#endif
static int due(uint32_t now,uint32_t then){return (uint32_t)(now-then)<0x80000000u;}
static void receive(void *u,uint8_t src,uint8_t dst,uint8_t kind,uint16_t seq,const uint8_t *p,uint16_t n,uint32_t rx_us){
#ifdef BODY_LIFECYCLE
    /* The MCU parser passes its aligned first-member buffer plus 8 bytes. */
    p=__builtin_assume_aligned(p,4);
#endif
    (void)seq;
    body_hub *h=u;uint32_t age=h->now_us-rx_us;
    if(src!=LINK_HOST||dst!=LINK_BODY||age>50000u){++h->rejected;return;}
    uint32_t rx_ms=h->now_ms-age/1000u;
#ifndef BODY_REQUIRE_LEASE
    if(kind==LINK_POLL){
        if(n||h->inflight||age>500u){++h->rejected;return;}
        uint8_t state[104]={0};h->sensor.now=h->now_ms;(void)body_table(&h->sensor,80,64,state);
        uint8_t *s=state+64;memcpy(s,"DKRQ",4);s[4]=2;s[6]=40;s[7]=(uint8_t)h->power.state;
        bool waiting=h->power.state==PM_SHUTDOWN_WAIT||h->power.state==PM_SHUTDOWN_OVERDUE;
        s[5]=(waiting?1u:0u)|(h->shutdown.armed?2u:0u)|(h->power.ack_received?4u:0u)|
             (h->protection.uv.warning?8u:0u)|(h->protection.uv.ADC_fault?16u:0u)|(h->uart_fault?32u:0u);
        put32(s+8,h->sensor.boot);put32(s+12,h->power.session);
        if(h->shutdown.armed)memcpy(s+16,h->shutdown.nonce,16);
        put32(s+32,h->power.requested_at);put32(s+36,sd_crc32c(s,36));
        h->tx_length=link_encode(h->tx,sizeof(h->tx),LINK_BODY,LINK_HOST,LINK_STATE,seq,state,104);
        h->pending=1;h->reply_due_us=rx_us+50u;return;
    }
#endif
    if(kind==LINK_READY){
        if(n!=36||memcmp(p,"DKRD\1\1\44",8)||
           get32(p+8)!=h->sensor.boot||get32(p+12)!=h->power.session||get32(p+32)!=sd_crc32c(p,32)||
           !(h->power.state==PM_SHUTDOWN_WAIT||h->power.state==PM_SHUTDOWN_OVERDUE)||
           (uint32_t)(rx_ms-h->power.requested_at)>=0x80000000u||
           (h->shutdown.armed&&memcmp(p+16,h->shutdown.nonce,16))){++h->rejected;return;}
        if(!sd_arm(&h->shutdown,h->power.session,p+16,rx_ms)||!pm_mark_request_sent(&h->power,h->power.session)){++h->rejected;return;}
        ++h->accepted;return;
    }
    if(!((kind==LINK_ACK&&n==32&&p[5]==SD_KIND_ACK)||(kind==LINK_FINAL&&n==32&&p[5]==SD_KIND_KERNEL_FINAL))){++h->rejected;return;}
    sd_result result=sd_receive_for_power(&h->shutdown,&h->power,p,n,true,h->now_ms,rx_ms);
    if(result==SD_REJECTED)++h->rejected;else ++h->accepted;
}
bool hub_init(body_hub *h,uint32_t boot,uint32_t ms,uint32_t us,bool kernel_qualified,bool timer,bool adc_qualified,
              body_read_fn r,body_write_fn w,void *io){
    if(!h)return false;
    memset(h,0,sizeof(*h));
    if(!boot||!r||!w)return false;
#ifndef BODY_LIFECYCLE
    if(!adc_qualified)return false;
#endif
    h->now_ms=ms;h->now_us=us;
    body_init(&h->sensor,boot,ms,r,w,io);
#ifdef BODY_LIFECYCLE
    if(timer)return false;
    h->power.cfg=(pm_config){kernel_qualified,20,5,1000};
    h->shutdown.cfg=(sd_config){20,50,200,kernel_qualified};
    h->key.initialized=true;
    h->protection.uv.last=ms;
    h->protection.initialized=adc_qualified;
#else
    if(!pm_init(&h->power,(pm_config){kernel_qualified,20,5,1000})||
       !sd_init(&h->shutdown,(sd_config){20,50,200,kernel_qualified}))return false;
    uv_config uv={PREFAB_UV_WARNING_MV,PREFAB_UV_SHUTDOWN_MV,PREFAB_UV_WARNING_MS,
        PREFAB_UV_SHUTDOWN_MS,PREFAB_UV_MAX_GAP_MS,PREFAB_UV_INVALID_MS,adc_qualified};
    if((adc_qualified&&!uv_init(&h->protection.uv,uv))||!key_init(&h->key,(key_config){2000,20,20,40,20}))return false;
    h->protection.uv.seen=true;h->protection.uv.last=ms;h->protection.initialized=adc_qualified;
    if(timer&&!pm_enable_prototype_timer(&h->power,120000u))return false;
#endif
    pm_host_booted(&h->power);link_init(&h->parser,receive,h);h->initialized=1;return true;
}
boot_result hub_start_from_store(body_hub *h,boot_store_ops ops,uint32_t ms,uint32_t us,bool qualified,bool timer,bool adc_qualified,body_read_fn r,body_write_fn w,void *io){
    if(!h)return BOOT_IO;
    memset(h,0,sizeof(*h));uint32_t epoch;boot_result result=boot_store_next(ops,&epoch);
    if(result!=BOOT_OK)return result;
    return hub_init(h,epoch,ms,us,qualified,timer,adc_qualified,r,w,io)?BOOT_OK:BOOT_IO;
}
void hub_tick(body_hub *h,uint32_t ms,uint32_t us){
    if(!h->initialized)return;
    h->now_ms=ms;h->now_us=us;h->sensor.now=ms;
#ifndef BODY_LIFECYCLE
    if(h->pending&&due(us,h->reply_due_us)&&(uint32_t)(us-h->reply_due_us)>500u){h->pending=0;++h->cancelled;}
#endif
    pm_tick(&h->power,ms);
    (void)prefab_uv_tick(&h->protection,&h->power,ms,h->sensor.adc_valid,h->sensor.adc_at,h->sensor.battery_mv);
    if(!h->pending&&!h->inflight){
        body_tick(&h->sensor,ms);
        if(!h->inflight&&!h->pending&&h->seen_rx&&(uint32_t)(h->now_us-h->last_rx_us)>=20000u)(void)sd_apply_to_power(&h->shutdown,&h->power,ms);
    }
}
void hub_feed(body_hub *h,uint8_t b,uint32_t rx_us){
    if(!h->initialized)return;
    if(h->inflight){++h->rejected;return;}
    if(h->pending){h->pending=0;++h->cancelled;}
    h->seen_rx=1;h->last_rx_us=rx_us;link_feed(&h->parser,b,rx_us);
}
uint16_t hub_take_tx(body_hub *h,uint8_t *out){
    if(!h->initialized||!out||!h->pending||h->inflight||!due(h->now_us,h->reply_due_us)||
       (uint32_t)(h->now_us-h->last_rx_us)<50u)return 0;
    memcpy(out,h->tx,h->tx_length);h->pending=0;h->inflight=1;return h->tx_length;
}
void hub_tx_done(body_hub *h,bool drained){
    if(!drained){++h->rejected;return;} /* Stay inhibited until a qualified recovery. */
    h->inflight=0;link_reset(&h->parser);
}
uint32_t hub_shutdown_request(body_hub *h){return h->initialized?pm_request_shutdown(&h->power,h->now_ms):0;}
#ifdef BODY_LIFECYCLE
bool hub_sync_action(body_hub *h,uint32_t boot,uint32_t clicks,uint8_t paused){
    if((h->power.state!=PM_RUNNING&&h->power.state!=PM_PAUSED)||
       h->sensor.boot!=boot||h->clicks!=clicks||paused>1)return false;
    h->power.state=paused?PM_PAUSED:PM_RUNNING;
    h->mode_synced=true;
    return true;
}
#endif
void hub_key_sample(body_hub *h,uint32_t now,bool valid,bool pressed){
    if(!h->initialized)return;
    key_event event=key_sample(&h->key,now,valid,pressed);
    if(event==KEY_SHORT){
#ifdef BODY_LIFECYCLE
        if(h->power.state==PM_RUNNING||h->power.state==PM_PAUSED){
            ++h->clicks;h->mode_synced=false;
        }
#else
        pm_toggle_pause(&h->power);
#endif
    }
    if(event==KEY_LONG)(void)hub_shutdown_request(h);
#ifdef BODY_LIFECYCLE
    if(event==KEY_FORCE)pm_emergency_cut(&h->power);
#endif
}
void hub_uart_fault(body_hub *h){
    if(!h->initialized)return;
    link_reset(&h->parser);h->pending=0;h->shutdown.final_seen=false;
    h->last_rx_us=h->now_us;h->seen_rx=1;h->uart_fault=1;++h->rejected;
    (void)hub_shutdown_request(h); /* request graceful shutdown; never direct CUT */
}
