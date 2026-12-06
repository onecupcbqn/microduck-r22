#ifndef DUCK_BUTTON_CONTROL_H
#define DUCK_BUTTON_CONTROL_H
#include <stdbool.h>
#include <stdint.h>
/* Input is normalized KEY_IRQ_N from LTC2954, not raw PB. */
typedef enum { KEY_NONE, KEY_SHORT, KEY_LONG, KEY_FORCE } key_event;
typedef enum { KEY_WAIT_RELEASE, KEY_READY, KEY_PRESSED, KEY_RELEASING } key_state;
typedef struct {
    uint32_t long_ms, minimum_press_ms, release_ms, startup_release_ms, max_gap_ms;
} key_config;
typedef struct {
    key_config cfg;
    key_state state;
    uint32_t last_ms, press_since, release_since, press_duration;
    bool force_blocked;
    bool initialized, sample_seen, release_tracking, long_fired;
} key_context;
bool key_init(key_context *k, key_config cfg);
key_event key_sample(key_context *k, uint32_t now_ms, bool valid, bool pressed);
#endif
