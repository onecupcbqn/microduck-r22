#include "first_boost.h"

/* This controller uses measured output, beginning at the independently checked
 * minimum. 40% high is the physical command limit: nominal ~9.10 V with the
 * R22G divider. A low-gain part can fail to reach target; never reduce the
 * duty floor to make the measurement pass. */
enum {
    MIN_VERIFY_START_US = 50000u, MIN_VERIFY_END_US = 120000u,
    STEP_US = 10000u, STEP_TICKS = 32u, PWM_MIN = 1920u, PWM_MAX = 4800u,
    BAND_MIN = 8920u, BAND_MAX = 9080u, REQUIRED_HOLD_MS = 2000u
};

static uint32_t last_change, last_elapsed, band_since;
static unsigned high_ticks;
static bool pwm_started;

void nine_volt_start(void) {
    high_ticks = PWM_MAX;
    mailbox.duty_high_ticks = high_ticks;
}

static void measure_plateau(uint32_t now, uint32_t mv) {
    if (mv < BAND_MIN || mv > BAND_MAX) {
        band_since = 0;
        mailbox.continuous_in_band_ms = 0;
        mailbox.plateau_min_mv = mailbox.plateau_max_mv = 0;
        return;
    }
    if (!band_since) {
        band_since = now;
        mailbox.plateau_min_mv = mailbox.plateau_max_mv = mv;
    }
    if (mv < mailbox.plateau_min_mv) mailbox.plateau_min_mv = mv;
    if (mv > mailbox.plateau_max_mv) mailbox.plateau_max_mv = mv;
    mailbox.continuous_in_band_ms = (now - band_since)/1000u;
}

enum boost_fault nine_volt_update(const reading *s, bool running, bool enabled) {
    uint32_t elapsed = hw_pulse_elapsed_us();
    if (elapsed < last_elapsed || elapsed - last_elapsed > 2000u) return TIMING;
    last_elapsed = elapsed;
    mailbox.elapsed_us = elapsed;
    if (!running) return OK;
    /* A pin snapshot and counter read can straddle an edge. Allow two 100 us
     * timer steps at the leading edge and the final scan at the trailing edge. */
    if (!enabled) {
        if (elapsed > LEAD_US + 200u && elapsed < LEAD_US + PULSE_US - 200u)
            return ENABLE_PIN;
        return OK;
    }
    mailbox.final_active_mv = s->servo_mv;
    if (!pwm_started) {
        if (!hw_minimum_sensed()) return ENABLE_PIN;
        if (s->servo_mv > 8500u) return MINIMUM_FAILED;
        if (elapsed < MIN_VERIFY_START_US) return OK;
        if (s->servo_mv < 7900u || s->servo_mv > 8400u || s->servo_mv < s->sys_mv + 150u)
            return MINIMUM_FAILED;
        if (elapsed < MIN_VERIFY_END_US) return OK;
        if (!hw_set_drive(PWM_MAX)) return ENABLE_PIN;
        pwm_started = true;
        last_change = elapsed;
        return OK;
    }

    if (!hw_drive_matches(high_ticks)) return ENABLE_PIN;
    if (s->servo_mv < 7800u || s->servo_mv < s->sys_mv + 100u ||
        s->servo_mv + 350u < mailbox.active_peak_mv) return TRACKING_FAILED;
    measure_plateau(elapsed, s->servo_mv);
    /* If the output is still outside the target band after three seconds, the
     * remaining hardware window is too short for the required 2 s final hold. */
    if (elapsed >= LEAD_US + PULSE_US - REQUIRED_HOLD_MS * 1000u && !band_since)
        return TRACKING_FAILED;

    if (elapsed - last_change < STEP_US) return OK;
    last_change = elapsed;
    unsigned next = high_ticks;
    if (s->servo_mv < 8980u && high_ticks > PWM_MIN)
        next = high_ticks - PWM_MIN > STEP_TICKS ? high_ticks - STEP_TICKS : PWM_MIN;
    else if (s->servo_mv > 9020u && high_ticks < PWM_MAX)
        next = PWM_MAX - high_ticks > STEP_TICKS ? high_ticks + STEP_TICKS : PWM_MAX;
    if (next != high_ticks) {
        if (!hw_set_drive(next)) return ENABLE_PIN;
        mailbox.duty_high_ticks = high_ticks = next;
    }
    return OK;
}

bool nine_volt_finished(void) {
    return pwm_started && mailbox.continuous_in_band_ms >= REQUIRED_HOLD_MS;
}
