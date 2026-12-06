#include <stddef.h>
#include "hub.h"
#define O(f) const unsigned off_##f = offsetof(body_hub,f);
O(parser) O(tx_length) O(now_ms) O(now_us) O(last_rx_us) O(reply_due_us) O(rejected) O(accepted) O(cancelled) O(clicks) O(pending) O(inflight) O(seen_rx) O(initialized) O(uart_fault)
const unsigned sz=sizeof(body_hub);
