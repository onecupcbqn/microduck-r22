#include "final_tx.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
typedef struct {
    uint32_t now,shift_end,next_room,released_at;
    unsigned bytes,enable_calls;
    bool OE,stuck_room,stuck_drain,fail_enable;
    uint8_t seen[128];
} mock_uart;
static bool enable(void *x,bool on) {
    mock_uart *m=x;++m->enable_calls;
    if(on && m->fail_enable)return false;
    m->OE=on;if(!on)m->released_at=m->now;return true;
}
static bool room(void *x) {
    mock_uart *m=x;return !m->stuck_room && m->now>=m->next_room;
}
static bool empty(void *x) {
    mock_uart *m=x;return !m->stuck_drain && m->now>=m->shift_end;
}
static void write_byte(void *x,uint8_t b) {
    mock_uart *m=x;assert(m->OE && room(m));
    /* UART115200-ish ten-bit character=87us. Allow one waiting byte while
       the previous character is still shifting. THRE precedes final TEMT. */
    m->next_room=m->shift_end;
    m->shift_end=(m->shift_end>m->now?m->shift_end:m->now)+87;
    m->seen[m->bytes++]=b;
}
static void delay(void *x,uint32_t us) {((mock_uart *)x)->now+=us;}
static final_tx_ops ops(mock_uart *m) {
    return (final_tx_ops){m,enable,room,empty,write_byte,delay};
}
int main(void) {
    uint8_t frame[32];for(unsigned i=0;i<32;++i)frame[i]=(uint8_t)i;
    mock_uart m={0};
    assert(final_tx_send(ops(&m),frame,32,3000,20,false)==FINAL_TX_NOT_QUALIFIED);
    assert(!m.enable_calls&&!m.bytes);
    assert(final_tx_send(ops(&m),frame,32,3000,20,true)==FINAL_TX_DONE);
    assert(m.bytes==32&&!memcmp(frame,m.seen,32)&&!m.OE);
    assert(m.released_at==32*87+20 && m.released_at>m.next_room+87);
    uint32_t released=m.released_at;
    memset(&m,0,sizeof m);m.stuck_room=true;
    assert(final_tx_send(ops(&m),frame,32,3000,20,true)==FINAL_TX_ROOM_TIMEOUT);
    assert(!m.OE&&!m.bytes&&m.now==3000);
    memset(&m,0,sizeof m);m.stuck_drain=true;
    assert(final_tx_send(ops(&m),frame,32,3000,20,true)==FINAL_TX_DRAIN_TIMEOUT);
    assert(!m.OE&&m.bytes==32);
    memset(&m,0,sizeof m);m.fail_enable=true;
    assert(final_tx_send(ops(&m),frame,32,3000,20,true)==FINAL_TX_OE_FAILED);
    assert(!m.OE&&!m.bytes&&m.enable_calls==2);
    printf("PASS: all32 chars incl final stop bit drain before OE release (%uus mock); room/drain/OE faults bounded\n",released);
    return 0;
}
