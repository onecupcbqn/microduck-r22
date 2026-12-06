#include "voltage_control.h"
#include <stddef.h>
#include <string.h>
#include "fixed_math.h"

bool vc_init(vc_context *v, vc_config c)
{
    if (v == NULL) return false;
    memset(v, 0, sizeof(*v));
    if (c.high_duty_low_mV < 4000 || c.low_duty_high_mV > 18000 ||
        c.high_duty_low_mV >= c.low_duty_high_mV ||
        c.request_min_mV < c.high_duty_low_mV ||
        c.request_max_mV > c.low_duty_high_mV ||
        c.request_max_mV > VC_SERVO_COMMAND_MAX_MV ||
        c.request_min_mV >= c.request_max_mV ||
        c.period_ticks < 100 || c.period_ticks > 60000 ||
        c.slew_mV_per_second == 0 || c.slew_mV_per_second > 100000 ||
        c.settle_ms == 0 || c.settle_ms > 60000 ||
        c.max_tick_gap_ms == 0 || c.max_tick_gap_ms > 1000 ||
        c.input_headroom_mV > 2000) return false;
    v->cfg = c;
    v->initialized = true;
    v->state = VC_IDLE;
    v->requested_mV = c.request_min_mV;
    v->applied_uV = c.high_duty_low_mV * 1000;
    return true;
}

bool vc_request(vc_context *v, uint32_t target_mV)
{
    if (v == NULL || !v->initialized ||
        target_mV < v->cfg.request_min_mV ||
        target_mV > v->cfg.request_max_mV) return false;
    v->requested_mV = target_mV;
    return true;
}

bool vc_enable_feedback(vc_context *v, bool servo_adc_qualified)
{
    if (v == NULL || !v->initialized || v->state != VC_IDLE ||
        !servo_adc_qualified || v->feedback_enabled ||
        v->cfg.request_min_mV < v->cfg.high_duty_low_mV + VC_FEEDBACK_RESERVE_MV)
        return false;
    /* Bound half a timer quantum to 1 mV, using the calibrated span. */
    if (v->cfg.low_duty_high_mV - v->cfg.high_duty_low_mV >
        2u * v->cfg.period_ticks) return false;
    v->feedback_enabled = true;
    v->feedback_trim_uV = -VC_FEEDBACK_TRIM_LIMIT_MV * 1000;
    return true;
}

bool vc_arm(vc_context *v, uint32_t now_ms)
{
    if (v == NULL || !v->initialized ||
        !v->cfg.calibration_qualified || v->state != VC_IDLE) return false;
    v->state = VC_SETTLING;
    v->last_ms = now_ms;
    v->settling_since = now_ms;
    v->tick_seen = false;
    v->sample_hold = false;
    return true;
}

#ifdef BODY_LIFECYCLE
__attribute__((noinline))
#endif
void vc_tick_feedback(vc_context *v, uint32_t now_ms,
                      bool adc_fresh, uint32_t input_mV,
                      bool servo_valid, uint32_t sampled_at,
                      uint32_t servo_mV)
{
    if (v == NULL || !v->initialized || v->state == VC_IDLE) return;
    uint32_t dt = now_ms - v->last_ms;
    v->last_ms = now_ms;
    v->tick_seen = true;
    bool valid = adc_fresh && input_mV >= 2000 && input_mV <= 18000 &&
        input_mV + v->cfg.input_headroom_mV <= v->requested_mV &&
        dt <= v->cfg.max_tick_gap_ms;
    if (v->feedback_enabled) {
        valid = valid && servo_valid && servo_mV >= 2000 && servo_mV <= 18000 &&
            now_ms - sampled_at <= VC_FEEDBACK_MAX_ADC_AGE_MS;
        if (!valid) v->feedback_updated_ms = now_ms;
    }
    v->sample_hold = !valid;
    if (v->state == VC_SETTLING) {
        /* A gap or invalid sample restarts the continuous-settling interval. */
        if (!valid) v->settling_since = now_ms;
        if (valid && now_ms - v->settling_since >= v->cfg.settle_ms)
            v->state = VC_ACTIVE;
        v->feedback_updated_ms = now_ms;
        return;
    }
    if (!valid) return;
    uint32_t reserve = v->feedback_enabled ? VC_FEEDBACK_RESERVE_MV : 0;
    uint32_t target = (v->requested_mV - reserve) * 1000;
    bool ramping = v->applied_uV != target;
    /* mV/s * ms has units of uV; retain sub-mV steps without float. */
    uint32_t step = v->cfg.slew_mV_per_second * dt;
    if (target > v->applied_uV) {
        uint32_t delta = target - v->applied_uV;
        v->applied_uV += delta < step ? delta : step;
    } else {
        uint32_t delta = v->applied_uV - target;
        v->applied_uV -= delta < step ? delta : step;
    }
    if (!v->feedback_enabled) return;
    if (ramping) {
        v->feedback_updated_ms = now_ms;
        return;
    }
    uint32_t elapsed = now_ms - v->feedback_updated_ms;
    if (elapsed < VC_FEEDBACK_PERIOD_MS) return;
    v->feedback_updated_ms = now_ms;
    /* Age <=20 ms and period >=100 ms prohibit reusing an acquisition. */
    if (elapsed > VC_FEEDBACK_PERIOD_MS + v->cfg.max_tick_gap_ms) return;
    int32_t error = (int32_t)(v->applied_uV / 1000) - (int32_t)servo_mV;
    if (error > VC_FEEDBACK_DEADBAND_MV) error -= VC_FEEDBACK_DEADBAND_MV;
    else if (error < -VC_FEEDBACK_DEADBAND_MV) error += VC_FEEDBACK_DEADBAND_MV;
    else error = 0;
    /* mV * ms / 2 = uV for Ki=0.5/s; no floating point or PID state. */
    int32_t correction = error * (int32_t)elapsed / 2;
    if (correction > VC_FEEDBACK_MAX_STEP_UV) correction = VC_FEEDBACK_MAX_STEP_UV;
    if (correction < -VC_FEEDBACK_MAX_STEP_UV) correction = -VC_FEEDBACK_MAX_STEP_UV;
    int32_t lo = (int32_t)(v->cfg.high_duty_low_mV * 1000) - (int32_t)v->applied_uV;
    int32_t hi = (int32_t)(v->cfg.low_duty_high_mV * 1000) - (int32_t)v->applied_uV;
    if (lo < -VC_FEEDBACK_TRIM_LIMIT_MV * 1000) lo = -VC_FEEDBACK_TRIM_LIMIT_MV * 1000;
    if (hi > VC_FEEDBACK_TRIM_LIMIT_MV * 1000) hi = VC_FEEDBACK_TRIM_LIMIT_MV * 1000;
    int32_t trim = v->feedback_trim_uV + correction;
    v->feedback_trim_uV = trim < lo ? lo : trim > hi ? hi : trim;
}

void vc_tick(vc_context *v, uint32_t now_ms, bool adc_fresh, uint32_t input_mV)
{
    vc_tick_feedback(v, now_ms, adc_fresh, input_mV, false, 0, 0);
}

vc_outputs vc_get(const vc_context *v)
{
    vc_outputs o = {0};
    /* For the board's non-inverting timer, compare above ARR means steady
       high, the lowest command. Adapters must also check valid=false. */
    o.high_ticks = UINT16_MAX;
    if (v == NULL || !v->initialized) return o;
    uint32_t span = (v->cfg.low_duty_high_mV -
                              v->cfg.high_duty_low_mV) * 1000;
    uint32_t upper = v->cfg.low_duty_high_mV * 1000;
    int32_t equivalent = (int32_t)v->applied_uV + v->feedback_trim_uV;
    int32_t lower = (int32_t)(v->cfg.high_duty_low_mV * 1000);
    o.feedback_saturated = v->feedback_enabled &&
        (v->feedback_trim_uV <= -VC_FEEDBACK_TRIM_LIMIT_MV * 1000 ||
         v->feedback_trim_uV >= VC_FEEDBACK_TRIM_LIMIT_MV * 1000 ||
         equivalent <= lower || equivalent >= (int32_t)upper);
    if (equivalent < lower) equivalent = lower;
    if (equivalent > (int32_t)upper) equivalent = (int32_t)upper;
    uint32_t ticks = fixed_muldiv16(upper-(uint32_t)equivalent,v->cfg.period_ticks,span,true);
    o.high_ticks = (uint16_t)ticks;
    o.applied_mV = ((uint32_t)equivalent + 500)/1000;
    o.feedback_trim_uV = v->feedback_trim_uV;
    o.requested_mV = v->requested_mV;
    o.boost_enable = v->state == VC_ACTIVE;
    o.sample_hold = v->sample_hold;
    o.state = v->state;
    o.valid = true;
    return o;
}
