#ifndef R22_PREFAB_UV_H
#define R22_PREFAB_UV_H

#include "uv_shutdown.h"
#include "power_control.h"
#include "shutdown_bus.h"

/* Conservative 2S NP-F750 prototype settings, measured at SYS_RAW/BAT_ADC.
 * Threshold comparisons are strictly '<', as in the existing UV core.
 * These settings do not infer SOC or guarantee 120 s of battery/BMS reserve.
 */
enum {
    PREFAB_UV_WARNING_MV = 7200,
    PREFAB_UV_SHUTDOWN_MV = 7000,
    PREFAB_UV_FAST_REQUEST_MV = 6500,
    PREFAB_UV_WARNING_MS = 100,
    PREFAB_UV_SHUTDOWN_MS = 200,
    PREFAB_UV_INVALID_MS = 50,
    PREFAB_UV_TARGET_TICK_MS = 5,
    PREFAB_UV_MAX_GAP_MS = 10,
    PREFAB_UV_MAX_ADC_AGE_MS = 5,
    PREFAB_UV_ADC_ERROR_MV = 100,
    PREFAB_UV_REQUEST_DISPATCH_MS = 20,
    PREFAB_UV_NORMAL_FALL_MV_PER_S = 1000,
    /* Rounded existing 82k/10k/1uF corner; not a new hardware threshold. */
    PREFAB_UV_HARD_KILL_CORNER_MV = 5850,
    PREFAB_SHUTDOWN_DELAY_MS = 120000,
    /* Crossing -> first sample -> persistence -> next tick -> dispatch. */
    PREFAB_UV_REQUEST_BOUND_MS = PREFAB_UV_MAX_ADC_AGE_MS +
        2 * PREFAB_UV_MAX_GAP_MS + PREFAB_UV_SHUTDOWN_MS +
        PREFAB_UV_REQUEST_DISPATCH_MS,
    PREFAB_UV_REQUEST_MIN_MV = PREFAB_UV_SHUTDOWN_MV -
        PREFAB_UV_ADC_ERROR_MV - 1 -
        (PREFAB_UV_NORMAL_FALL_MV_PER_S * PREFAB_UV_REQUEST_BOUND_MS + 999) / 1000
};

typedef struct {
    uv_context uv;
    bool initialized;
} prefab_uv_context;

/* Pre-boot configs: no GPIO SAFE line and no qualified Linux FINAL yet. */
pm_config prefab_power_config(void);
sd_config prefab_shutdown_bus_config(void);

/* Call after pm_init and before pm_host_booted, once per real power-up.
 * adc_qualified means the actual divider, VREFINT, ADC settling, temperature,
 * calibration and noise INCLUDING quantization meet +/-100 mV at SYS_RAW.
 * The acquisition/filtering pipeline must also meet the 5 ms age bound.
 * On failure, do not boot/admit motion or use this context. Never use init to
 * cancel an active shutdown. This call explicitly enables ACK + 120 s CUT.
 */
bool prefab_uv_init(prefab_uv_context *p, pm_context *power,
                    uint32_t now, bool adc_qualified);

/* Returns servo-command permission. Apply false as a stop/torque-disable
 * command BEFORE dispatching power.shutdown_request_pending to the head.
 * The7.2V warning is indication only; it does not inhibit normal motion.
 * It does not open a motor supply switch or prove physical load shedding.
 * Keep the existing common regulator/voltage sequencer powered for the head.
 * Run from init onward, target 5 ms, maximum 10 ms between calls (including
 * the first call); sampled_at is the real ADC acquisition timestamp, never
 * a refreshed timestamp for cached data. Stale data is invalid, not low V.
 * A >10 ms scheduling gap requests shutdown on the first resumed call;
 * software cannot act while the MCU/scheduler itself is stalled.
 */
bool prefab_uv_tick(prefab_uv_context *p, pm_context *power,
                    uint32_t now, bool adc_valid, uint32_t sampled_at,
                    uint16_t sys_raw_mV);

/* Use unchanged sd_receive_for_power for validated current-session head ACKs;
 * never start the countdown from a raw UART byte or pm_shutdown_ack alone.
 * The dispatcher must deliver/mark the request within 20 ms of it becoming
 * pending for the normal-fall bound above. This is an MCU adapter obligation,
 * not a claimed implementation of physical UART or head shutdown here.
 */
#endif
