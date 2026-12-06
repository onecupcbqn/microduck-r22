#ifndef DUCK_C011_PINMUX_H
#define DUCK_C011_PINMUX_H
#include <stdbool.h>
#include "stm32c011xx.h"
typedef struct {
    RCC_TypeDef *rcc;SYSCFG_TypeDef *syscfg;GPIO_TypeDef *a,*b,*c;
    USART_TypeDef *uart;I2C_TypeDef *i2c;ADC_TypeDef *adc;
} c011_register_bank;
/* Cold-entry GPIO/mux step only. No peripheral timing, IRQ enable, power
 * control, PWM, Flash, UART exchange or physical qualification is supplied. */
bool c011_pinmux_apply(c011_register_bank,bool cold_entry_qualified);
#ifdef C011_HOST_TEST
void c011_test_write(volatile uint32_t *,uint32_t);
#endif
#endif
