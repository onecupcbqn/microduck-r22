#include "lease.h"
#include <string.h>
enum {GUARD=1,NEXT,WAIT,REPLY,DRAIN,FAULT};
static int reached(uint32_t now,uint32_t at){return (uint32_t)(now-at)<0x80000000u;}
static uint32_t get16(const uint8_t *p){return (uint32_t)p[0]|(uint32_t)p[1]<<8;}
#ifndef BODY_LIFECYCLE
static uint32_t get32(const uint8_t *p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
#else
#define get32 get_aligned32
#endif
#ifdef BODY_LIFECYCLE
#include "aligned_fields.h"
#else
static void put16(uint8_t *p,uint16_t v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);}
static void put32(uint8_t *p,uint32_t v){for(unsigned i=0;i<4;i++)p[i]=(uint8_t)(v>>(8*i));}
#endif
static bool waiting(const unload_lease *l){return l->hub->power.state==PM_SHUTDOWN_WAIT||l->hub->power.state==PM_SHUTDOWN_OVERDUE;}
static void observe(unload_lease *l){
    body_hub *h=l->hub;uint8_t state=(uint8_t)h->power.state;
    bool changed=waiting(l)?l->observed_session!=h->power.session:
        state==PM_PAUSED&&l->observed_state!=PM_PAUSED;
    l->observed_state=state;
    if(!changed)return;
    if(waiting(l))l->observed_session=h->power.session;
    if(l->event_id==0xffffffffu){unload_uart_fault(l);return;}
    ++l->event_id;l->reason=waiting(l)?UL_SHUTDOWN:UL_PAUSE;
    l->cause_at=waiting(l)?h->power.requested_at:h->now_ms;
    /* No host motion is possible inside this lease: an in-progress stop set
     * also satisfies a newer pause/shutdown event, without a second15-frame burst. */
    if(l->active&&!l->completed&&(l->phase==NEXT||l->phase==WAIT)){
        l->target_event=l->event_id;l->target_reason=l->reason;l->session=h->power.session;
    }
}
static void power_payload(unload_lease *l,uint8_t *s){
    body_hub *h=l->hub;memcpy(s,"DKRQ",4);s[4]=2;s[6]=40;s[7]=(uint8_t)h->power.state;
    s[5]=(waiting(l)?1u:0u)|(h->shutdown.armed?2u:0u)|(h->power.ack_received?4u:0u)|
        (h->protection.uv.warning?8u:0u)|(h->protection.uv.ADC_fault?16u:0u)|(h->uart_fault?32u:0u);
    put32(s+8,h->sensor.boot);put32(s+12,h->power.session);
    if(h->shutdown.armed)memcpy(s+16,h->shutdown.nonce,16);
#ifdef BODY_LIFECYCLE
    if(h->power.state==PM_RUNNING||h->power.state==PM_PAUSED)board_voltage_status(s+16);
#endif
    put32(s+32,h->power.requested_at);put32(s+36,sd_crc32c(s,36));
}
static void response(unload_lease *l){
    _Alignas(4) uint8_t p[104]={0};uint8_t kind=LINK_STATE;uint16_t n=104;
    if(waiting(l)||l->target_event!=l->seen_event){
        kind=UNLOAD_REPORT_KIND;n=76;power_payload(l,p);memcpy(p+40,"DKUL",4);
        p[44]=2;p[45]=l->status;p[46]=l->roster_count;p[47]=l->target_reason;
        put32(p+48,l->hub->sensor.boot);put32(p+52,l->target_event);
        put16(p+56,l->attempted);put16(p+58,l->acked);
        put32(p+60,l->cause_at);put32(p+64,l->finished_us);
        put32(p+68,l->acked?l->last_stop_us-l->first_stop_us:0);put32(p+72,sd_crc32c(p,72));
    }else{
        l->hub->sensor.now=l->hub->now_ms;body_snapshot(&l->hub->sensor,p);power_payload(l,p+64);
    }
    l->tx_n=link_encode(l->hub->tx,sizeof(l->hub->tx),LINK_BODY,LINK_HOST,kind,l->seq,p,n);
    /* No late frame may extend the host's ownership reservation. */
    uint32_t need=(uint32_t)l->tx_n*10u+50u;
    if(reached(l->hub->now_us+need,l->lease_end)){l->phase=FAULT;++l->faults;return;}
    l->pending=1;l->tx_native=0;l->phase=REPLY;
}
static void finish_stops(unload_lease *l,uint8_t status){
    l->status=status;l->completed=1;l->finished_us=l->hub->now_us;response(l);
}
static void receive(void *u,uint8_t src,uint8_t dst,uint8_t kind,uint16_t seq,const uint8_t *p,uint16_t n,uint32_t rx){
#ifdef BODY_LIFECYCLE
    p=__builtin_assume_aligned(p,4);
#endif
    unload_lease *l=u;body_hub *h=l->hub;
#if defined(BODY_LIFECYCLE) && defined(__arm__)
    if(kind>=8&&kind<=10){
        if(!l->faults&&src==LINK_HOST&&dst==LINK_BODY&&h->now_us-rx<=1000u&&
           (h->power.state==PM_RUNNING||h->power.state==PM_PAUSED))
            board_control_request(kind,seq,p,n);
        return;
    }
#endif
    if(kind!=LEASE_KIND){
        if(!l->faults&&(kind==LINK_READY||kind==LINK_ACK||kind==LINK_FINAL)&&
           waiting(l)&&l->completed&&
#ifndef BODY_LIFECYCLE
           l->status==UL_ACKED&&
#endif
           l->target_reason==UL_SHUTDOWN&&
           l->target_event==l->event_id&&l->session==h->power.session)
            l->control_receive(l->control_user,src,dst,kind,seq,p,n,rx);
        else ++l->rejected;
        return;
    }
    if(l->active||l->faults||src!=LINK_HOST||dst!=LINK_BODY||n!=12||p[0]!=2||p[1]||
       get16(p+2)!=LEASE_MAX_US||h->now_us-rx>500u){++l->rejected;return;}
    uint32_t seen=get32(p+4)==h->sensor.boot?get32(p+8):0;
    if(seen&&(seen>l->target_event||(seen==l->target_event&&!l->completed))){++l->rejected;return;}
    l->seen_event=seen;
    l->active=1;h->inflight=1;l->phase=GUARD;l->pending=0;l->inflight=0;l->seq=seq;l->lease_start=rx;
    l->lease_end=rx+LEASE_MAX_US;l->last_rx=rx;l->rx_n=0;l->tx_n=0;
}
#if defined(BODY_LIFECYCLE) && defined(__arm__)
#include "firmware_config.h"
/* The builder validates the actual linked ROM roster before exporting HEX.
   No runtime copy of the immutable roster or reply guard is needed. */
#define STOP_ID(l,i) (target_config.ids[(i)])
#define STOP_QUALIFIED(l) (target_qualifications&QUAL_STOP)
#define STOP_WINDOW(l) (target_config.stop_reply_us)
void unload_start_board(unload_lease *l,body_hub *h){
    l->hub=h;
    while(l->roster_count<UNLOAD_COUNT && target_config.ids[l->roster_count])++l->roster_count;
    l->control_receive=h->parser.receive;l->control_user=h->parser.user;
    link_init(&h->parser,receive,l);
}
#else
#define STOP_ID(l,i) ((l)->cfg.ids[(i)])
#define STOP_QUALIFIED(l) ((l)->cfg.qualified)
#define STOP_WINDOW(l) ((l)->cfg.reply_max_us)
#endif
bool unload_init(unload_lease *l,body_hub *h,unload_config cfg){
    if(!l||!h||!h->initialized||h->parser.receive==receive||cfg.reply_max_us<100u||cfg.reply_max_us>6000u)return false;
    unsigned count=UNLOAD_COUNT;
#ifdef BODY_LIFECYCLE
    while(count&&!cfg.ids[count-1])--count;
#endif
    if(!count)return false;
    for(unsigned i=0;i<count;i++){
        if(!cfg.ids[i]||cfg.ids[i]>240)return false;
        for(unsigned j=0;j<i;j++)if(cfg.ids[i]==cfg.ids[j])return false;
    }
    memset(l,0,sizeof(*l));l->hub=h;l->cfg=cfg;l->roster_count=(uint8_t)count;
    l->control_receive=h->parser.receive;l->control_user=h->parser.user;link_init(&h->parser,receive,l);return true;
}
void unload_tick(unload_lease *l){
    if(!l||!l->hub||!l->hub->initialized)return;
    body_hub *h=l->hub;observe(l);if(!l->active)return;
    if(l->phase==FAULT)return; /* owner remains inhibited until qualified recovery */
    if(reached(h->now_us,l->lease_end)){l->phase=FAULT;l->pending=0;++l->faults;return;}
    if(l->phase==GUARD){
#ifdef BODY_LIFECYCLE
        if(h->now_us-l->lease_start<300u)return;
#else
        if(h->now_us-l->lease_start<50u)return;
#endif
        if(!l->event_id){response(l);return;}
        if(l->target_event!=l->event_id){
            l->target_event=l->event_id;l->target_reason=l->reason;l->session=h->power.session;
            l->completed=0;l->attempted=l->acked=0;l->index=0;
            l->first_stop_us=l->last_stop_us=l->finished_us=0;l->status=UL_NONE;
        }
        if(l->completed){response(l);return;}
        if(!STOP_QUALIFIED(l)){finish_stops(l,UL_BLOCKED);return;}
        l->phase=NEXT;
    }
    if(l->phase==WAIT){
        if(l->inflight||l->pending)return;
        uint8_t *r=l->rx;unsigned n=l->rx_n;
        if(n>=11u&&!memcmp(r,l->hub->tx,11)){r+=11;n-=11;}
        else if(n>=10u&&!memcmp(r,l->hub->tx+1,10)){r+=10;n-=10;}
        bool quiet=h->now_us-l->last_rx>=50u;
        bool ack=quiet&&n==1u&&r[0]==(uint8_t)(0xaa+STOP_ID(l,l->index))&&
            !reached(l->last_rx,l->reply_deadline+1u);
        if(ack){l->acked|=(uint16_t)(1u<<l->index);l->last_stop_us=h->now_us;l->index++;l->phase=NEXT;}
        else if(reached(h->now_us,l->reply_deadline)&&quiet){l->index++;l->phase=NEXT;}
        else return;
    }
    if(l->phase==NEXT){
        if(l->index==l->roster_count){finish_stops(l,l->acked==((1u<<l->roster_count)-1u)?UL_ACKED:UL_MISSING_ACK);return;}
        /* Reserve the full possible native reply window, report, OE and service margin. */
        uint32_t need=110u+50u+STOP_WINDOW(l)+50u+1790u+50u+30u;
        if(reached(h->now_us+need,l->lease_end)){finish_stops(l,UL_DEADLINE);return;}
        uint8_t id=STOP_ID(l,l->index);
        const uint8_t stop[11]={0,0xfa,0xaf,id,1,0xff,0,0,0,(uint8_t)(id+1u+0xffu),0xed};
        memcpy(l->hub->tx,stop,11);l->tx_n=11;l->rx_n=0;l->pending=1;l->tx_native=1;l->phase=WAIT;
    }
}
void unload_feed(unload_lease *l,uint8_t b,uint32_t rx){
    if(!l||!l->hub||!l->hub->initialized)return;
    l->hub->seen_rx=1;l->hub->last_rx_us=rx;
    if(l->active){
        l->last_rx=rx;
        if(l->phase==WAIT){
            if(l->rx_n<sizeof(l->rx))l->rx[l->rx_n++]=b;
            else unload_uart_fault(l);
        }
        return; /* host control is forbidden inside the lease */
    }
    /* Legacy POLL/READY must not bypass unload-before-request ordering. */
    link_feed(&l->hub->parser,b,rx);
}
uint16_t unload_take_tx(unload_lease *l,uint8_t *out){
    if(!l||!l->hub||!l->hub->initialized)return 0;
    if(!l->active||l->phase==FAULT||!l->pending||l->inflight||!out)return 0;
    if(reached(l->hub->now_us+(uint32_t)l->tx_n*10u+50u,l->lease_end)){l->phase=FAULT;++l->faults;return 0;}
    if(out!=l->hub->tx)memcpy(out,l->hub->tx,l->tx_n);
    l->pending=0;l->inflight=1;
    if(l->tx_native){
        if(!l->attempted)l->first_stop_us=l->hub->now_us;
        l->attempted|=(uint16_t)(1u<<l->index);
    }
    return l->tx_n;
}
void unload_tx_done(unload_lease *l,bool drained){
    if(!l||!l->hub||!l->hub->initialized)return;
    if(!l->inflight)return;
    if(!drained){unload_uart_fault(l);return;}
    l->inflight=0;
    if(l->tx_native)l->reply_deadline=l->hub->now_us+STOP_WINDOW(l);
    else{
        if(waiting(l))(void)pm_mark_request_sent(&l->hub->power,l->hub->power.session);
        l->active=0;l->hub->inflight=0;l->phase=0;link_reset(&l->hub->parser);
    }
}
void unload_uart_fault(unload_lease *l){
    if(!l||!l->hub||!l->hub->initialized)return;
    l->phase=FAULT;l->pending=0;l->status=UL_UART_FAULT;++l->faults;hub_uart_fault(l->hub);
}
void unload_key_sample(unload_lease *l,uint32_t ms,bool valid,bool pressed){
    if(!l||!l->hub||!l->hub->initialized)return;
    hub_key_sample(l->hub,ms,valid,pressed);observe(l);
}
