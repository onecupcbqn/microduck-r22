#include "uv_shutdown.h"
#include <string.h>
bool uv_init(uv_context *p,uv_config c) {
    if(!p || !c.ADC_qualified || c.shutdown_mV>=c.warning_mV ||
       !c.shutdown_mV || !c.warning_ms || !c.shutdown_ms ||
       !c.maximum_gap_ms || c.invalid_ms<c.maximum_gap_ms ||
       c.warning_ms>=UINT32_C(0x80000000) ||
       c.shutdown_ms>=UINT32_C(0x80000000) ||
       c.invalid_ms>=UINT32_C(0x80000000))return false;
    memset(p,0,sizeof(*p));p->cfg=c;return true;
}
void uv_tick(uv_context *p,uint32_t now,bool valid,uint16_t battery) {
    if(p->seen && (uint32_t)(now-p->last)>p->cfg.maximum_gap_ms) {
        p->warning_tracking=p->shutdown_tracking=false;
        if((uint32_t)(now-p->last)>=p->cfg.invalid_ms) {
            p->ADC_fault=true;p->shutdown_requested=true;
        }
    }
    p->seen=true;p->last=now;
    if(!valid) {
        p->warning_tracking=p->shutdown_tracking=false;
        if(!p->invalid_tracking) {p->invalid_tracking=true;p->invalid_since=now;}
        else if((uint32_t)(now-p->invalid_since)>=p->cfg.invalid_ms) {
            p->ADC_fault=true;p->shutdown_requested=true;
        }
        return;
    }
    p->invalid_tracking=false;
    if(battery<p->cfg.warning_mV) {
        if(!p->warning_tracking) {p->warning_tracking=true;p->warning_since=now;}
        else if((uint32_t)(now-p->warning_since)>=p->cfg.warning_ms)p->warning=true;
    } else p->warning_tracking=false;
    if(battery<p->cfg.shutdown_mV) {
        if(!p->shutdown_tracking) {p->shutdown_tracking=true;p->shutdown_since=now;}
        else if((uint32_t)(now-p->shutdown_since)>=p->cfg.shutdown_ms) {
            p->warning=true;p->shutdown_requested=true;
        }
    } else p->shutdown_tracking=false;
    /* Recovery after shedding never cancels an already-requested shutdown. */
}
