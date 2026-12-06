/* Standalone first-board diagnostic. Inputs are observable through SWD.
 * The optional rail-feedback profile replies to ADC reads on the shared BUS.
 * Both profiles leave the boost, motion and boot journal controls untouched. */
#include "board.h"
#include "body_sensor.h"

body_node bench_imu;
volatile uint32_t bench_adc_seq, bench_adc_failures;
volatile uint32_t bench_imu_seq;
volatile int16_t bench_axes[6];
volatile uint8_t bench_imu_valid, bench_imu_fault;

#ifdef BENCH_RAILS
#include "rail_feedback.h"
#else
void board_service_uart(void){}
#endif

int main(void){
    if(!board_init()){
        board_diag.fault=1;
        for(;;){}
    }
#ifdef BENCH_RAILS
    rail_feedback_init();
#endif
    body_init(&bench_imu,0,board_ms(),board_i2c_read,board_i2c_write,0);
    uint32_t last_adc=board_ms()-10u;
    for(;;){
#ifdef BENCH_RAILS
        board_service_uart();
#endif
        uint32_t acc,gyr;
        uint8_t mask=board_imu_irqs(&acc,&gyr);
        if(mask&1u)body_drdy(&bench_imu,1,acc);
        if(mask&2u)body_drdy(&bench_imu,2,gyr);
        uint32_t now=board_ms();
        body_tick(&bench_imu,now);
        for(unsigned axis=0;axis<3;axis++){
            bench_axes[axis]=bench_imu.acc[axis];
            bench_axes[3+axis]=bench_imu.gyr[axis];
        }
        bench_imu_seq=bench_imu.imu_seq;
        bench_imu_valid=bench_imu.imu_valid;
        bench_imu_fault=bench_imu.fault;
        if(now-last_adc>=10){
            board_adc sample;
            if(board_adc_read(&sample))++bench_adc_seq;
            else ++bench_adc_failures;
#ifdef BENCH_RAILS
            rail_feedback_sample(&sample);
#endif
            last_adc=now;
        }
    }
}
