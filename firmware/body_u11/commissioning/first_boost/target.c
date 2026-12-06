#include "first_boost.h"
#include "body_sensor.h"
#include "fixed_math.h"
#include "stm32c011xx.h"
#include <stddef.h>

/* DS13866 table 13: PA7 AF5 = TIM17_CH1. The power-stage setpoint uses a
 * filtered PA5 active-high-to-minimum command. It stays at DC high for this
 * whole experiment; TP5 is not connected to an independent MCU ADC. */
extern uint32_t __stack_top, __bss_start, __bss_end;
void ram_entry(void);
__attribute__((used,section(".vectors")))
void (*const vectors[48])(void) = {
    [0] = (void (*)(void))&__stack_top, [1] = ram_entry,
    [2 ... 47] = first_boost_fault
};
_Static_assert(offsetof(boost_mailbox, launch_nonce) == 80, "SWD ABI");

void hw_service_watchdog(void) { IWDG->KR = 0xaaaau; }
uint16_t hw_us(void) { return (uint16_t)TIM14->CNT; }
bool hw_enable_sensed(void) { return (GPIOA->IDR & (1u << 7)) != 0; }
bool hw_minimum_sensed(void) { return (GPIOA->IDR & (1u << 5)) != 0; }

static void mode(unsigned pin, unsigned value) {
    GPIOA->MODER = (GPIOA->MODER & ~(3u << (2u * pin))) | (value << (2u * pin));
}

void hw_off(void) {
    RCC->IOPENR |= RCC_IOPENR_GPIOAEN;
    (void)RCC->IOPENR;
    GPIOA->BSRR = 1u << (7 + 16);
    mode(7, 1);
#ifdef BENCH_NINE_VOLT
    /* Re-establish the lowest power-stage command after EN has gone low. */
    GPIOA->BSRR = 1u << 5;
    mode(5, 1);
    if (RCC->APBENR2 & RCC_APBENR2_TIM1EN) {
        TIM1->BDTR = 0;
        TIM1->CCER = 0;
        TIM1->CR1 = 0;
    }
#endif
    if (RCC->APBENR2 & RCC_APBENR2_TIM17EN) {
        TIM17->BDTR = 0;
        TIM17->CCER = 0;
        TIM17->CR1 = 0;
    }
    __DSB();
}

void ram_entry(void) {
    __disable_irq();
    hw_off();
    SCB->VTOR = (uintptr_t)vectors;
    __DSB();
    __ISB();
    uint32_t nonce = mailbox.launch_nonce;
    for (volatile uint32_t *p=&__bss_start; p<&__bss_end; ++p) *p=0;
    mailbox = (boost_mailbox){0};
    first_boost_run(nonce);
    first_boost_fault();
}

static bool wait_flag(volatile uint32_t *reg, uint32_t mask, bool set, uint16_t limit) {
    uint16_t start = hw_us();
    do {
        if (((*reg & mask) != 0) == set) return true;
    } while ((uint16_t)(hw_us() - start) < limit);
    return false;
}

bool hw_init(void) {
    RCC->APBENR1 |= RCC_APBENR1_DBGEN;
    (void)RCC->APBENR1;
    if ((*(const uint16_t *)FLASHSIZE_BASE != 16) ||
        (DBG->IDCODE & 0xfffu) != 0x443u) return false;
    /* The host must have caught the original MCU in reset, before Flash
     * application initialization. Avoid changing a live device's clocks. */
    if (!(RCC->CR & RCC_CR_HSIRDY) || (RCC->CFGR & (RCC_CFGR_SWS | RCC_CFGR_HPRE | RCC_CFGR_PPRE)) ||
        (ADC1->CR & ADC_CR_ADEN) || (TIM17->CR1 & TIM_CR1_CEN)) return false;
    FLASH->ACR |= FLASH_ACR_LATENCY_0;
    if (!(FLASH->ACR & FLASH_ACR_LATENCY_0)) return false;
    RCC->CR &= ~RCC_CR_HSIDIV;
    RCC->APBENR1 |= RCC_APBENR1_TIM3EN | RCC_APBENR1_DBGEN;
    RCC->APBENR2 |= RCC_APBENR2_TIM14EN | RCC_APBENR2_TIM17EN | RCC_APBENR2_ADCEN;
    (void)RCC->APBENR2;
    RCC->APBRSTR1 |= RCC_APBRSTR1_TIM3RST;
    RCC->APBRSTR1 &= ~RCC_APBRSTR1_TIM3RST;
    const uint32_t resets = RCC_APBRSTR2_TIM14RST | RCC_APBRSTR2_TIM17RST | RCC_APBRSTR2_ADCRST;
    RCC->APBRSTR2 |= resets;
    RCC->APBRSTR2 &= ~resets;
    DBG->APBFZ1 &= ~DBG_APB_FZ1_DBG_TIM3_STOP;
    DBG->APBFZ2 &= ~(DBG_APB_FZ2_DBG_TIM14_STOP | DBG_APB_FZ2_DBG_TIM17_STOP);
    if ((DBG->APBFZ1 & DBG_APB_FZ1_DBG_TIM3_STOP) ||
        (DBG->APBFZ2 & (DBG_APB_FZ2_DBG_TIM14_STOP | DBG_APB_FZ2_DBG_TIM17_STOP))) return false;
#ifdef BENCH_NINE_VOLT
    RCC->APBENR2 |= RCC_APBENR2_TIM1EN;
    (void)RCC->APBENR2;
    RCC->APBRSTR2 |= RCC_APBRSTR2_TIM1RST;
    RCC->APBRSTR2 &= ~RCC_APBRSTR2_TIM1RST;
    DBG->APBFZ2 &= ~DBG_APB_FZ2_DBG_TIM1_STOP;
    if (DBG->APBFZ2 & DBG_APB_FZ2_DBG_TIM1_STOP) return false;
#endif
    TIM14->PSC = 47;
    TIM14->ARR = 65535;
    TIM14->EGR = TIM_EGR_UG;
    TIM14->SR = 0;
    TIM14->CR1 = TIM_CR1_CEN;

    GPIOA->OTYPER &= ~((1u << 5) | (1u << 7));
    GPIOA->BSRR = 1u << 5;
    mode(5, 1);
    const uint32_t analog = (3u << 0) | (3u << 2) | (3u << 4) | (3u << 12);
    GPIOA->PUPDR &= ~(analog | (3u << 10) | (3u << 14));
    GPIOA->MODER |= analog;

    /* Same ADC channels, sampling cycles, calibration and reference as the
     * in-service body firmware. No SWD, USART, power KILL or Flash writes. */
    ADC1->CR = ADC_CR_ADVREGEN;
    uint16_t start = hw_us();
    while ((uint16_t)(hw_us() - start) < 50u) {}
    ADC1->CFGR2 = ADC_CFGR2_CKMODE_0;
    ADC1->SMPR = ADC_SMPR_SMP1;
    ADC1_COMMON->CCR |= ADC_CCR_VREFEN;
    ADC1->CR |= ADC_CR_ADCAL;
    if (!wait_flag(&ADC1->CR, ADC_CR_ADCAL, false, 2000u)) return false;
    start = hw_us();
    while ((uint16_t)(hw_us() - start) < 10u) {}
    ADC1->ISR = ADC_ISR_ADRDY;
    ADC1->CR |= ADC_CR_ADEN;
    return wait_flag(&ADC1->ISR, ADC_ISR_ADRDY, true, 1000u);
}

bool hw_sample(reading *s) {
    static const uint8_t channels[] = {0, 1, 2, 6, 10};
    static body_node adc;
    uint16_t raw[5];
    for (size_t i=0; i<sizeof channels; ++i) {
        ADC1->ISR = ADC_ISR_EOC | ADC_ISR_EOS | ADC_ISR_OVR | ADC_ISR_CCRDY;
        ADC1->CHSELR = 1u << channels[i];
        if (!wait_flag(&ADC1->ISR, ADC_ISR_CCRDY, true, 100u)) return false;
        ADC1->CR |= ADC_CR_ADSTART;
        if (!wait_flag(&ADC1->ISR, ADC_ISR_EOC, true, 100u)) return false;
        raw[i] = (uint16_t)ADC1->DR;
    }
    uint16_t cal = *(const uint16_t *)0x1fff756au;
    if (!raw[4] || !cal || cal > 4095 || raw[4] >= 4095u) return false;
    uint32_t numerator = 3000u * cal;
    if (numerator < 2500u * raw[4] || numerator > 3600u * raw[4]) return false;
    uint32_t ref_uv = fixed_muldiv16(3000000u, cal, raw[4], false);
    body_adc(&adc,raw[0],raw[1],ref_uv,true,0);
    if (!adc.adc_valid) return false;
    *s = (reading){adc.battery_mv,adc.servo_mv,ref_uv/1000u,raw[2],raw[3]};
    return true;
}

void hw_window_start(uint16_t ms) {
    TIM3->CR1 = TIM_CR1_OPM;
    TIM3->PSC = 47999;
    TIM3->ARR = ms - 1u;
    TIM3->EGR = TIM_EGR_UG;
    TIM3->SR = 0;
    TIM3->CR1 = TIM_CR1_OPM | TIM_CR1_CEN;
}

bool hw_window_open(void) {
    return (TIM3->CR1 & TIM_CR1_CEN) && !(TIM3->SR & TIM_SR_UIF);
}

bool hw_pulse(void) {
    if (!hw_window_open() || !hw_minimum_sensed() || hw_enable_sensed() ||
        (DBG->APBFZ2 & DBG_APB_FZ2_DBG_TIM17_STOP)) return false;
    /* PWM2 is LOW for CNT<CCR1 (also at the stopped CNT=0) and HIGH from
     * CCR1 until overflow. OPM stops the timer on that first update event. */
    TIM17->CR1 = TIM_CR1_OPM;
#ifdef BENCH_NINE_VOLT
    TIM17->PSC = 4799;  /* 100 us tick; 5 seconds fit the 16-bit one-shot timer. */
    TIM17->ARR = (LEAD_US + PULSE_US) / 100u - 1u;
    TIM17->CCR1 = LEAD_US / 100u;
#else
    TIM17->PSC = 47;
    TIM17->ARR = LEAD_US + PULSE_US - 1u;
    TIM17->CCR1 = LEAD_US;
#endif
    TIM17->CCMR1 = 7u << TIM_CCMR1_OC1M_Pos;
    TIM17->EGR = TIM_EGR_UG;
    TIM17->SR = 0;
    TIM17->CCER = TIM_CCER_CC1E;
    TIM17->BDTR = TIM_BDTR_MOE;
    GPIOA->AFR[0] = (GPIOA->AFR[0] & ~(15u << 28)) | (5u << 28);
    mode(7, 2);
    if (hw_enable_sensed() || !hw_window_open()) return false;
    TIM17->CR1 = TIM_CR1_OPM | TIM_CR1_CEN;
    return true;
}

bool hw_pulse_running(void) { return (TIM17->CR1 & TIM_CR1_CEN) != 0; }

bool hw_timing_ready(void) {
    return (RCC->APBENR1 & RCC_APBENR1_TIM3EN) && (TIM14->CR1 & TIM_CR1_CEN);
}

_Noreturn void hw_return_to_flash(void) {
    NVIC_SystemReset();
    for (;;) {}
}


#ifdef BENCH_NINE_VOLT
/* TIM1_CH1 drives the filtered V_CMD on PA5 AF5. Set 100% before switching
 * pin mux so a transition cannot command more output than requested. */
bool hw_set_drive(unsigned high_ticks) {
    if (high_ticks < 1920u || high_ticks > 4800u) return false;
    if (!(TIM1->CR1 & TIM_CR1_CEN)) {
        if (high_ticks != 4800u || !hw_minimum_sensed()) return false;
        TIM1->PSC = 0;
        TIM1->ARR = 4799u;
        TIM1->CCR1 = 4800u;
        TIM1->CCMR1 = (6u << TIM_CCMR1_OC1M_Pos) | TIM_CCMR1_OC1PE;
        TIM1->CCER = TIM_CCER_CC1E;
        TIM1->BDTR = TIM_BDTR_MOE;
        TIM1->EGR = TIM_EGR_UG;
        TIM1->CR1 = TIM_CR1_ARPE | TIM_CR1_CEN;
        GPIOA->AFR[0] = (GPIOA->AFR[0] & ~(15u << 20)) | (5u << 20);
        mode(5, 2);
    } else {
        TIM1->CCR1 = high_ticks;
    }
    return hw_drive_matches(high_ticks);
}

bool hw_drive_matches(unsigned high_ticks) {
    return TIM1->CCR1 == high_ticks && TIM1->ARR == 4799u && TIM1->PSC == 0u &&
        TIM1->CR1 == (TIM_CR1_ARPE | TIM_CR1_CEN) && TIM1->CCER == TIM_CCER_CC1E &&
        (TIM1->BDTR & TIM_BDTR_MOE) &&
        ((GPIOA->MODER >> 10) & 3u) == 2 && ((GPIOA->AFR[0] >> 20) & 15u) == 5;
}

uint32_t hw_pulse_elapsed_us(void) {
    uint32_t count = TIM17->CNT;
    return hw_pulse_running() ? count * 100u : LEAD_US + PULSE_US;
}
#endif
