#include "firmware_config.h"
__attribute__((section(".board_config"),used))
const firmware_config target_config={
    .magic=0x4d444346u,.version=1,
    .voltage={.high_duty_low_mV=4000,.low_duty_high_mV=10000,
        .request_min_mV=7000,.request_max_mV=9300,.slew_mV_per_second=100,
        .settle_ms=100,.max_tick_gap_ms=10,.input_headroom_mV=100,.period_ticks=4800},
    .initial_mv=7000,.bat_gain_ppm=997661,.bat_offset=0,
    .servo_gain_ppm=1000726,.servo_offset=0,
    .stop_reply_us=4000,.ids={14,15}
};
__attribute__((section(".board_config"),used))
const uint32_t target_qualifications=QUAL_BAT_ADC|QUAL_SERVO_ADC|QUAL_STOP;
