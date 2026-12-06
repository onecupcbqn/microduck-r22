#ifndef MICRODUCK_FIRMWARE_CONFIG_H
#define MICRODUCK_FIRMWARE_CONFIG_H
#include <stdint.h>
#include "voltage_control.h"
enum { QUAL_BAT_ADC=1,QUAL_SERVO_ADC=2,QUAL_PWM=4,QUAL_STOP=8,QUAL_KERNEL=16,MODE_ACK_TIMER=32 };
typedef struct {
    uint32_t magic,version,flags;
    vc_config voltage;
    uint32_t initial_mv,bat_gain_ppm,servo_gain_ppm;
    int16_t bat_offset,servo_offset;
    uint16_t stop_reply_us;
    uint8_t ids[15];
} firmware_config;
extern const firmware_config target_config;
extern const
#ifndef BODY_LIFECYCLE
volatile
#endif
uint32_t target_qualifications;
#endif
