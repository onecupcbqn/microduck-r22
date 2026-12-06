/* Run the real MCU report encoder and host parser together, without I/O. */
#define main rail_hardware_main
#include "rail_read.c"
#undef main
#include <assert.h>
#include "rail_feedback.h"
#include "shutdown_bus.h"

static uint32_t stamp=100000, grant_end;
static uint8_t pending, inbox[LINK_MAX_WIRE], emitted[LINK_MAX_WIRE];
static unsigned tx_size, count_tx;
uint32_t board_us(void) { return stamp; }
uint32_t board_ms(void) { return stamp/1000; }
bool board_uart_fault(void) { return false; }
void board_uart_init(void) {}
bool board_rx(uint8_t *byte,uint32_t *at) {
    if (!pending) return false;
    *byte=inbox[--pending];
    *at=stamp;
    return true;
}
bool board_tx(const uint8_t *data,uint16_t n,uint32_t end) {
    assert(end>stamp && n && n<=sizeof emitted);
    grant_end=end;
    memcpy(emitted,data,n);
    tx_size=n;
    ++count_tx;
    return true;
}
int board_tx_complete(uint32_t *done) { *done=stamp; return 1; }
uint16_t factory_vref(void) { return 1600; }

static struct receipt parse(const uint8_t *a,unsigned n,const uint8_t *b,unsigned m,uint16_t seq,unsigned *errors) {
    struct receipt r={.query_sequence=seq};
    link_parser p;
    link_init(&p,receive_frame,&r);
    for (unsigned i=0;i<n;i++) link_feed(&p,a[i],10*i);
    for (unsigned i=0;i<m;i++) link_feed(&p,b[i],(n+i)*10);
    *errors=p.errors;
    return r;
}

static void feed_mcu(const uint8_t *data,unsigned n) {
    for (unsigned i=0;i<n;i++) {
        inbox[0]=data[i];pending=1;stamp+=10;
        board_service_uart();
    }
    stamp+=350;
    board_service_uart();
    board_service_uart();
}
static void wait_for_next_grant(void) {
    if (stamp<grant_end) stamp=grant_end;
    board_service_uart();
}

int main(void) {
    assert(sd_crc32c((const uint8_t *)"123456789",9)==0xe3069283);
    const uint16_t seq=0xfafc; /* Both sequence bytes require escaping for UBTECH coexistence. */
    uint8_t q[LINK_MAX_WIRE];
    unsigned n=link_encode(q,sizeof q,LINK_HOST,LINK_BODY,RAIL_QUERY,seq,query_payload,4);
    assert(n>0);
    for (unsigned i=0;i<n;i++) assert(q[i]!=0xfa && q[i]!=0xfc);
    board_adc scan={.valid=true,.at_ms=95,.raw={1650,1236,2,1999,1455}};
    rail_feedback_init();
    rail_feedback_sample(&scan);
    feed_mcu(q,n);
    unsigned errors;
    assert(count_tx==1);
    struct receipt only=parse(q,n,NULL,0,seq,&errors);
    assert(!errors && only.echo && !only.valid && only.replies==0);
    struct receipt r=parse(q,n,emitted,tx_size,seq,&errors);
    assert(!errors && r.echo && r.valid && r.replies==1 && r.sample.sequence==1);
    assert(r.sample.servo_mv>6527.5 && r.sample.servo_mv<6527.7);
    assert(r.sample.main_mv>7371.2 && r.sample.main_mv<7371.4);
    assert(r.sample.report_ms-r.sample.sample_ms<=30);
    assert(!parse(q,n,emitted,tx_size,seq+1,&errors).valid);
    struct receipt dup=parse(emitted,tx_size,emitted,tx_size,seq,&errors);
    assert(!errors && dup.replies==2);
    uint8_t wrong[LINK_MAX_WIRE];
    memcpy(wrong,emitted,tx_size);
    wrong[2]^=1;
    assert(!parse(q,n,wrong,tx_size,seq,&errors).valid && errors);
    const uint8_t servo_echo[]={0x00,0xfa,0xaf,14,3,0,0,0,0,17,0xed};
    assert(!parse(servo_echo,sizeof servo_echo,q,n,seq,&errors).valid);
    /* The first query already owns all 11 ms, even after its report finished.
     * Inject two valid requests inside that same slot, including one near its end. */
    uint32_t first_grant_end=grant_end;
    feed_mcu(q,n);
    assert(count_tx==1 && grant_end==first_grant_end);
    stamp=first_grant_end-(10*n+351u);
    feed_mcu(q,n);
    assert(count_tx==1 && stamp==first_grant_end-1 && grant_end==first_grant_end);
    stamp+=40000;
    feed_mcu(q,n);
    assert(count_tx==2 && !parse(q,n,emitted,tx_size,seq,&errors).valid);
    wait_for_next_grant();
    scan.at_ms=board_ms();scan.raw[4]=0;rail_feedback_sample(&scan);
    feed_mcu(q,n);
    assert(count_tx==3 && !parse(q,n,emitted,tx_size,seq,&errors).valid);
    wait_for_next_grant();
    scan.at_ms=board_ms();scan.raw[4]=1455;scan.raw[1]=4095;rail_feedback_sample(&scan);
    feed_mcu(q,n);
    assert(count_tx==4 && !parse(q,n,emitted,tx_size,seq,&errors).valid);
    wait_for_next_grant();
    scan.at_ms=board_ms();scan.raw[1]=1236;scan.valid=false;rail_feedback_sample(&scan);
    feed_mcu(q,n);
    assert(count_tx==5 && !parse(q,n,emitted,tx_size,seq,&errors).valid);
    assert(advanced(0,UINT32_MAX) && !advanced(1,1) && !advanced(14,18));
    puts("PASS: MCU-to-host report + conversion, CRC32C, escaping, echo/servo/sequence rejection, duplicate, 11ms slot and repeated collisions, stale, VREF, saturation, invalid ADC, counter wrap.");
}
