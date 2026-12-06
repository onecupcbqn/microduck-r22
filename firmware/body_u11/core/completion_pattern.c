#include "completion_pattern.h"
#include <string.h>

enum { LOW_ARM_MS=30, PULSE_MIN_MS=60, PULSE_MAX_MS=140,
       FINAL_MS=30, MAX_GAP_MS=5 };
void cp_reset(cp_context *p) { memset(p,0,sizeof(*p)); }
static void lose(cp_context *p,uint32_t now,bool high) {
    p->state=CP_LOW; p->tracking_low=!high; p->low_ready=false; p->since=now;
}
bool cp_sample(cp_context *p,uint32_t now,bool valid,bool high) {
    if(!valid) { cp_reset(p); return false; }
    if(p->seen && (uint32_t)(now-p->last)>MAX_GAP_MS) lose(p,now,high);
    p->seen=true; p->last=now;
    uint32_t elapsed=(uint32_t)(now-p->since);
    switch(p->state) {
    case CP_LOW:
        if(!high) {
            if(!p->tracking_low) {p->tracking_low=true;p->since=now;}
            else if(elapsed>=LOW_ARM_MS) p->low_ready=true;
        } else if(p->low_ready) {p->state=CP_FIRST_HIGH;p->since=now;}
        else p->tracking_low=false;
        break;
    case CP_FIRST_HIGH:
        if(elapsed>PULSE_MAX_MS) lose(p,now,high);
        else if(!high) {
            if(elapsed<PULSE_MIN_MS) lose(p,now,high);
            else {p->state=CP_SEPARATOR;p->since=now;}
        }
        break;
    case CP_SEPARATOR:
        if(elapsed>PULSE_MAX_MS) lose(p,now,high);
        else if(high) {
            if(elapsed<PULSE_MIN_MS) lose(p,now,high);
            else {p->state=CP_FINAL_HIGH;p->since=now;}
        }
        break;
    case CP_FINAL_HIGH:
        if(!high) lose(p,now,high);
        else if(elapsed>=FINAL_MS) p->state=CP_DONE;
        break;
    case CP_DONE: break;
    }
    return p->state==CP_DONE;
}
