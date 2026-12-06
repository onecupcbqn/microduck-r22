#ifndef DUCK_COMPLETION_PATTERN_H
#define DUCK_COMPLETION_PATTERN_H
#include <stdbool.h>
#include <stdint.h>

/* Candidate receiver for the Linux gpio-poweroff 100ms active /100ms
 * inactive /active sequence. Electrical line and actual kernel are NOT
 * qualified by this parser. Reset on every new shutdown session. */
typedef enum { CP_LOW, CP_FIRST_HIGH, CP_SEPARATOR, CP_FINAL_HIGH, CP_DONE } cp_state;
typedef struct {
    cp_state state;
    uint32_t since, last;
    bool seen, tracking_low, low_ready;
} cp_context;
void cp_reset(cp_context *p);
bool cp_sample(cp_context *p, uint32_t now, bool valid, bool asserted);
#endif
