#ifndef MICRODUCK_BOARD_H
#define MICRODUCK_BOARD_H
#include <stdbool.h>
#include <stdint.h>
#include "boot_store.h"
#define BOARD_CLOCK_HZ 48000000u
#define BOARD_RX_SLOTS 256u
typedef struct { uint16_t raw[5]; uint32_t at_ms; bool valid; } board_adc;
/* Raw debugger-visible diagnostics do not assert calibration or motion safety. */
typedef struct {
    volatile uint32_t fault,reset_flags,rx_overruns,uart_errors,i2c_errors;
    volatile uint16_t adc[5];
} board_diagnostics;
extern board_diagnostics board_diag;
bool board_init(void);
void board_uart_init(void);
void board_uart_quiesce(void);
void board_service_uart(void);
uint32_t board_us(void);
uint32_t board_ms(void);
bool board_rx(uint8_t *,uint32_t *);
bool board_uart_fault(void);
bool board_tx(const uint8_t *,uint16_t,uint32_t lease_end);
void board_tx_guard(uint8_t us);
int board_tx_complete(uint32_t *released_us); /* 0 busy, 1 TC+guard and OE low, -1 failure */
bool board_adc_read(board_adc *);
uint8_t board_imu_irqs(uint32_t *,uint32_t *);
bool board_key_pressed(void);
int board_i2c_read(void *,uint8_t,uint8_t,uint8_t *,uint16_t);
int board_i2c_write(void *,uint8_t,uint8_t,uint8_t);
boot_store_ops board_boot_ops(void);
void board_pwm_init(uint16_t);
void board_power_init(void);
void board_pwm_set(uint16_t,bool);
void board_kill(void);
void board_disable_boost(void);
void board_watchdog_start(void);
void board_watchdog_kick(void);
#endif
