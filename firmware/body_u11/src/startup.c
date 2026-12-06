#include <stdint.h>
#include "stm32c011xx.h"
extern uint32_t _sidata,_sdata,_edata,_sbss,_ebss,_estack;
extern int main(void);
void Reset_Handler(void);
static void fault(void){
    /* Release shared TX only; do not assert main-power KILL in a fault ISR. */
    if(RCC->IOPENR&RCC_IOPENR_GPIOAEN)GPIOA->BSRR=1u<<24;
    __disable_irq();for(;;){}
}
void SysTick_Handler(void);
void TIM3_IRQHandler(void);
void EXTI4_15_IRQHandler(void);
void USART1_IRQHandler(void);
__attribute__((section(".isr_vector"),used))
void (* const vectors[48])(void)={
    [0]=(void(*)(void))&_estack,[1]=Reset_Handler,[2]=fault,[3]=fault,
    [11]=fault,[14]=fault,[15]=SysTick_Handler,
    [16+0]=fault,[16+2]=fault,[16+3]=fault,[16+4]=fault,
    [16+5]=fault,[16+6]=fault,[16+7]=EXTI4_15_IRQHandler,
    [16+9]=fault,[16+10]=fault,[16+11]=fault,[16+12]=fault,
    [16+13]=fault,[16+14]=fault,[16+16]=TIM3_IRQHandler,[16+19]=fault,
    [16+21]=fault,[16+22]=fault,[16+23]=fault,[16+25]=fault,
    [16+27]=USART1_IRQHandler,[16+28]=fault
};
void Reset_Handler(void){
    uint32_t *src=&_sidata;
    for(uint32_t *p=&_sdata;p<&_edata;)*p++=*src++;
    for(uint32_t *p=&_sbss;p<&_ebss;)*p++=0;
    SCB->VTOR=(uint32_t)vectors;
    (void)main();fault();
}
