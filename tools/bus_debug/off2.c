#include <stddef.h>
#include "lease.h"
#define O(f) const unsigned off_##f = offsetof(unload_lease,f);
O(rx_n) O(attempted) O(acked) O(last_rx) O(active) O(phase) O(pending) O(inflight) O(rejected) O(faults)
const unsigned sz=sizeof(unload_lease);
