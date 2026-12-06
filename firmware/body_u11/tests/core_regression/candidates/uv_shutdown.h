#ifndef DUCK_UV_SHUTDOWN_H
#define DUCK_UV_SHUTDOWN_H
#include <stdbool.h>
#include <stdint.h>
typedef struct {
    uint16_t warning_mV,shutdown_mV;
    uint32_t warning_ms,shutdown_ms,maximum_gap_ms,invalid_ms;
    bool ADC_qualified;
} uv_config;
typedef struct {
    uv_config cfg;
    uint32_t last,warning_since,shutdown_since,invalid_since;
    bool seen,warning_tracking,shutdown_tracking,invalid_tracking;
    bool warning,shutdown_requested,ADC_fault;
} uv_context;
/* Requests graceful shutdown and servo load shedding only. No KILL output. */
bool uv_init(uv_context *p,uv_config cfg);
void uv_tick(uv_context *p,uint32_t now,bool ADC_valid,uint16_t battery_mV);
#endif
