#ifndef MICRODUCK_ALIGNED_FIELDS_H
#define MICRODUCK_ALIGNED_FIELDS_H
#include <stdint.h>
#include <string.h>
/* Aligned sensor/lease packet scratch and the RX parser's 4-byte aligned
 * payload. Only use at offsets aligned to the respective field width. */
#if __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error R22G telemetry encoding requires a little-endian target
#endif
static inline void put16(uint8_t *p,uint16_t value){memcpy(__builtin_assume_aligned(p,2),&value,2);}
static inline void put32(uint8_t *p,uint32_t value){memcpy(__builtin_assume_aligned(p,4),&value,4);}
static inline uint32_t get_aligned32(const uint8_t *p){
    uint32_t value;memcpy(&value,__builtin_assume_aligned(p,4),4);return value;
}
#endif
