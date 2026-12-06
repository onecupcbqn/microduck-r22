#include "power_control.h"
#include <assert.h>
#include <stdio.h>

static pm_context fresh(bool qualified) {
    pm_context p;
    assert(pm_init(&p, (pm_config){qualified, 20, 5, 1000}));
    return p;
}
static void start(pm_context *p, uint32_t now) {
    assert(pm_mark_request_sent(p, pm_request_shutdown(p, now)));
}
static void stable_high(pm_context *p, uint32_t t) {
    for (uint32_t i = 0; i <= 20; i += 5) pm_sample_completion(p, t+i, true);
}
static void stable_low(pm_context *p, uint32_t t) {
    for (uint32_t i = 0; i <= 20; i += 5) pm_sample_completion(p, t+i, false);
}
int main(void) {
    pm_context p = fresh(true);
    assert(!pm_get_outputs(&p).main_power_kill);
    assert(!pm_get_outputs(&p).motor_commands_permitted);
    pm_host_booted(&p);
    assert(pm_get_outputs(&p).motor_commands_permitted);
    pm_toggle_pause(&p);
    assert(p.state == PM_PAUSED && pm_get_outputs(&p).host_power_required);
    pm_toggle_pause(&p); assert(p.state == PM_RUNNING);
    start(&p, 100);
    assert(!pm_get_outputs(&p).motor_commands_permitted);
    assert(!pm_mark_request_sent(&p, p.session+1));
    assert(!pm_shutdown_ack(&p, p.session+1));
    assert(pm_shutdown_ack(&p, p.session));
    pm_sample_completion(&p, 1200, false);
    assert(p.state == PM_SHUTDOWN_OVERDUE && pm_get_outputs(&p).host_power_required);
    assert(pm_request_shutdown(&p, 1300) == p.session); /* No timeout restart. */
    pm_toggle_pause(&p); pm_host_booted(&p);
    assert(p.state == PM_SHUTDOWN_OVERDUE);
    stable_low(&p, 1205);
    stable_high(&p, 1230);
    assert(p.state == PM_POWER_CUT && pm_get_outputs(&p).main_power_kill);
    pm_host_booted(&p); pm_toggle_pause(&p);
    assert(pm_request_shutdown(&p, 1400) == 0 && p.state == PM_POWER_CUT);

    p = fresh(true); start(&p, 0);
    stable_high(&p, 5); assert(p.state == PM_SHUTDOWN_WAIT); /* Stale active. */
    pm_sample_completion(&p, 30, false); /* A low glitch cannot arm stale high. */
    stable_high(&p, 35); assert(p.state == PM_SHUTDOWN_WAIT);
    stable_low(&p, 60);
    pm_sample_completion(&p, 85, true);
    pm_sample_completion(&p, 90, true);
    pm_sample_completion(&p, 95, false); /* High glitch resets qualification. */
    pm_sample_completion(&p, 100, true);
    pm_sample_completion(&p, 105, true);
    assert(p.state == PM_SHUTDOWN_WAIT);
    pm_sample_completion(&p, 150, true); /* Missing samples require fresh inactive. */
    stable_high(&p, 155); assert(p.state == PM_SHUTDOWN_WAIT);
    stable_low(&p, 180); stable_high(&p, 205);
    assert(p.state == PM_POWER_CUT);

    /* A two-minute userspace/kernel stall is not permission to cut. This is
       logic time, not proof the real battery can supply two minutes. */
    p = fresh(true); start(&p,0); assert(pm_shutdown_ack(&p,p.session));
    for(uint32_t t=0;t<120000;t+=5) {
        pm_sample_completion_checked(&p,t,true,false);
        assert(!pm_get_outputs(&p).main_power_kill);
    }
    assert(p.state==PM_SHUTDOWN_OVERDUE);
    stable_high(&p,120000); assert(p.state==PM_POWER_CUT);

    p = fresh(false); start(&p, 0);
    pm_sample_completion(&p, 0, false); stable_high(&p, 5);
    pm_sample_completion(&p, 100000, true);
    assert(p.state == PM_SHUTDOWN_OVERDUE && !pm_get_outputs(&p).main_power_kill);

    p = fresh(true); uint32_t sid = pm_request_shutdown(&p, 0);
    pm_sample_completion(&p, 0, false); stable_high(&p, 5);
    assert(!pm_shutdown_ack(&p, sid) && p.state == PM_SHUTDOWN_WAIT);
    assert(pm_get_outputs(&p).shutdown_request_pending); /* Transport failure. */
    assert(pm_mark_request_sent(&p, sid));
    stable_high(&p, 30); assert(p.state == PM_SHUTDOWN_WAIT);

    p = fresh(true); start(&p, UINT32_MAX-30);
    stable_low(&p, UINT32_MAX-30);
    stable_high(&p, UINT32_MAX-5); assert(p.state == PM_POWER_CUT);
    p = fresh(true); start(&p, UINT32_MAX-100);
    pm_sample_completion(&p, 1000, false);
    assert(p.state == PM_SHUTDOWN_OVERDUE); /* Timer wrap. */

    p = fresh(true); pm_emergency_cut(&p);
    assert(p.state == PM_EMERGENCY_CUT && pm_get_outputs(&p).main_power_kill);
    assert(!pm_init(&p, (pm_config){true, 0, 5, 1000}));
    assert(!pm_init(&p, (pm_config){true, 20, 25, 1000}));

    /* A failed I2C/GPIO acquisition cannot age a cached high into CUT, and
       recovery must observe a new stable inactive level before rearming. */
    p = fresh(true); start(&p, 0); stable_low(&p, 0);
    pm_sample_completion_checked(&p,25,true,true);
    pm_sample_completion_checked(&p,30,true,true);
    pm_sample_completion_checked(&p,35,false,true);
    stable_high(&p,40); assert(p.state == PM_SHUTDOWN_WAIT);
    for(uint32_t t=65;t<2000;t+=5)
        pm_sample_completion_checked(&p,t,false,true);
    assert(p.state == PM_SHUTDOWN_OVERDUE);
    stable_high(&p,2000); assert(p.state == PM_SHUTDOWN_OVERDUE);
    stable_low(&p,2025); stable_high(&p,2050);
    assert(p.state == PM_POWER_CUT);

    /* Exhaust all 2^12 sampled level sequences. Independent oracle grants CUT
     * only on five low then five high samples after a delivered request. */
    unsigned cuts = 0;
    for (unsigned mask = 0; mask < 4096; ++mask) {
        p = fresh(true); start(&p, 0);
        bool seen_low = false, oracle_cut = false;
        unsigned run = 0, low_run = 0;
        for (unsigned i = 0; i < 12; ++i) {
            bool high = (mask & (1u << i)) != 0;
            if (!high) { if (++low_run >= 5) seen_low = true; run = 0; }
            else { low_run = 0; if (seen_low && ++run >= 5) oracle_cut = true; }
            pm_sample_completion(&p, i*5, high);
            assert(pm_get_outputs(&p).main_power_kill == oracle_cut);
            if (i == 5) assert(pm_shutdown_ack(&p, p.session) == (p.state != PM_POWER_CUT));
        }
        cuts += oracle_cut;
    }
    printf("PASS: policy scenarios + 4096 completion traces (cut=%u); host build only\n", cuts);
    return 0;
}
