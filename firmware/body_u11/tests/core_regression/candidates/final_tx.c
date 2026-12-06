#include "final_tx.h"
static bool wait_flag(final_tx_ops *o,bool (*flag)(void *),uint32_t limit) {
    for(uint32_t t=0;t<=limit;++t) {
        if(flag(o->user))return true;
        if(t<limit)o->busy_delay_us(o->user,1);
    }
    return false;
}
final_tx_result final_tx_send(final_tx_ops o,const uint8_t *b,size_t n,
                             uint32_t limit,uint32_t guard,bool qualified) {
    if(!qualified)return FINAL_TX_NOT_QUALIFIED;
    if(!b || !n || n>128 || !limit || limit>100000 || guard>10000 ||
       !o.enable_TX || !o.TX_room || !o.TX_fully_empty || !o.write_byte ||
       !o.busy_delay_us)return FINAL_TX_BAD_CONFIG;
    if(!o.enable_TX(o.user,true)) {
        (void)o.enable_TX(o.user,false);
        return FINAL_TX_OE_FAILED;
    }
    final_tx_result result=FINAL_TX_DONE;
    for(size_t i=0;i<n;++i) {
        if(!wait_flag(&o,o.TX_room,limit)) {result=FINAL_TX_ROOM_TIMEOUT;goto release;}
        o.write_byte(o.user,b[i]);
    }
    if(!wait_flag(&o,o.TX_fully_empty,limit)) {result=FINAL_TX_DRAIN_TIMEOUT;goto release;}
    o.busy_delay_us(o.user,guard);
release:
    if(!o.enable_TX(o.user,false))return FINAL_TX_OE_FAILED;
    return result;
}
