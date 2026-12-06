#include "power_control.h"
#include <string.h>

static bool waiting(const pm_context *p) {
    return p->state == PM_SHUTDOWN_WAIT || p->state == PM_SHUTDOWN_OVERDUE;
}
static bool cut(const pm_context *p) {
    return p->state == PM_POWER_CUT || p->state == PM_EMERGENCY_CUT ||
           p->state == PM_TIMED_CUT;
}
bool pm_init(pm_context *p, pm_config cfg) {
    if (!p || !cfg.completion_debounce_ms ||
        !cfg.max_sample_gap_ms || cfg.max_sample_gap_ms > cfg.completion_debounce_ms ||
        !cfg.shutdown_warning_ms || cfg.shutdown_warning_ms >= UINT32_C(0x80000000) ||
        cfg.completion_debounce_ms >= UINT32_C(0x80000000)) return false;
    memset(p, 0, sizeof(*p));
    p->cfg = cfg; p->state = PM_STARTING;
    return true;
}
void pm_host_booted(pm_context *p) {
    if (p->state == PM_STARTING) p->state = PM_RUNNING;
}
void pm_toggle_pause(pm_context *p) {
    if (p->state == PM_RUNNING) p->state = PM_PAUSED;
    else if (p->state == PM_PAUSED) p->state = PM_RUNNING;
}
uint32_t pm_request_shutdown(pm_context *p, uint32_t now) {
    if (waiting(p)) return p->session;
    if (cut(p)) return 0;
    ++p->session;
    if (!p->session) ++p->session;
    p->requested_at = now;
    p->request_sent = p->ack_received = p->low_seen = false;
    p->low_tracking = p->high_tracking = p->sample_seen = false;
    p->prototype_timer_armed = false;
    p->state = PM_SHUTDOWN_WAIT;
    return p->session;
}
bool pm_mark_request_sent(pm_context *p, uint32_t session) {
    if (!waiting(p) || !session || session != p->session) return false;
    p->request_sent = true;
    return true;
}
bool pm_shutdown_ack(pm_context *p, uint32_t session) {
    if (!waiting(p) || !p->request_sent || session != p->session) return false;
    p->ack_received = true; /* Receipt is diagnostic only: never grants CUT. */
    return true;
}
bool pm_enable_prototype_timer(pm_context *p, uint32_t delay_ms) {
    if (!p || p->state != PM_STARTING || p->session || !delay_ms ||
        delay_ms >= UINT32_C(0x80000000)) return false;
    p->prototype_delay_ms = delay_ms;
    return true;
}
bool pm_shutdown_ack_at(pm_context *p, uint32_t session, uint32_t now) {
    if (!p || !waiting(p) ||
        (uint32_t)(now - p->requested_at) >= UINT32_C(0x80000000) ||
        !pm_shutdown_ack(p, session)) return false;
#ifndef BODY_LIFECYCLE
    if (p->prototype_delay_ms && !p->prototype_timer_armed) {
        p->prototype_ack_at = now;
        p->prototype_timer_armed = true;
    }
#endif
    return true;
}
void pm_tick(pm_context *p, uint32_t now) {
#ifndef BODY_LIFECYCLE
    if (waiting(p) && p->prototype_timer_armed &&
        (uint32_t)(now - p->prototype_ack_at) >= p->prototype_delay_ms) {
        p->state = PM_TIMED_CUT;
        return;
    }
#endif
    if(waiting(p) && (uint32_t)(now-p->requested_at)>=p->cfg.shutdown_warning_ms)
        p->state=PM_SHUTDOWN_OVERDUE;
}
void pm_sample_completion_checked(pm_context *p, uint32_t now,
                                  bool sample_valid, bool asserted) {
    if (!waiting(p)) return;
    pm_tick(p,now);
    if (!waiting(p)) return;
    if (!p->cfg.completion_path_qualified || !p->request_sent) return;
    if (!sample_valid) {
        p->low_seen = p->low_tracking = p->high_tracking = false;
        p->sample_seen = false;
        return;
    }
    if (p->sample_seen &&
        (uint32_t)(now - p->last_sample_at) > p->cfg.max_sample_gap_ms) {
        p->low_seen = false;
        p->low_tracking = false;
        p->high_tracking = false;
    }
    p->sample_seen = true; p->last_sample_at = now;
    if (!asserted) {
        p->high_tracking = false;
        if (!p->low_tracking) {
            p->low_tracking = true; p->low_since = now;
        } else if ((uint32_t)(now - p->low_since) >= p->cfg.completion_debounce_ms) {
            p->low_seen = true;
        }
        return;
    }
    p->low_tracking = false;
    if (!p->low_seen) return; /* Stuck/high at boot or before request cannot cut. */
    if (!p->high_tracking) {
        p->high_tracking = true; p->level_since = now;
    } else if ((uint32_t)(now - p->level_since) >= p->cfg.completion_debounce_ms) {
        p->state = PM_POWER_CUT;
    }
}
void pm_sample_completion(pm_context *p, uint32_t now, bool asserted) {
    pm_sample_completion_checked(p, now, true, asserted);
}
bool pm_confirm_final_frame(pm_context *p, uint32_t session) {
    if(!waiting(p) || !p->cfg.completion_path_qualified || !p->request_sent ||
       !session || session!=p->session)return false;
    p->state=PM_POWER_CUT;
    return true;
}
void pm_emergency_cut(pm_context *p) {
    p->state = PM_EMERGENCY_CUT; /* Separate, explicit destructive fault policy. */
}
pm_outputs pm_get_outputs(const pm_context *p) {
    bool off = cut(p);
    return (pm_outputs){
        .main_power_kill = off, .host_power_required = !off,
        .motor_commands_permitted = p->state == PM_RUNNING,
        .shutdown_request_pending = waiting(p) && !p->request_sent,
        .shutdown_overdue = p->state == PM_SHUTDOWN_OVERDUE,
        .shutdown_session = p->session
    };
}
