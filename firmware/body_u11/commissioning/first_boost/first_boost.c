#include "first_boost.h"

volatile boost_mailbox mailbox __attribute__((section(".mailbox"),used));

static uint32_t new_challenge(uint32_t seed, uint32_t salt) {
    uint32_t challenge = (seed ^ salt) * 2654435761u;
    if (!challenge || challenge == seed) return seed == 1u ? 2u : 1u;
    return challenge;
}

static void terminal(enum boost_fault fault) {
    hw_off();
    if (mailbox.state == ACTIVE && mailbox.servo_mv > mailbox.active_peak_mv)
        mailbox.active_peak_mv = mailbox.servo_mv;
    mailbox.challenge = 0;
    mailbox.fault = fault;
    mailbox.state = fault == OK ? DONE : FAULT;
    if (fault != CORE_FAULT && hw_timing_ready()) {
        hw_window_start(RESULT_MS);
        while (hw_window_open()) hw_service_watchdog();
    }
    hw_return_to_flash();
}

void first_boost_fault(void) { terminal(CORE_FAULT); }

static void publish(reading *s) {
    mailbox.sys_mv = s->sys_mv;
    mailbox.servo_mv = s->servo_mv;
    mailbox.vdda_mv = s->vdda_mv;
    mailbox.current_adc = s->current_adc;
    mailbox.ntc_adc = s->ntc_adc;
    ++mailbox.samples;
}

void first_boost_run(uint32_t nonce) {
    uint32_t challenge = new_challenge(nonce, ARM_COMMAND);
    uint32_t presettle = 0, pre_samples = 0, active_samples = 0, ready_age = 0;
    uint32_t baseline = 0, peak = 0;
#ifdef BENCH_NINE_VOLT
    uint16_t ended_at = 0, previous;
#else
    uint16_t active_at = 0, ended_at = 0, previous;
#endif
    enum boost_state phase = INIT;
    mailbox.magic = MAILBOX_MAGIC;
    mailbox.version = MAILBOX_VERSION;
    mailbox.launch_nonce = nonce;
    if (!nonce || !hw_init()) terminal(STARTUP);
    previous = hw_us();

    for (;;) {
        hw_service_watchdog();
        reading s;
        if (!hw_sample(&s)) terminal(ADC_FAILED);
        uint16_t now = hw_us();
        uint16_t gap = (uint16_t)(now - previous);
        previous = now;
        publish(&s);
        if (s.vdda_mv < 3100u || s.vdda_mv > 3500u) terminal(VDD_RANGE);
        if (s.sys_mv < 6600u || s.sys_mv > 7800u) terminal(INPUT_RANGE);
        #ifdef BENCH_NINE_VOLT
        if (s.servo_mv < 5700u || s.servo_mv >= 9150u) terminal(OUTPUT_RANGE);
#else
        if (s.servo_mv < 5700u || s.servo_mv >= 8650u) terminal(OUTPUT_RANGE);
#endif
        if (phase == ACTIVE && s.servo_mv + 500u < baseline) terminal(OUTPUT_RANGE);
#ifdef BENCH_NINE_VOLT
        if (phase != ACTIVE && phase != POST && !hw_minimum_sensed()) terminal(ENABLE_PIN);
#else
        if (!hw_minimum_sensed()) terminal(ENABLE_PIN);
#endif
        if (phase != ACTIVE && hw_enable_sensed()) terminal(ENABLE_PIN);
        if (phase <= ARMED &&
            (s.servo_mv > s.sys_mv + 150u ||
             s.servo_mv + 1250u < s.sys_mv)) terminal(OUTPUT_RANGE);

        if (phase == INIT) {
            presettle += gap;
            ++pre_samples;
            if (presettle >= 100000u && pre_samples >= 64u) {
                mailbox.pre_samples = pre_samples;
                mailbox.challenge = challenge;
                mailbox.state = phase = READY;
            }
        }
        if (phase == ARMED && !hw_window_open()) terminal(ARM_EXPIRED);
        if (phase == READY && (ready_age += gap) >= READY_WAIT_US) terminal(READY_EXPIRED);

        if (mailbox.command) {
            uint32_t command = mailbox.command;
            uint32_t token = mailbox.token;
            mailbox.command = 0;
            mailbox.token = 0;
            if (token != challenge) terminal(COMMAND_ERROR);
            if (phase == READY && command == ARM_COMMAND) {
                hw_window_start(ARM_WINDOW_MS);
                if (!hw_window_open()) terminal(ARM_EXPIRED);
                challenge = new_challenge(challenge, FIRE_COMMAND);
                mailbox.challenge = challenge;
                mailbox.state = phase = ARMED;
            } else if (phase == ARMED && command == FIRE_COMMAND) {
                mailbox.challenge = 0;
                mailbox.baseline_mv = baseline = s.servo_mv;
                mailbox.active_min_mv = UINT32_MAX;
#ifdef BENCH_NINE_VOLT
                nine_volt_start();
#else
                active_at = hw_us();
#endif
                if (!hw_window_open() || !hw_pulse()) terminal(ENABLE_PIN);
                mailbox.state = phase = ACTIVE;
            } else {
                terminal(COMMAND_ERROR);
            }
        }
        if (phase == ACTIVE) {
#ifndef BENCH_NINE_VOLT
            mailbox.elapsed_us = (uint16_t)(hw_us() - active_at);
            if (mailbox.elapsed_us > LEAD_US + PULSE_US + 1000u || gap > 1500u)
                terminal(TIMING);
#else
            if (gap > 1500u) terminal(TIMING);
#endif
            bool running = hw_pulse_running();
#ifdef BENCH_NINE_VOLT
            bool enabled = hw_enable_sensed();
            enum boost_fault control_fault = nine_volt_update(&s, running, enabled);
            if (control_fault != OK) terminal(control_fault);
            if (enabled) {
#else
            if (hw_enable_sensed()) {
#endif
                if (!running) terminal(ENABLE_PIN);
                if (s.servo_mv > peak) mailbox.active_peak_mv = peak = s.servo_mv;
                if (s.servo_mv < mailbox.active_min_mv) mailbox.active_min_mv = s.servo_mv;
                mailbox.active_samples = ++active_samples;
            }
            if (!running) {
                hw_off();
                if (hw_enable_sensed()) terminal(ENABLE_PIN);
                if (active_samples < 2u || peak < baseline + 120u) terminal(NO_RISE);
#ifdef BENCH_NINE_VOLT
                if (!nine_volt_finished()) terminal(TRACKING_FAILED);
#endif
                ended_at = hw_us();
                mailbox.state = phase = POST;
            }
        }
        if (phase == POST && (uint16_t)(hw_us() - ended_at) >= 25000u) {
            mailbox.post_mv = s.servo_mv;
            terminal(OK);
        }
    }
}
