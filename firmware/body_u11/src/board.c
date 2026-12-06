/* STM32C011F4U6, body6 R22G, register layer. Compile-tested, not board-qualified.
 * Reference: RM0490; frozen STM32C011 CMSIS register definitions.
 * No register write to the power KILL path except board_kill().
 */
#include "board.h"
#include "body_sensor.h"
#include "c011_pinmux.h"

board_diagnostics board_diag;
static volatile uint32_t ticks_ms,us_high;
static volatile uint16_t rx_head,rx_tail;
static volatile uint8_t rx_bytes[BOARD_RX_SLOTS];
static volatile uint32_t rx_times[BOARD_RX_SLOTS];
static volatile uint8_t uart_bad,irq_mask;
static volatile uint32_t acc_irq_ms,gyr_irq_ms;
static const uint8_t * volatile tx_data;
static volatile uint16_t tx_left;
enum tx_phase {TX_IDLE, TX_SENDING, TX_GUARD, TX_SUCCESS, TX_ERROR};
static volatile enum tx_phase tx_state;
static uint16_t tx_deadline;
static volatile uint32_t tx_released_us;
/* Post-TC hold before releasing the shared bus. Host link frames keep the
 * 50 us guard; native servo frames release at TC because the servo answers
 * within ~20 us and would otherwise collide with our still-enabled driver. */
static volatile uint8_t tx_guard_us=50;
void board_tx_guard(uint8_t us){tx_guard_us=us;}

/* TIM3 runs at 1 MHz. All TX deadlines are within 4 ms, below half a wrap. */
static void tx_alarm(uint16_t at){
    TIM3->CCR1=at;
    TIM3->SR=~TIM_SR_CC1IF;
    TIM3->DIER|=TIM_DIER_CC1IE;
}
static void release_bus(enum tx_phase result){
    GPIOA->BSRR=1u<<24;
    USART1->CR1&=~(USART_CR1_TCIE|USART_CR1_TXEIE_TXFNFIE);
    TIM3->DIER&=~TIM_DIER_CC1IE;
    tx_released_us=board_us();
    tx_state=result;
}

static bool wait_set(volatile uint32_t *reg,uint32_t mask,uint32_t limit) {
    uint32_t start=board_us();
    do { if((*reg&mask)==mask)return true; } while((uint32_t)(board_us()-start)<limit);
    return false;
}
static bool wait_clear(volatile uint32_t *reg,uint32_t mask,uint32_t limit) {
    uint32_t start=board_us();
    do { if(!(*reg&mask))return true; } while((uint32_t)(board_us()-start)<limit);
    return false;
}
uint32_t board_ms(void){return ticks_ms;}
uint32_t board_us(void){
    uint32_t key=__get_PRIMASK();__disable_irq();
    uint32_t hi=us_high,lo=TIM3->CNT;
    if(TIM3->SR&TIM_SR_UIF){hi+=65536u;lo=TIM3->CNT;}
    if(!key){__enable_irq();}
    return hi+lo;
}
void SysTick_Handler(void){++ticks_ms;}
void TIM3_IRQHandler(void){
    uint32_t flags=TIM3->SR;
    if(flags&TIM_SR_UIF){TIM3->SR=~TIM_SR_UIF;us_high+=65536u;}
    if((flags&TIM_SR_CC1IF)&&(TIM3->DIER&TIM_DIER_CC1IE)){
        release_bus(tx_state==TX_GUARD ? TX_SUCCESS : TX_ERROR);
        TIM3->SR=~TIM_SR_CC1IF;
    }
}
void EXTI4_15_IRQHandler(void){
    uint32_t p=EXTI->RPR1;
    if(p&(1u<<14)){acc_irq_ms=ticks_ms;irq_mask|=1u;}
    if(p&(1u<<15)){gyr_irq_ms=ticks_ms;irq_mask|=2u;}
    EXTI->RPR1=p&((1u<<14)|(1u<<15));
}
uint8_t board_imu_irqs(uint32_t *acc,uint32_t *gyr){
    uint32_t key=__get_PRIMASK();__disable_irq();uint8_t m=irq_mask;
    *acc=acc_irq_ms;*gyr=gyr_irq_ms;irq_mask=0;if(!key){__enable_irq();}
    return m;
}
bool board_key_pressed(void){return !(GPIOA->IDR&(1u<<3));}
bool board_rx(uint8_t *byte,uint32_t *at){
    uint16_t tail=rx_tail;if(tail==rx_head)return false;
    *byte=rx_bytes[tail&255u];*at=rx_times[tail&255u];__DMB();rx_tail=(uint16_t)(tail+1u);return true;
}
bool board_uart_fault(void){
    uint32_t key=__get_PRIMASK();__disable_irq();bool bad=uart_bad!=0;
    uart_bad=0;if(bad)rx_tail=rx_head;if(!key){__enable_irq();}
    return bad;
}
void USART1_IRQHandler(void){
    uint32_t s=USART1->ISR;
    if(s&(USART_ISR_ORE|USART_ISR_FE|USART_ISR_NE|USART_ISR_PE)){
        USART1->ICR=USART_ICR_ORECF|USART_ICR_FECF|USART_ICR_NECF|USART_ICR_PECF;
        uart_bad=1;++board_diag.uart_errors;
        if(tx_state==TX_SENDING||tx_state==TX_GUARD)release_bus(TX_ERROR);
    }
    if(s&USART_ISR_RXNE_RXFNE){
        uint8_t b=(uint8_t)USART1->RDR;uint16_t head=rx_head;
        if((uint16_t)(head-rx_tail)==BOARD_RX_SLOTS){uart_bad=1;++board_diag.rx_overruns;}
        else{rx_bytes[head&255u]=b;rx_times[head&255u]=board_us();__DMB();rx_head=(uint16_t)(head+1u);}
    }
    if((s&USART_ISR_TC)&&(USART1->CR1&USART_CR1_TCIE)){
        USART1->CR1&=~USART_CR1_TCIE;
        uint16_t now=(uint16_t)TIM3->CNT;
        if((int16_t)(tx_deadline-now)<=(int16_t)tx_guard_us)release_bus(TX_ERROR);
        else if(!tx_guard_us)release_bus(TX_SUCCESS);
        else{tx_state=TX_GUARD;tx_alarm((uint16_t)(now+tx_guard_us));}
    }
    if((s&USART_ISR_TXE_TXFNF)&&(USART1->CR1&USART_CR1_TXEIE_TXFNFIE)){
        USART1->TDR=*tx_data++;
        if(--tx_left==0)USART1->CR1=(USART1->CR1&~USART_CR1_TXEIE_TXFNFIE)|USART_CR1_TCIE;
    }
}
void board_uart_quiesce(void){
    /* Called only in host-granted maintenance silence or at terminal cut. */
    release_bus(TX_IDLE); USART1->CR1=0;
}
void board_uart_init(void){
    RCC->APBENR2|=RCC_APBENR2_USART1EN;
    USART1->CR1=0;USART1->CR2=0;USART1->CR3=0;
    USART1->BRR=BOARD_CLOCK_HZ/1000000u;
    USART1->ICR=0xffffffffu;
    USART1->CR1=USART_CR1_UE|USART_CR1_TE|USART_CR1_RE|USART_CR1_RXNEIE_RXFNEIE|USART_CR1_PEIE;
    USART1->CR3=USART_CR3_EIE;
    NVIC_SetPriority(USART1_IRQn,0);NVIC_EnableIRQ(USART1_IRQn);
}
bool board_tx(const uint8_t *p,uint16_t n,uint32_t end){
    if(!n||!p||tx_state!=TX_IDLE)return false;
    uint32_t key=__get_PRIMASK();__disable_irq();
    uint32_t now=board_us(), remaining=end-now;
    bool ok=remaining<0x80000000u && remaining>(uint32_t)n*10u+60u && !uart_bad;
    if(ok){
        /* Leave 10 us of release margin even if TC never arrives. */
        tx_deadline=(uint16_t)(now+(remaining>4010u?4000u:remaining-10u));
        tx_data=p;tx_left=n;tx_state=TX_SENDING;
        USART1->ICR=USART_ICR_TCCF;tx_alarm(tx_deadline);
        GPIOA->BSRR=1u<<8;__DMB();USART1->CR1|=USART_CR1_TXEIE_TXFNFIE;
    }
    if(!key)__enable_irq();
    return ok;
}
int board_tx_complete(uint32_t *released_us){
    enum tx_phase state=tx_state;
    if(state!=TX_SUCCESS&&state!=TX_ERROR)return 0;
    *released_us=tx_released_us;
    tx_state=TX_IDLE;
    return state==TX_SUCCESS?1:-1;
}

/* 48MHz I2C kernel, analog filter on, DNF0. Standard-mode timing
 * PRESC5/SCLDEL4/SDADEL2/SCLH39/SCLL39 gives nominal >10us plus filters.
 * Rise/fall times and actual SCL still need scope qualification.
 */
static void i2c_reset(void){
    I2C1->CR1=0;I2C1->TIMINGR=(5u<<28)|(4u<<20)|(2u<<16)|(39u<<8)|39u;I2C1->CR1=I2C_CR1_PE;
}
static bool i2c_wait(uint32_t flag,uint32_t start){
    for(;;){uint32_t s=I2C1->ISR;
        if(s&(I2C_ISR_NACKF|I2C_ISR_BERR|I2C_ISR_ARLO|I2C_ISR_OVR))return false;
        if(s&flag)return true;
        if((uint32_t)(board_us()-start)>=1800u)return false;
        board_service_uart();
    }
}
static int i2c_fail(void){
    I2C1->CR2|=I2C_CR2_STOP;I2C1->ICR=0xffffffffu;i2c_reset();++board_diag.i2c_errors;return -1;
}
int board_i2c_read(void *u,uint8_t address,uint8_t reg,uint8_t *p,uint16_t n){
    (void)u;if(!p||!n||n>32||address>127||(I2C1->ISR&I2C_ISR_BUSY))return i2c_fail();
    uint32_t start=board_us();I2C1->ICR=0xffffffffu;
    I2C1->CR2=((uint32_t)address<<1)|(1u<<16)|I2C_CR2_START;
    if(!i2c_wait(I2C_ISR_TXIS,start))return i2c_fail();
    I2C1->TXDR=reg;
    if(!i2c_wait(I2C_ISR_TC,start))return i2c_fail();
    I2C1->CR2=((uint32_t)address<<1)|((uint32_t)n<<16)|I2C_CR2_RD_WRN|I2C_CR2_AUTOEND|I2C_CR2_START;
    for(unsigned i=0;i<n;++i){if(!i2c_wait(I2C_ISR_RXNE,start))return i2c_fail();p[i]=(uint8_t)I2C1->RXDR;}
    if(!i2c_wait(I2C_ISR_STOPF,start))return i2c_fail();
    I2C1->ICR=I2C_ICR_STOPCF;
    if(n==6){
        /* The main loop consumed the DRDY flag associated with this read.
         * If another edge arrived, the register data may belong to a newer sample. */
        uint8_t edge=address==0x19 && reg==0x12 ? 1u : (address==0x68 && reg==2 ? 2u : 0u);
        if(irq_mask & edge)return BODY_SAMPLE_REPLACED;
    }
    return 0;
}
int board_i2c_write(void *u,uint8_t address,uint8_t reg,uint8_t value){
    (void)u;if(address>127||(I2C1->ISR&I2C_ISR_BUSY))return i2c_fail();
    uint32_t start=board_us();I2C1->ICR=0xffffffffu;
    I2C1->CR2=((uint32_t)address<<1)|(2u<<16)|I2C_CR2_AUTOEND|I2C_CR2_START;
    if(!i2c_wait(I2C_ISR_TXIS,start))return i2c_fail();
    I2C1->TXDR=reg;
    if(!i2c_wait(I2C_ISR_TXIS,start))return i2c_fail();
    I2C1->TXDR=value;
    if(!i2c_wait(I2C_ISR_STOPF,start))return i2c_fail();
    I2C1->ICR=I2C_ICR_STOPCF;return 0;
}

static bool adc_init(void){
    RCC->APBENR2|=RCC_APBENR2_ADCEN;
    ADC1->CR=ADC_CR_ADVREGEN;
    uint32_t t=board_us();while((uint32_t)(board_us()-t)<25u){}
    ADC1->CFGR2=ADC_CFGR2_CKMODE_0; /* PCLK/2 = 24MHz */
    ADC1->SMPR=ADC_SMPR_SMP1;ADC1_COMMON->CCR|=ADC_CCR_VREFEN;
    ADC1->CR|=ADC_CR_ADCAL;if(!wait_clear(&ADC1->CR,ADC_CR_ADCAL,2000u))return false;
    /* >=4 ADC clocks between ADCAL clearing and ADEN. */
    t=board_us();while((uint32_t)(board_us()-t)<2u){}
    ADC1->ISR=ADC_ISR_ADRDY;ADC1->CR|=ADC_CR_ADEN;return wait_set(&ADC1->ISR,ADC_ISR_ADRDY,1000u);
}
bool board_adc_read(board_adc *out){
    static const uint8_t ch[5]={0,1,2,6,10};out->valid=false;
    if(!(ADC1->CR&ADC_CR_ADEN))return false;
    out->at_ms=ticks_ms;
    for(unsigned i=0;i<5;++i){
        ADC1->ISR=ADC_ISR_EOC|ADC_ISR_EOS|ADC_ISR_OVR|ADC_ISR_CCRDY;
        ADC1->CHSELR=1u<<ch[i];
        if(!wait_set(&ADC1->ISR,ADC_ISR_CCRDY,100u))return false;
        ADC1->CR|=ADC_CR_ADSTART;
        if(!wait_set(&ADC1->ISR,ADC_ISR_EOC,100u))return false;
        out->raw[i]=(uint16_t)ADC1->DR;board_diag.adc[i]=out->raw[i];
    }
    out->valid=true;return true;
}
bool board_init(void){
    board_diag.reset_flags=RCC->CSR2;
    if(*(const uint16_t *)FLASHSIZE_BASE!=BOARD_FLASH_KB)return false;
    /* Set FLASH wait state BEFORE changing HSI divider to 48MHz. */
    FLASH->ACR=(FLASH->ACR&~FLASH_ACR_LATENCY)|FLASH_ACR_LATENCY_0|FLASH_ACR_PRFTEN;
    if((FLASH->ACR&FLASH_ACR_LATENCY)!=FLASH_ACR_LATENCY_0)return false;
    RCC->CR|=RCC_CR_HSION;for(unsigned i=0;i<1000000u&&!(RCC->CR&RCC_CR_HSIRDY);++i){}
    if(!(RCC->CR&RCC_CR_HSIRDY))return false;
    RCC->CFGR&=~(RCC_CFGR_HPRE|RCC_CFGR_PPRE|RCC_CFGR_SW);RCC->CR&=~RCC_CR_HSIDIV;
    for(unsigned i=0;i<1000000u&&(RCC->CFGR&RCC_CFGR_SWS)!=RCC_CFGR_SWS_HSI;++i){}
    if((RCC->CFGR&RCC_CFGR_SWS)!=RCC_CFGR_SWS_HSI)return false;
    RCC->APBENR1|=RCC_APBENR1_TIM3EN;
    TIM3->CR1=0;TIM3->PSC=47;TIM3->ARR=65535;TIM3->EGR=TIM_EGR_UG;TIM3->SR=0;
    TIM3->DIER=TIM_DIER_UIE;NVIC_SetPriority(TIM3_IRQn,0);NVIC_EnableIRQ(TIM3_IRQn);TIM3->CR1=TIM_CR1_CEN;
    SysTick_Config(48000u);NVIC_SetPriority(SysTick_IRQn,3);
    if(!c011_pinmux_apply((c011_register_bank){RCC,SYSCFG,GPIOA,GPIOB,GPIOC,USART1,I2C1,ADC1},true))return false;
    /* Remain disconnected from power controls until configured application. */
    RCC->APBENR1|=RCC_APBENR1_I2C1EN;i2c_reset();
    EXTI->EXTICR[3]=(EXTI->EXTICR[3]&~((0xffu<<16)|(0xffu<<24)))|(2u<<16)|(2u<<24);
    EXTI->RTSR1|=(1u<<14)|(1u<<15);EXTI->FTSR1&=~((1u<<14)|(1u<<15));EXTI->RPR1=(1u<<14)|(1u<<15);
    EXTI->IMR1|=(1u<<14)|(1u<<15);NVIC_SetPriority(EXTI4_15_IRQn,1);NVIC_EnableIRQ(EXTI4_15_IRQn);
    return adc_init();
}
void board_pwm_init(uint16_t period){
    /* PWM high = lower command: establish high before selecting AF5. */
    GPIOA->BSRR=1u<<5;GPIOA->MODER=(GPIOA->MODER&~(3u<<10))|(1u<<10);
    GPIOA->BSRR=1u<<23;GPIOA->MODER=(GPIOA->MODER&~(3u<<14))|(1u<<14);
    RCC->APBENR2|=RCC_APBENR2_TIM1EN;
    TIM1->PSC=0;TIM1->ARR=period-1u;TIM1->CCR1=period;
    TIM1->CCMR1=(6u<<TIM_CCMR1_OC1M_Pos)|TIM_CCMR1_OC1PE;
    TIM1->CCER=TIM_CCER_CC1E;TIM1->BDTR=TIM_BDTR_MOE;TIM1->EGR=TIM_EGR_UG;
    GPIOA->AFR[0]=(GPIOA->AFR[0]&~(15u<<20))|(5u<<20);
    GPIOA->MODER=(GPIOA->MODER&~(3u<<10))|(2u<<10);TIM1->CR1=TIM_CR1_ARPE|TIM_CR1_CEN;
}
void board_pwm_set(uint16_t ticks,bool enable){TIM1->CCR1=ticks;GPIOA->BSRR=enable?1u<<7:1u<<23;}
void board_power_init(void){GPIOA->BSRR=1u<<20;GPIOA->MODER=(GPIOA->MODER&~(3u<<8))|(1u<<8);}
void board_disable_boost(void){
    GPIOA->BSRR=1u<<23; /* PA7 low first, including on commissioning builds */
    GPIOA->MODER=(GPIOA->MODER&~(3u<<14))|(1u<<14);
}
void board_kill(void){GPIOA->BSRR=1u<<4;}
void board_watchdog_start(void){
    IWDG->KR=0xcccc;  /* start LSI/watchdog before changing its prescaler */
    IWDG->KR=0x5555;IWDG->PR=4;IWDG->RLR=500;
    while(IWDG->SR&(IWDG_SR_PVU|IWDG_SR_RVU)){}
    IWDG->KR=0xaaaa;
}
void board_watchdog_kick(void){IWDG->KR=0xaaaau;}

extern const uint32_t _boot_store_start[];
static bool flash_begin(void){
    if(FLASH->CR&FLASH_CR_LOCK){FLASH->KEYR=0x45670123u;FLASH->KEYR=0xcdef89abu;}
    FLASH->SR=FLASH_SR_EOP|FLASH_SR_OPERR|FLASH_SR_PROGERR|FLASH_SR_WRPERR|FLASH_SR_PGAERR|FLASH_SR_SIZERR|FLASH_SR_PGSERR;
    return !(FLASH->CR&FLASH_CR_LOCK);
}
static bool flash_end(void){
    /* Flash stalls the CPU, so this bound is a software recovery bound only. */
    for(unsigned i=0;i<4000000u&&(FLASH->SR&FLASH_SR_BSY1);++i){}
    uint32_t s=FLASH->SR;FLASH->CR=FLASH_CR_LOCK;
    return !(s&(FLASH_SR_BSY1|FLASH_SR_OPERR|FLASH_SR_PROGERR|FLASH_SR_WRPERR|FLASH_SR_PGAERR|FLASH_SR_SIZERR|FLASH_SR_PGSERR));
}
static bool boot_program(void *u,uint32_t at,uint64_t value){
    (void)u;if(at>=BOOT_STORE_BYTES||(at&7u)||USART1->CR1&USART_CR1_UE)return false;
    uint32_t key=__get_PRIMASK();__disable_irq();bool ok=flash_begin();
    if(ok){FLASH->CR=FLASH_CR_PG;volatile uint32_t *p=(volatile uint32_t *)((uintptr_t)_boot_store_start+at);p[0]=(uint32_t)value;__ISB();p[1]=(uint32_t)(value>>32);ok=flash_end();}
    if(!key){__enable_irq();}
    return ok;
}
static bool boot_erase(void *u,uint32_t page){
    (void)u;if(page>1||USART1->CR1&USART_CR1_UE)return false;
    uint32_t key=__get_PRIMASK();__disable_irq();bool ok=flash_begin();
    if(ok){uint32_t first=((uintptr_t)_boot_store_start-FLASH_BASE)/BOOT_PAGE_BYTES;FLASH->CR=FLASH_CR_PER|((first+page)<<FLASH_CR_PNB_Pos);FLASH->CR|=FLASH_CR_STRT;ok=flash_end();}
    if(!key){__enable_irq();}
    return ok;
}
boot_store_ops board_boot_ops(void){return (boot_store_ops){0,0,boot_program,boot_erase};}
