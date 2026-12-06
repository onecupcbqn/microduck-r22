#ifndef DUCK_VOLTAGE_CONTROL_H
#define DUCK_VOLTAGE_CONTROL_H
#include <stdbool.h>
#include <stdint.h>

/* Product requirement: a running servo loses communication above 10 V.
 * The prototype command ceiling reserves 200 mV below the 9.5 V operating target
 * and 700 mV below the absolute limit for regulation error and transients;
 * independent analog protection must also satisfy the 10 V rail limit. */
#define VC_SERVO_ABSOLUTE_MAX_MV 10000u
#define VC_SERVO_RUNTIME_TARGET_MAX_MV 9500u
#define VC_SERVO_COMMAND_MAX_MV 9300u

/* Optional SERVO_V_ADC slow correction; fixed small prototype policy.
 * +/-20 mV is a REQUIRED, measured output-referred total ADC envelope,
 * independent of the BAT_ADC qualification. No board is qualified here.
 * Reserve applies to EVERY feedback target, preserving continuous requests.
 * Quasi-static reserve leaves 25 mV after ADC(20), deadband(4), PWM rounding
 * (<=1) for slow tracking; load steps can exceed that allowance.
 * This is not a fast overvoltage clamp. */
#define VC_FEEDBACK_ADC_ERROR_MV 20u
#define VC_FEEDBACK_RESERVE_MV 50u
#define VC_FEEDBACK_PERIOD_MS 100u
#define VC_FEEDBACK_MAX_ADC_AGE_MS 20u
#define VC_FEEDBACK_TRIM_LIMIT_MV 350
#define VC_FEEDBACK_DEADBAND_MV 4
#define VC_FEEDBACK_MAX_STEP_UV 5000

/* Calibrated voltage-command sequencer, not a TPS61288 current/power limiter.
 * The board adapter must preserve the independent host power policy.
 * This module has no main-power-kill output. */
typedef struct {
    uint32_t high_duty_low_mV, low_duty_high_mV;
    uint32_t request_min_mV, request_max_mV;
    uint32_t slew_mV_per_second, settle_ms, max_tick_gap_ms;
    uint32_t input_headroom_mV;
    uint16_t period_ticks;
    bool calibration_qualified;
} vc_config;
typedef enum { VC_IDLE, VC_SETTLING, VC_ACTIVE } vc_state;
typedef struct {
    vc_config cfg;
    vc_state state;
    uint32_t last_ms, settling_since, requested_mV;
    uint32_t applied_uV; /* qualified endpoints <=18,000,000 uV */
    bool initialized, tick_seen, sample_hold;
    int32_t feedback_trim_uV;
    uint32_t feedback_updated_ms;
    bool feedback_enabled;
} vc_context;
typedef struct {
    uint16_t high_ticks;
    uint32_t applied_mV, requested_mV;
    bool boost_enable, sample_hold, valid;
    vc_state state;
    int32_t feedback_trim_uV;
    bool feedback_saturated;
} vc_outputs;

bool vc_init(vc_context *v, vc_config cfg);
bool vc_request(vc_context *v, uint32_t target_mV);
/* Optional, once after init and BEFORE arm. Must check success. Qualified
 * means SERVO_V_ADC divider/reference/settling/temperature/noise/quantization
 * jointly meet +/-20 mV at the OUTPUT. Requires <=1 mV PWM rounding.
 * Starts at -350 mV trim, then approaches requested_mV - 50 mV slowly.
 * Existing config initializers and feedforward-only callers remain valid. */
bool vc_enable_feedback(vc_context *v, bool servo_adc_qualified);
/* Call once when starting the regulator from its disabled state. Never use
 * this as a response to an ordinary shutdown request while the host is on. */
bool vc_arm(vc_context *v, uint32_t now_ms);
/* Stale/invalid ADC or a delayed tick HOLDS the active output, rather than
 * cutting a shared host rail or catching up with a large voltage jump. */
void vc_tick(vc_context *v, uint32_t now_ms, bool adc_fresh, uint32_t input_mV);
/* Feedback-mode replacement for vc_tick (do NOT call both).
 * U11 PA1/physical6 SERVO_V_ADC, converted to calibrated output mV.
 * sampled_at is the actual acquisition time, never refreshed cached data.
 * Call at the existing BAT tick rate. Invalid/stale SERVO or BAT, a delayed
 * tick, or a legacy vc_tick call in feedback mode holds BOTH ramp and trim;
 * active BOOST_EN stays asserted, including pause/shutdown wait.
 * Trim updates only after ramp completion, at >=100 ms intervals, Ki=0.5/s
 * (~0.08 Hz), <=5 mV/update, +/-350 mV, with endpoint anti-windup.
 * Scheduler gaps never produce a catch-up integration step. */
void vc_tick_feedback(vc_context *v, uint32_t now_ms,
                      bool bat_fresh, uint32_t input_mV,
                      bool servo_valid, uint32_t sampled_at,
                      uint32_t servo_mV);
/* applied_mV remains the equivalent PWM voltage (now including trim),
 * NOT measured output. requested_mV is never raised by feedback. */
vc_outputs vc_get(const vc_context *v);
#endif
