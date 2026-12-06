#include "prefab_uv.h"
#include <string.h>

_Static_assert(PREFAB_UV_WARNING_MV > PREFAB_UV_SHUTDOWN_MV,
               "warning must precede normal shutdown");
_Static_assert(PREFAB_UV_SHUTDOWN_MV > PREFAB_UV_FAST_REQUEST_MV,
               "fast request is a lower, immediate fallback");
_Static_assert(PREFAB_UV_REQUEST_MIN_MV > PREFAB_UV_HARD_KILL_CORNER_MV,
               "normal request must precede the existing hard KILL corner");

pm_config prefab_power_config(void) {
    return (pm_config){
        .completion_path_qualified = false,
        .completion_debounce_ms = 20,
        .max_sample_gap_ms = 5,
        .shutdown_warning_ms = 1000
    };
}

sd_config prefab_shutdown_bus_config(void) {
    return (sd_config){
        .minimum_guard_ms = 20,
        .maximum_RX_age_ms = 50,
        .maximum_final_age_ms = 200,
        .kernel_path_qualified = false
    };
}

bool prefab_uv_init(prefab_uv_context *p, pm_context *power,
                    uint32_t now, bool adc_qualified) {
    if (!p) return false;
    /* A live/waiting power context cannot be reset through this adapter. */
    if (!power || power->state != PM_STARTING || power->session ||
        power->cfg.completion_path_qualified) return false;
    memset(p, 0, sizeof(*p));
    uv_config c = {
        .warning_mV = PREFAB_UV_WARNING_MV,
        .shutdown_mV = PREFAB_UV_SHUTDOWN_MV,
        .warning_ms = PREFAB_UV_WARNING_MS,
        .shutdown_ms = PREFAB_UV_SHUTDOWN_MS,
        .maximum_gap_ms = PREFAB_UV_MAX_GAP_MS,
        .invalid_ms = PREFAB_UV_INVALID_MS,
        .ADC_qualified = adc_qualified
    };
    if (!uv_init(&p->uv, c) ||
        !pm_enable_prototype_timer(power, PREFAB_SHUTDOWN_DELAY_MS)) return false;
    /* Include init -> first tick in the scheduling deadline. */
    p->uv.seen = true;
    p->uv.last = now;
    p->initialized = true;
    return true;
}

#ifdef BODY_LIFECYCLE
static bool timed_condition(bool present,uint32_t now,uint32_t duration,bool *tracking,uint32_t *since){
    if(!*tracking)*since=now;
    *tracking=present;
    return present && now-*since>=duration;
}
#endif

bool prefab_uv_tick(prefab_uv_context *p, pm_context *power,
                    uint32_t now, bool adc_valid, uint32_t sampled_at,
                    uint16_t sys_raw_mV) {
    if (!p || !p->initialized || !power) return false;
#ifdef BODY_LIFECYCLE
    uv_context *uv=&p->uv;
    bool missed_deadline=now-uv->last>PREFAB_UV_MAX_GAP_MS;
    bool fresh=adc_valid && now-sampled_at<=PREFAB_UV_MAX_ADC_AGE_MS;
    uv->last=now;
    if(timed_condition(fresh && sys_raw_mV<PREFAB_UV_WARNING_MV,now,PREFAB_UV_WARNING_MS,&uv->warning_tracking,&uv->warning_since))uv->warning=true;
    if(timed_condition(fresh && sys_raw_mV<PREFAB_UV_SHUTDOWN_MV,now,PREFAB_UV_SHUTDOWN_MS,&uv->shutdown_tracking,&uv->shutdown_since) ||
       (fresh && sys_raw_mV<PREFAB_UV_FAST_REQUEST_MV))uv->warning=uv->shutdown_requested=true;
    if(missed_deadline || timed_condition(!fresh,now,PREFAB_UV_INVALID_MS,&uv->invalid_tracking,&uv->invalid_since))
        uv->ADC_fault=uv->shutdown_requested=true;
#else
    bool missed_deadline = (uint32_t)(now - p->uv.last) > PREFAB_UV_MAX_GAP_MS;
    bool fresh = adc_valid &&
        (uint32_t)(now - sampled_at) <= PREFAB_UV_MAX_ADC_AGE_MS;
    uv_tick(&p->uv, now, fresh, sys_raw_mV);
    if (missed_deadline) {
        /* Otherwise repeated 11 ms gaps could reset persistence forever. */
        p->uv.ADC_fault = true;
        p->uv.shutdown_requested = true;
    }
    if (fresh && sys_raw_mV < PREFAB_UV_FAST_REQUEST_MV) {
        p->uv.warning = true;
        p->uv.shutdown_requested = true;
    }
#endif
    /* Warning is indication only. Motion is stopped when shutdown is requested,
     * so a brief warning does not permanently restrict ordinary light use. */
    if (p->uv.shutdown_requested) (void)pm_request_shutdown(power, now);
    pm_tick(power, now);
    return fresh && !p->uv.ADC_fault &&
        pm_get_outputs(power).motor_commands_permitted;
}
