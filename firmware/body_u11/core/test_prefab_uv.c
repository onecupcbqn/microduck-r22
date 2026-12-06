#include "prefab_uv.h"
#include "voltage_control.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void fresh(prefab_uv_context *u, pm_context *p, uint32_t now) {
    assert(pm_init(p, prefab_power_config()));
    assert(prefab_uv_init(u, p, now, true)); /* Qualified simulated ADC only. */
    assert(p->prototype_delay_ms == 120000);
    assert(!p->cfg.completion_path_qualified);
    pm_host_booted(p);
}

static void config_and_thresholds(void) {
    prefab_uv_context u;
    pm_context p;
    assert(pm_init(&p, prefab_power_config()));
    assert(!prefab_uv_init(&u, &p, 0, false));
    assert(!u.initialized && !p.prototype_delay_ms);
    assert(prefab_uv_init(&u, &p, 0, true));
    assert(u.uv.cfg.warning_mV == 7200 && u.uv.cfg.shutdown_mV == 7000);
    assert(u.uv.cfg.warning_ms == 100 && u.uv.cfg.shutdown_ms == 200);
    assert(u.uv.cfg.maximum_gap_ms == 10 && u.uv.cfg.invalid_ms == 50);
    pm_host_booted(&p);
    assert(!prefab_uv_init(&u, &p, 0, true)); /* No running reset. */
    for (uint32_t t = 0; t <= 250; t += 10)
        assert(prefab_uv_tick(&u, &p, t, true, t, 7200));
    assert(!u.uv.warning && !u.uv.shutdown_requested);
    for (uint32_t t = 260; t <= 560; t += 10)
        (void)prefab_uv_tick(&u, &p, t, true, t, 7000);
    assert(u.uv.warning && !u.uv.shutdown_requested); /* Strict <7000. */
    assert(pm_get_outputs(&p).motor_commands_permitted); /* Warning only. */

    fresh(&u, &p, 0);
    for (uint32_t t = 0; t <= 190; t += 10)
        (void)prefab_uv_tick(&u, &p, t, true, t, 6900);
    assert(!u.uv.shutdown_requested);
    assert(prefab_uv_tick(&u, &p, 200, true, 200, 8000)); /* Warning does not inhibit motion. */
    assert(!u.uv.shutdown_requested); /* 190 ms sag not 200 ms persistence. */

    fresh(&u, &p, 0);
    (void)prefab_uv_tick(&u, &p, 0, true, 0, 6500);
    assert(!u.uv.shutdown_requested); /* Strict <6500 fast request. */
    assert(!prefab_uv_tick(&u, &p, 10, true, 10, 6499));
    assert(u.uv.shutdown_requested && p.state == PM_SHUTDOWN_WAIT);
    assert(!p.prototype_timer_armed && !pm_get_outputs(&p).main_power_kill);
    uint32_t session = p.session;
    assert(!prefab_uv_init(&u, &p, 10, true)); /* No shutdown cancellation. */
    assert(!prefab_uv_tick(&u, &p, 20, true, 20, 8300));
    assert(u.uv.shutdown_requested && p.session == session);
    puts("PASS: frozen config, exact thresholds, short sag, fast request, rebound latch");
}

static void ADC_and_schedule(void) {
    prefab_uv_context u;
    pm_context p;
    fresh(&u, &p, 0);
    assert(prefab_uv_tick(&u, &p, 10, true, 5, 8000)); /* 10 ms gap, 5 ms age. */
    assert(!u.uv.ADC_fault);
    for (uint32_t t = 20; t < 70; t += 10) {
        assert(!prefab_uv_tick(&u, &p, t, true, t - 6, 5500));
        assert(!u.uv.shutdown_requested); /* Stale low cannot take fast path. */
    }
    assert(!prefab_uv_tick(&u, &p, 70, true, 64, 5500));
    assert(u.uv.ADC_fault && u.uv.shutdown_requested);
    assert(!pm_get_outputs(&p).main_power_kill);
    assert(!prefab_uv_tick(&u, &p, 80, true, 80, 8400));
    assert(u.uv.ADC_fault && u.uv.shutdown_requested);

    fresh(&u, &p, 0);
    assert(!prefab_uv_tick(&u, &p, 0, false, 0, 5500));
    assert(!u.uv.shutdown_requested);
    assert(prefab_uv_tick(&u, &p, 10, true, 10, 8000));
    assert(!u.uv.ADC_fault);

    fresh(&u, &p, 0);
    assert(!prefab_uv_tick(&u, &p, 11, true, 11, 8000)); /* First-call deadline. */
    assert(u.uv.ADC_fault && u.uv.shutdown_requested);
    fresh(&u, &p, 0);
    assert(prefab_uv_tick(&u, &p, 0, true, 0, 8000));
    assert(!prefab_uv_tick(&u, &p, 11, true, 11, 6900));
    assert(u.uv.ADC_fault && u.uv.shutdown_requested); /* No endless gap reset. */

    uint32_t start = UINT32_MAX - 15u;
    fresh(&u, &p, start);
    for (uint32_t dt = 0; dt <= 200; dt += 10)
        (void)prefab_uv_tick(&u, &p, start + dt, true, start + dt - 5, 6900);
    assert(u.uv.shutdown_requested && !u.uv.ADC_fault);
    puts("PASS: ADC qualification/age, 50 ms invalid, 10/11 ms scheduling, counter wrap");
}

static void slow_fall_ACK_and_common_rail(void) {
    prefab_uv_context u;
    pm_context p;
    sd_context bus;
    vc_context voltage;
    fresh(&u, &p, 0);
    assert(sd_init(&bus, prefab_shutdown_bus_config()));
    /* Existing voltage-core test calibration, not physical board calibration. */
    assert(vc_init(&voltage, (vc_config){8176,9721,8600,9300,2000,30,20,150,2400,true}));
    assert(vc_arm(&voltage, 0));
    assert(vc_request(&voltage, 9000));
    uint32_t stopped = 0, requested = 0;
    for (uint32_t t = 0; t <= 1330; t += 10) {
        /* True fall 1 mV/ms; maximum +100 mV error and 5 ms acquisition age. */
        uint32_t acquired = t >= 5 ? t - 5 : 0;
        uint16_t measured = (uint16_t)(8000 - acquired + 100);
        bool motion = prefab_uv_tick(&u, &p, t, true, acquired, measured);
        vc_tick(&voltage, t, true, measured);
        if (!motion && !stopped) stopped = t;
        if (u.uv.shutdown_requested && !requested) requested = t;
        if (stopped) assert(!pm_get_outputs(&p).motor_commands_permitted);
        assert(!pm_get_outputs(&p).main_power_kill);
        assert(pm_get_outputs(&p).host_power_required);
        if (t >= 40) assert(vc_get(&voltage).boost_enable);
    }
    assert(stopped == 1310 && requested == 1310); /* Stop output precedes UART dispatch. */
    assert(PREFAB_UV_REQUEST_BOUND_MS == 245 && PREFAB_UV_REQUEST_MIN_MV == 6654);
    uint32_t dispatch_voltage = 8000 - requested - PREFAB_UV_REQUEST_DISPATCH_MS;
    assert(dispatch_voltage >= PREFAB_UV_REQUEST_MIN_MV);
    assert(dispatch_voltage > PREFAB_UV_HARD_KILL_CORNER_MV);
    /* The stop decision above precedes request dispatch; no UART is driven. */
    assert(pm_get_outputs(&p).shutdown_request_pending);
    assert(requested + PREFAB_UV_REQUEST_DISPATCH_MS == 1330);
    uint8_t token[16] = {1,2,3,4,5,6,7,8,9};
    uint8_t frame[SD_PAYLOAD_SIZE];
    assert(pm_mark_request_sent(&p, p.session));
    assert(sd_arm(&bus, p.session, token, 1330));
    assert(sd_encode(frame, SD_KIND_ACK, p.session, token));
    uint8_t bad[SD_PAYLOAD_SIZE];
    memcpy(bad, frame, sizeof bad); bad[15] ^= 1;
    assert(sd_receive_for_power(&bus, &p, bad, sizeof bad, true, 1330, 1330) == SD_REJECTED);
    assert(!p.prototype_timer_armed);
    const uint32_t ack_at = 1500;
    for (uint32_t t = 1340; t < ack_at; t += 10) {
        assert(!prefab_uv_tick(&u, &p, t, true, t, 7800));
        vc_tick(&voltage, t, true, 7800);
    }
    assert(sd_receive_for_power(&bus, &p, frame, sizeof frame, true, ack_at, ack_at) == SD_ACK_RECEIVED);
    assert(p.prototype_ack_at == ack_at);
    for (uint32_t t = ack_at; t < ack_at + 120000; t += 10) {
        assert(!prefab_uv_tick(&u, &p, t, true, t, 7800));
        vc_tick(&voltage, t, true, 7800);
        if (t == ack_at + 1000) {
            assert(sd_receive_for_power(&bus, &p, frame, sizeof frame, true, t, t) == SD_ACK_RECEIVED);
            assert(p.prototype_ack_at == ack_at);
        }
        assert(!pm_get_outputs(&p).main_power_kill);
        assert(pm_get_outputs(&p).host_power_required && vc_get(&voltage).boost_enable);
    }
    assert(sd_encode(frame, SD_KIND_KERNEL_FINAL, p.session, token));
    assert(sd_receive_for_power(&bus, &p, frame, sizeof frame, true,
                               ack_at + 119990, ack_at + 119990) == SD_REJECTED);
    assert(!prefab_uv_tick(&u, &p, ack_at + 119999, true, ack_at + 119999, 7800));
    assert(!pm_get_outputs(&p).main_power_kill);
    assert(!prefab_uv_tick(&u, &p, ack_at + 120000, true, ack_at + 120000, 7800));
    assert(p.state == PM_TIMED_CUT && pm_get_outputs(&p).main_power_kill);
    assert(!pm_get_outputs(&p).host_power_required);
    printf("PASS: 1 V/s +100 mV/5 ms/10 ms ramp: stop=%u ms request=%u ms, "
           "20 ms dispatch bound=%u mV (>5850); ACK+120000 ms timed CUT, "
           "common regulator stays on until CUT\n", stopped, requested, dispatch_voltage);
}

int main(void) {
    config_and_thresholds();
    ADC_and_schedule();
    slow_fall_ACK_and_common_rail();
    puts("HOST POLICY TEST ONLY: no MCU binding, flashing, UART or Linux shutdown executed");
    return 0;
}
