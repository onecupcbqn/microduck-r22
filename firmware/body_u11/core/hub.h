#ifndef DUCK_HUB_CANDIDATE_H
#define DUCK_HUB_CANDIDATE_H
#include "link.h"
#include "body_sensor.h"
#include "power_control.h"
#include "shutdown_bus.h"
#include "boot_store.h"
#include "prefab_uv.h"
#include "button_control.h"
typedef struct {
    body_node sensor;pm_context power;sd_context shutdown;link_parser parser;
    prefab_uv_context protection;key_context key;
    uint8_t tx[LINK_MAX_WIRE];uint16_t tx_length;
    uint32_t now_ms,now_us,last_rx_us,reply_due_us,rejected,accepted,cancelled;
#ifdef BODY_LIFECYCLE
    uint32_t clicks; bool mode_synced;
#endif
    uint8_t pending,inflight,seen_rx,initialized,uart_fault;
} body_hub;
bool hub_init(body_hub *,uint32_t,uint32_t,uint32_t,bool,bool,bool,body_read_fn,body_write_fn,void *);
/* Target startup must acquire its boot epoch before enabling UART/control. */
boot_result hub_start_from_store(body_hub *,boot_store_ops,uint32_t,uint32_t,bool,bool,bool,body_read_fn,body_write_fn,void *);
void hub_tick(body_hub *,uint32_t,uint32_t);
void hub_feed(body_hub *,uint8_t,uint32_t);
uint16_t hub_take_tx(body_hub *,uint8_t *);
void hub_tx_done(body_hub *,bool);
uint32_t hub_shutdown_request(body_hub *);
#ifdef BODY_LIFECYCLE
bool hub_sync_action(body_hub *,uint32_t,uint32_t,uint8_t);
#endif
void hub_key_sample(body_hub *,uint32_t,bool,bool); /* normalized KEY_IRQ_N */
void hub_uart_fault(body_hub *); /* main-context notification, after ISR FIFO flush */
#endif
