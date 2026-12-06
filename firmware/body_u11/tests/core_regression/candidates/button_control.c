#include "button_control.h"
#include <stddef.h>
#include <string.h>
bool key_init(key_context *k,key_config c)
{
    if(k==NULL)return false;
    memset(k,0,sizeof(*k));
    if(c.long_ms<100 || c.long_ms>60000 || !c.minimum_press_ms ||
       c.minimum_press_ms>=c.long_ms || !c.release_ms || c.release_ms>1000 ||
       !c.startup_release_ms || c.startup_release_ms>1000 ||
       !c.max_gap_ms || c.max_gap_ms>1000)return false;
    k->cfg=c;k->state=KEY_WAIT_RELEASE;k->initialized=true;return true;
}
key_event key_sample(key_context *k,uint32_t now,bool valid,bool pressed)
{
    if(k==NULL||!k->initialized)return KEY_NONE;
    bool gap=k->sample_seen && (uint32_t)(now-k->last_ms)>k->cfg.max_gap_ms;
    k->sample_seen=true;k->last_ms=now;
    if(!valid||gap){k->state=KEY_WAIT_RELEASE;k->release_tracking=false;return KEY_NONE;}
    switch(k->state){
    case KEY_WAIT_RELEASE:
        if(pressed){k->release_tracking=false;return KEY_NONE;}
        if(!k->release_tracking){k->release_tracking=true;k->release_since=now;}
        if((uint32_t)(now-k->release_since)>=k->cfg.startup_release_ms){
            k->state=KEY_READY;k->long_fired=false;
        }
        return KEY_NONE;
    case KEY_READY:
        if(pressed){k->state=KEY_PRESSED;k->press_since=now;k->long_fired=false;}
        return KEY_NONE;
    case KEY_PRESSED:
        if(!pressed){k->state=KEY_RELEASING;k->release_since=now;k->press_duration=now-k->press_since;return KEY_NONE;}
        if(!k->long_fired && (uint32_t)(now-k->press_since)>=k->cfg.long_ms){
            k->long_fired=true;return KEY_LONG;
        }
        return KEY_NONE;
    case KEY_RELEASING:
        if(pressed){k->state=KEY_PRESSED;return KEY_NONE;}
        if((uint32_t)(now-k->release_since)<k->cfg.release_ms)return KEY_NONE;
        k->state=KEY_READY;
        return !k->long_fired && k->press_duration>=k->cfg.minimum_press_ms ? KEY_SHORT:KEY_NONE;
    }
    return KEY_NONE;
}
