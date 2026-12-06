/* A read-only client grants an exclusive 11 ms reply slot; the BENCH can only
 * send the most recent completed ADC scan. Native servo commands are ignored. */
#include "rail_feedback.h"
#include "link.h"

enum { RAIL_READ = 9, RAIL_REPORT = 10, GRANT_US = 11000,
       TURN_US = 300, MAX_REQUEST_AGE_US = 500, MAX_SCAN_AGE_MS = 30 };
enum rail_state { LISTEN, TURNAROUND, SENDING, WAIT_SLOT_END };

static link_parser parser;
static uint8_t tx[2u*(28u+12u)+3u];
static enum rail_state state;
static uint16_t request_sequence;
static uint32_t request_at, sample_sequence;
static board_adc latest;

static void receive(void *user, uint8_t source, uint8_t destination, uint8_t kind,
                    uint16_t sequence, const uint8_t *data, uint16_t size, uint32_t at) {
    (void)user;
    if (source != LINK_HOST || destination != LINK_BODY || kind != RAIL_READ ||
        size != 4 || data[0] != 1 || data[1] != 0 ||
        ((uint16_t)data[2] | (uint16_t)data[3] << 8) != GRANT_US ||
        board_us()-at > MAX_REQUEST_AGE_US) return;
    request_sequence = sequence;
    request_at = at;
    state = TURNAROUND;
}

void rail_feedback_init(void) {
    link_init(&parser, receive, 0);
    board_uart_init();
}

void rail_feedback_sample(const board_adc *sample) {
    if (sample->valid) {
        latest = *sample;
        ++sample_sequence;
    } else {
        latest.valid = false;
    }
}

static void put16(uint8_t *p, uint16_t value) {
    p[0]=(uint8_t)value;
    p[1]=(uint8_t)(value>>8);
}
static void put32(uint8_t *p, uint32_t value) {
    put16(p,(uint16_t)value);
    put16(p+2,(uint16_t)(value>>16));
}

#ifndef RAIL_TEST
static uint16_t factory_vref(void) {
    return *(const volatile uint16_t *)0x1fff756au;
}
#else
extern uint16_t factory_vref(void);
#endif

static void send_sample(void) {
    uint8_t payload[28]={0};
    uint32_t now_ms=board_ms();
    payload[0]=1;
    payload[1]=latest.valid && now_ms-latest.at_ms <= MAX_SCAN_AGE_MS;
    put32(payload+4,sample_sequence);
    put32(payload+8,latest.at_ms);
    put32(payload+12,now_ms);
    for (unsigned i=0; i<5; ++i) put16(payload+16+2*i,latest.raw[i]);
    put16(payload+26,factory_vref());
    uint16_t size=link_encode(tx,sizeof(tx),LINK_BODY,LINK_HOST,RAIL_REPORT,
                              request_sequence,payload,sizeof(payload));
    state=board_tx(tx,size,request_at+GRANT_US) ? SENDING : LISTEN;
}

void board_service_uart(void) {
    if (!parser.receive) return;
    if (board_uart_fault()) {
        link_reset(&parser);
        if (state==TURNAROUND) state=LISTEN;
    }
    if (state==WAIT_SLOT_END && board_us()-request_at>=GRANT_US) state=LISTEN;
    uint8_t byte;
    uint32_t stamp;
    /* At 1 Mbaud, four bytes per visit keeps I2C register waits bounded. */
    unsigned count=0;
    while (count<4 && board_rx(&byte,&stamp)) {
        ++count;
        if (state==SENDING || state==WAIT_SLOT_END) continue; /* discard echo and traffic inside the grant */
        if (state==TURNAROUND) {
            state=LISTEN;              /* host used its reserved idle interval */
            link_reset(&parser);
        }
        link_feed(&parser,byte,stamp);
    }
    if (state==SENDING) {
        uint32_t released;
        if (board_tx_complete(&released)) state=WAIT_SLOT_END;
    } else if (state==TURNAROUND && count<4) {
        uint32_t elapsed=board_us()-request_at;
        if (elapsed>=GRANT_US) state=LISTEN;
        else if (elapsed>=TURN_US) send_sample();
    }
}
