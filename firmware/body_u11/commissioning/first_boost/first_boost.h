#ifndef R22G_FIRST_BOOST_H
#define R22G_FIRST_BOOST_H

#include <stdbool.h>
#include <stdint.h>

enum boost_state { INIT, READY, ARMED, ACTIVE, DONE, FAULT, POST };
enum boost_fault {
    OK, STARTUP, ADC_FAILED, INPUT_RANGE, OUTPUT_RANGE, VDD_RANGE, ENABLE_PIN,
    COMMAND_ERROR, ARM_EXPIRED, NO_RISE, CORE_FAULT, TIMING, READY_EXPIRED, MINIMUM_FAILED, TRACKING_FAILED
};
#ifdef BENCH_NINE_VOLT
#define MAILBOX_MAGIC 0x52325639u
#define MAILBOX_VERSION 2u
#define PULSE_US      5000000u
#else
#define MAILBOX_MAGIC 0x52324254u
#define MAILBOX_VERSION 1u
#define PULSE_US      8000u
#endif
#define ARM_COMMAND   0x41524d31u
#define FIRE_COMMAND  0x46495231u
#define ARM_WINDOW_MS 10000u
#define LEAD_US       1000u
#define READY_WAIT_US 180000000u
#define RESULT_MS     20000u

typedef struct {
    uint32_t magic, version, state, fault, challenge, command, token, samples;
    uint32_t sys_mv, servo_mv, vdda_mv, baseline_mv, active_peak_mv, active_samples;
    uint32_t post_mv, current_adc, ntc_adc, active_min_mv, pre_samples, elapsed_us;
    uint32_t launch_nonce;
#ifdef BENCH_NINE_VOLT
    uint32_t duty_high_ticks, continuous_in_band_ms, final_active_mv;
    uint32_t plateau_min_mv, plateau_max_mv;
#endif
} boost_mailbox;

typedef struct { uint32_t sys_mv, servo_mv, vdda_mv, current_adc, ntc_adc; } reading;

extern volatile boost_mailbox mailbox;
bool hw_init(void);
void hw_off(void);
bool hw_sample(reading *sample);
uint16_t hw_us(void);
bool hw_enable_sensed(void);
bool hw_minimum_sensed(void);
void hw_window_start(uint16_t ms);
bool hw_window_open(void);
bool hw_pulse(void);
bool hw_pulse_running(void);
#ifdef BENCH_NINE_VOLT
bool hw_set_drive(unsigned high_ticks);
bool hw_drive_matches(unsigned high_ticks);
uint32_t hw_pulse_elapsed_us(void);
void nine_volt_start(void);
enum boost_fault nine_volt_update(const reading *s, bool running, bool enabled);
bool nine_volt_finished(void);
#endif
void hw_service_watchdog(void);
bool hw_timing_ready(void);
_Noreturn void hw_return_to_flash(void);
void first_boost_run(uint32_t nonce);
void first_boost_fault(void);
#endif
