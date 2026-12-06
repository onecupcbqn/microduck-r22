#ifndef DUCK_FINAL_TX_H
#define DUCK_FINAL_TX_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
typedef struct {
    void *user;
    bool (*enable_TX)(void *user,bool enabled);
    bool (*TX_room)(void *user);
    bool (*TX_fully_empty)(void *user); /* FIFO AND shift register, not THRE alone. */
    void (*write_byte)(void *user,uint8_t byte);
    void (*busy_delay_us)(void *user,uint32_t us);
} final_tx_ops;
typedef enum {
    FINAL_TX_DONE,FINAL_TX_NOT_QUALIFIED,FINAL_TX_BAD_CONFIG,
    FINAL_TX_OE_FAILED,FINAL_TX_ROOM_TIMEOUT,FINAL_TX_DRAIN_TIMEOUT
} final_tx_result;
/* Opaque wire bytes must already be wrapped/addressed for the real servo bus.
 * This is a portable polling core, not an installed Linux driver. The actual
 * adapter must retain UART/pinmux/clocks, own the bus and use non-sleeping ops
 * at a separately qualified kernel-final poweroff hook. */
final_tx_result final_tx_send(final_tx_ops ops,const uint8_t *wire,size_t size,
                             uint32_t poll_limit_us,uint32_t release_guard_us,
                             bool kernel_final_hook_qualified);
#endif
