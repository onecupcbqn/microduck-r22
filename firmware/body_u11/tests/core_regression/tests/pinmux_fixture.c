#include "c011_pinmux.h"
#include <string.h>
static RCC_TypeDef r;static SYSCFG_TypeDef s;static GPIO_TypeDef a,b,c;
static USART_TypeDef u;static I2C_TypeDef i;static ADC_TypeDef adc;
static unsigned writes,order_errors;
static uint32_t saved_power,saved_debug,saved_cr;
void c011_test_write(volatile uint32_t *p,uint32_t value){
    writes++;
    if(p==&a.BSRR)a.ODR=(a.ODR|(value&65535u))&~(value>>16);
    if(p==&b.BSRR)b.ODR=(b.ODR|(value&65535u))&~(value>>16);
    if(p==&a.MODER){
        if(((value>>16)&3u)==1u&&(a.ODR&(1u<<8)))order_errors++;
        if(((value>>18)&3u)==2u&&((s.CFGR1&24u)!=24u||((a.AFR[1]>>4)&15u)!=1u))order_errors++;
        if(((value>>20)&3u)==2u&&((s.CFGR1&24u)!=24u||((a.AFR[1]>>8)&15u)!=1u))order_errors++;
    }
    if(p==&b.MODER){
        for(unsigned pin=6;pin<=7;pin++)
            if(((value>>(2*pin))&3u)==2u&&(!(b.OTYPER&(1u<<pin))||!(b.ODR&(1u<<pin))))order_errors++;
    }
    *p=value;
}
void pin_reset(int fault){
    memset(&r,0,sizeof(r));memset(&s,0,sizeof(s));memset(&a,0,sizeof(a));memset(&b,0,sizeof(b));memset(&c,0,sizeof(c));
    memset(&u,0,sizeof(u));memset(&i,0,sizeof(i));memset(&adc,0,sizeof(adc));writes=order_errors=0;
    r.CR=RCC_CR_HSION|RCC_CR_HSIRDY|RCC_CR_HSIDIV_1;r.CFGR=RCC_CFGR_SWS_HSI;
    a.MODER=0xebffffffu;b.MODER=c.MODER=0xffffffffu;a.PUPDR=0x64000000u;a.ODR=0xffffu;
    s.CFGR1=0x80u;saved_power=a.MODER&((3u<<8)|(3u<<10)|(3u<<14));
    saved_debug=a.MODER&((3u<<26)|(3u<<28));saved_cr=r.CR;
    if(fault==1)r.CR|=RCC_CR_HSEON;
    if(fault==2)r.CSR1|=RCC_CSR1_LSEON;
    if(fault==3)u.CR1|=USART_CR1_UE;
    if(fault==4)i.CR1|=I2C_CR1_PE;
    if(fault==5)adc.CR|=ADC_CR_ADEN;
    if(fault==6)r.CR&=~RCC_CR_HSIRDY;
    if(fault==7)r.CFGR=RCC_CFGR_SWS_HSE;
}
int pin_apply(int cold){return c011_pinmux_apply((c011_register_bank){&r,&s,&a,&b,&c,&u,&i,&adc},cold!=0);}
int pin_null(void){return c011_pinmux_apply((c011_register_bank){0},true);}
unsigned pin_writes(void){return writes;}
unsigned pin_errors(void){return order_errors;}
unsigned pin_register(unsigned port,unsigned reg){
    GPIO_TypeDef *p=port==0?&a:port==1?&b:&c;
    if(reg==0)return p->MODER;
    if(reg==1)return p->OTYPER;
    if(reg==2)return p->PUPDR;
    if(reg==3)return p->ODR;
    if(reg==4)return p->AFR[0];
    if(reg==5)return p->AFR[1];
    return 0;
}
int pin_preserved(void){return (a.MODER&((3u<<8)|(3u<<10)|(3u<<14)))==saved_power&&
    (a.MODER&((3u<<26)|(3u<<28)))==saved_debug&&r.CR==saved_cr&&(s.CFGR1&0x80u);}
unsigned pin_remap(void){return s.CFGR1;}
