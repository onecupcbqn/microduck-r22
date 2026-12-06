#ifndef DUCK_POWER_CONTROL_H
#define DUCK_POWER_CONTROL_H
#include <stdbool.h>
#include <stdint.h>

/* Portable policy core. No GPIO/UART/STM32 HAL binding is supplied here.
 * Default completion_path_qualified=false prevents confirmed CUT. The explicit
 * prototype timer can separately permit an unconfirmed PM_TIMED_CUT.
 * Qualified input must come from the actual kernel final-poweroff path.
 */
typedef enum {
    PM_STARTING, PM_RUNNING, PM_PAUSED, PM_SHUTDOWN_WAIT,
    PM_SHUTDOWN_OVERDUE, PM_POWER_CUT, PM_EMERGENCY_CUT, PM_TIMED_CUT
} pm_state;
typedef struct {
    bool completion_path_qualified;
    uint32_t completion_debounce_ms;
    uint32_t max_sample_gap_ms;
    uint32_t shutdown_warning_ms;
} pm_config;
typedef struct {
    pm_state state;
    pm_config cfg;
    uint32_t session, requested_at, last_sample_at, level_since, low_since;
    bool request_sent, ack_received, low_seen, low_tracking, high_tracking, sample_seen;
    uint32_t prototype_delay_ms, prototype_ack_at;
    bool prototype_timer_armed;
} pm_context;
typedef struct {
    bool main_power_kill;
    bool host_power_required;
    bool motor_commands_permitted;
    bool shutdown_request_pending;
    bool shutdown_overdue;
    uint32_t shutdown_session;
} pm_outputs;

bool pm_init(pm_context *p, pm_config cfg);
void pm_host_booted(pm_context *p);
void pm_toggle_pause(pm_context *p);
uint32_t pm_request_shutdown(pm_context *p, uint32_t now);
bool pm_mark_request_sent(pm_context *p, uint32_t session);
bool pm_shutdown_ack(pm_context *p, uint32_t session);
/* Opt in before boot. Zero/default configuration retains the strict policy. */
bool pm_enable_prototype_timer(pm_context *p, uint32_t delay_ms);
/* Current head's validated shutdown-execution ACK. Retries do not restart it. */
bool pm_shutdown_ack_at(pm_context *p, uint32_t session, uint32_t now);
void pm_tick(pm_context *p, uint32_t now);
void pm_sample_completion(pm_context *p, uint32_t now, bool asserted);
/* A failed/stale GPIO or I2C read must reset qualification. Never reuse the
 * previous level with a new timestamp. The legacy wrapper above is for a
 * fresh, valid sample only. */
void pm_sample_completion_checked(pm_context *p, uint32_t now,
                                  bool sample_valid, bool asserted);
/* For a separately verified kernel-final bus decoder, after its RX age,
 * session, checksum, producer qualification and TX-turnaround guard checks.
 * This is not a UART ACK handler. */
bool pm_confirm_final_frame(pm_context *p, uint32_t session);
void pm_emergency_cut(pm_context *p);
pm_outputs pm_get_outputs(const pm_context *p);
#endif
