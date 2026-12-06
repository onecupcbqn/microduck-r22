#include "rail_feedback.h"
#include "link.h"
#include <assert.h>
#include <string.h>

static uint32_t now, millis, deadline;
static uint8_t input, output[LINK_MAX_WIRE];
static bool available, bad, initialized;
static int result;
static uint16_t length;

uint16_t factory_vref(void){return 1500;}
uint32_t board_us(void){return now;}
uint32_t board_ms(void){return millis;}
void board_uart_init(void){initialized=true;}
bool board_uart_fault(void){bool b=bad;bad=false;return b;}
bool board_rx(uint8_t *b,uint32_t *at){
    if(!available) return false;
    available=false; *b=input; *at=now;
    return true;
}
bool board_tx(const uint8_t *p,uint16_t n,uint32_t end){
    assert(initialized && length==0 && n<=sizeof(output));
    memcpy(output,p,n);length=n;deadline=end;return true;
}
int board_tx_complete(uint32_t *at){*at=now; int value=result;result=0;return value;}
void inject(uint8_t b,uint32_t at){now=at;input=b;available=true;board_service_uart();}
void poll_at(uint32_t at,uint32_t ms){now=at;millis=ms;board_service_uart();}
void sample(uint32_t at,int valid){
    board_adc s={.raw={1771,1234,321,2048,1364},.at_ms=at,.valid=valid};
    rail_feedback_sample(&s);
}
void fault(void){bad=true;board_service_uart();}
void finish(int drained){length=0;result=drained;board_service_uart();}
uint16_t take(uint8_t *p){memcpy(p,output,length);return length;}
uint32_t expected_end(void){return deadline;}
