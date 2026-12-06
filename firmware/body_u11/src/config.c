#include "firmware_config.h"
/* Unqualified first-board configuration. No guessed ADC/PWM/stop qualification.
 * A separate volatile-const qualification word preserves all operational paths during LTO;
 * an image with all dangerous functions optimized away is not a size proof.
 * Configure ONLY after the documented physical measurements, then rebuild.
 */
__attribute__((section(".board_config"),used))
const firmware_config target_config={
    .magic=0x4d444346u,.version=1,.flags=0,
    .voltage={.high_duty_low_mV=4000,.low_duty_high_mV=10000,
      .request_min_mV=7000,.request_max_mV=9300,.slew_mV_per_second=100,
      .settle_ms=100,.max_tick_gap_ms=10,.input_headroom_mV=100,.period_ticks=4800,
      .calibration_qualified=false},
    .initial_mv=7000,.bat_gain_ppm=1000000,.servo_gain_ppm=1000000,
    .stop_reply_us=400,
#ifdef BODY_LIFECYCLE
    .ids={14,15}
#else
    .ids={1,2,3,4,5,6,7,8,9,10,11,12,13,14,15}
#endif
};
__attribute__((section(".board_config"),used))
const
#ifndef BODY_LIFECYCLE
volatile
#endif
uint32_t target_qualifications=0;
