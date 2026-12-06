#ifndef DUCK_UNLOAD_LEASE_H
#define DUCK_UNLOAD_LEASE_H
#include "hub.h"
#define LEASE_KIND 6u
#define UNLOAD_REPORT_KIND 7u
#define LEASE_MAX_US 11000u
#define UNLOAD_COUNT 15u
enum {UL_NONE,UL_ACKED,UL_BLOCKED,UL_MISSING_ACK,UL_DEADLINE,UL_UART_FAULT};
enum {UL_PAUSE=1,UL_SHUTDOWN=2};
typedef struct {
    bool qualified; /* caller's stop semantics + maximum reply-window assertion */
    uint8_t ids[UNLOAD_COUNT];
    uint16_t reply_max_us;
} unload_config;
typedef struct {
    body_hub *hub;unload_config cfg;link_callback control_receive;void *control_user;
    uint8_t rx[64];uint16_t tx_n,rx_n,seq;
    uint16_t attempted,acked;uint32_t lease_start,lease_end,reply_deadline,last_rx,session;
    uint32_t first_stop_us,last_stop_us,finished_us;
    uint32_t event_id,target_event,seen_event,cause_at,observed_session;
    uint8_t reason,target_reason,observed_state;
    uint8_t roster_count,active,phase,pending,inflight,tx_native,index,status,completed;
    uint32_t rejected,faults;
} unload_lease;
#ifdef BODY_LIFECYCLE
/* Called only for non-shutdown reports; shutdown keeps the 16-byte nonce. */
void board_control_request(uint8_t,uint16_t,const uint8_t *,uint16_t);
void board_voltage_status(uint8_t out[16]);
void unload_start_board(unload_lease *,body_hub *);
#endif
bool unload_init(unload_lease *,body_hub *,unload_config);
void unload_tick(unload_lease *);
void unload_feed(unload_lease *,uint8_t,uint32_t);
uint16_t unload_take_tx(unload_lease *,uint8_t *);
void unload_tx_done(unload_lease *,bool);
void unload_uart_fault(unload_lease *);
void unload_key_sample(unload_lease *,uint32_t,bool,bool);
#endif
