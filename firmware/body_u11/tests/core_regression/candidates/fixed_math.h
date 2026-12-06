#ifndef MICRODUCK_FIXED_MATH_H
#define MICRODUCK_FIXED_MATH_H
#include <stdint.h>
#include <stdbool.h>
/* Exact unsigned (value*multiplier + optional divisor/2)/divisor.
 * Callers guarantee divisor<=UINT32_MAX/3 and final result<=UINT32_MAX.
 * The 16-bit multiplier is processed by quotient/remainder recurrence;
 * remainder*2 + value%divisor < 3*divisor, so no 64-bit arithmetic is needed.
 */
uint32_t fixed_muldiv16(uint32_t value,uint16_t multiplier,uint32_t divisor,bool nearest);
#endif
