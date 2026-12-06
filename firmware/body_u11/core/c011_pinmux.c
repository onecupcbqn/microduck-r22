#include "c011_pinmux.h"
#ifdef C011_HOST_TEST
#define WRITE(p,v) c011_test_write((p),(v))
#else
#define WRITE(p,v) (*(p)=(v))
#endif
static void bits(volatile uint32_t *p,uint32_t mask,uint32_t value){WRITE(p,(*p&~mask)|(value&mask));}
static void mode(GPIO_TypeDef *p,unsigned pin,unsigned value){bits(&p->MODER,3u<<(pin*2),value<<(pin*2));}
static void pull(GPIO_TypeDef *p,unsigned pin,unsigned value){bits(&p->PUPDR,3u<<(pin*2),value<<(pin*2));}
static void speed(GPIO_TypeDef *p,unsigned pin){bits(&p->OSPEEDR,3u<<(pin*2),1u<<(pin*2));}
bool c011_pinmux_apply(c011_register_bank b,bool cold){
    if(!cold||!b.rcc||!b.syscfg||!b.a||!b.b||!b.c||!b.uart||!b.i2c||!b.adc)return false;
    if((b.rcc->CR&(RCC_CR_HSION|RCC_CR_HSIRDY))!=(RCC_CR_HSION|RCC_CR_HSIRDY)||
       (b.rcc->CFGR&RCC_CFGR_SWS)!=RCC_CFGR_SWS_HSI||
       (b.rcc->CR&RCC_CR_HSEON)||(b.rcc->CSR1&RCC_CSR1_LSEON)||
       (b.uart->CR1&USART_CR1_UE)||(b.i2c->CR1&I2C_CR1_PE)||(b.adc->CR&ADC_CR_ADEN))return false;
    WRITE(&b.rcc->IOPENR,b.rcc->IOPENR|RCC_IOPENR_GPIOAEN|RCC_IOPENR_GPIOBEN|RCC_IOPENR_GPIOCEN);
    WRITE(&b.rcc->APBENR2,b.rcc->APBENR2|RCC_APBENR2_SYSCFGEN);
    volatile uint32_t sync=b.rcc->IOPENR;(void)sync;
#ifndef C011_HOST_TEST
    __DSB();
#endif
    /* Drop output-enable before making PA8 an output. */
    WRITE(&b.a->BSRR,1u<<(8+16));bits(&b.a->OTYPER,1u<<8,0);pull(b.a,8,0);speed(b.a,8);mode(b.a,8,1);
    /* Physical pads14/15 default to PA11/12. Select PA9/10 + AF1. */
    WRITE(&b.syscfg->CFGR1,b.syscfg->CFGR1|SYSCFG_CFGR1_PA11_RMP|SYSCFG_CFGR1_PA12_RMP);
    bits(&b.a->AFR[1],(15u<<4)|(15u<<8),(1u<<4)|(1u<<8));
    bits(&b.a->OTYPER,(1u<<9)|(1u<<10),0);
    bits(&b.a->OSPEEDR,(3u<<18)|(3u<<20),(1u<<18)|(1u<<20));
    /* I2C1 on PB6/PB7 AF6, external pulls, released open-drain idle. */
    WRITE(&b.b->BSRR,(1u<<6)|(1u<<7));bits(&b.b->OTYPER,(1u<<6)|(1u<<7),(1u<<6)|(1u<<7));
    bits(&b.b->AFR[0],(15u<<24)|(15u<<28),(6u<<24)|(6u<<28));
    bits(&b.b->PUPDR,0xf000u,0);
    bits(&b.b->OSPEEDR,0xf000u,0x5000u);
    bits(&b.b->MODER,0xf000u,0xa000u);
    /* Same final configuration, grouped masks for fixed U11 wiring:
     * PA0/1/2/6 analog; PA3 pulled-up input; PA9/10 AF.
     * Mask excludes PA4 KILL, PA5 PWM, PA7 BOOST and both SWD pins.
     */
    bits(&b.a->PUPDR,0x003c30ffu,0x00140040u);
    bits(&b.a->MODER,0x003c30ffu,0x0028303fu);
    bits(&b.c->PUPDR,0xf0000000u,0);
    bits(&b.c->MODER,0xf0000000u,0);
    /* SWD/NRST and PA4 KILL, PA5 PWM, PA7 BOOST stay untouched. */
    return true;
}
