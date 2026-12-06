/* RESOURCE PROBE ONLY. Not C011 startup/HAL, not a usable firmware image.
 * No GPIO/UART/Flash peripheral is configured or written. */
#include "hub.h"
#include "lease.h"
#include "voltage_control.h"
#include "c011_pinmux.h"
typedef struct {uint8_t byte;uint32_t received_us;} timestamped_byte;
static body_hub hub;
static unload_lease lease;
static volatile timestamped_byte rx_ring[256];
static uint8_t tx_buffer[LINK_MAX_WIRE];
static volatile uint32_t head,tail,tick_ms,tick_us;
static volatile uint8_t uart_fault;
static vc_context voltage;
static volatile uint16_t pwm_probe;
static volatile uint8_t probe_allow_pinmux;
static bool read_store(void *u,uint32_t a,uint8_t *out,uint16_t n){
    (void)u;if(a+n>BOOT_STORE_BYTES)return false;
    const uint8_t *p=(const uint8_t *)(0x08003000u+a);for(unsigned i=0;i<n;++i)out[i]=p[i];return true;
}
static bool write_store(void *u,uint32_t a,uint64_t v){(void)u;(void)a;(void)v;return false;}
static bool erase_store(void *u,uint32_t p){(void)u;(void)p;return false;}
static int sensor_read(void *u,uint8_t a,uint8_t r,uint8_t *p,uint16_t n){(void)u;(void)a;(void)r;(void)p;(void)n;return -1;}
static int sensor_write(void *u,uint8_t a,uint8_t r,uint8_t v){(void)u;(void)a;(void)r;(void)v;return -1;}
void *memcpy(void *to,const void *from,size_t n){uint8_t *d=to;const uint8_t *s=from;while(n--)*d++=*s++;return to;}
void *memset(void *to,int v,size_t n){uint8_t *d=to;while(n--)*d++=(uint8_t)v;return to;}
int memcmp(const void *a,const void *b,size_t n){const uint8_t *p=a,*q=b;while(n--){if(*p!=*q)return *p-*q;++p;++q;}return 0;}
void _start(void){
    if(probe_allow_pinmux)(void)c011_pinmux_apply((c011_register_bank){RCC,SYSCFG,GPIOA,GPIOB,GPIOC,USART1,I2C1,ADC1},false);
    (void)hub_start_from_store(&hub,(boot_store_ops){0,read_store,write_store,erase_store},0,0,false,true,false,sensor_read,sensor_write,0);
    unload_config c={0};c.reply_max_us=400;
    for(unsigned i=0;i<UNLOAD_COUNT;i++)c.ids[i]=(uint8_t)(i+1);
    (void)unload_init(&lease,&hub,c); /* no physical stop qualification */
    (void)vc_init(&voltage,(vc_config){0}); /* deliberately unqualified */
    (void)vc_enable_feedback(&voltage,false);(void)vc_arm(&voltage,0);(void)vc_request(&voltage,0);
    for(;;){
        hub_tick(&hub,tick_ms,tick_us);
        unload_tick(&lease);
        if(uart_fault){unload_uart_fault(&lease);uart_fault=0;}
        vc_tick_feedback(&voltage,tick_ms,false,0,false,0,0);pwm_probe=vc_get(&voltage).high_ticks;
        if(head!=tail){unsigned slot=tail++&255u;unload_feed(&lease,rx_ring[slot].byte,rx_ring[slot].received_us);}
        if(unload_take_tx(&lease,tx_buffer))unload_tx_done(&lease,false);
    }
}
