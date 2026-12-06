#ifndef BODY_SENSOR_CANDIDATE_H
#define BODY_SENSOR_CANDIDATE_H
#include <stdint.h>
#define BODY_OK 0u
#define BODY_ERR_RANGE 1u
/* Portable proposal, NOT a C011 HAL or released MCU image. Main-context calls;
 * HAL must latch/transfer both IRQ timestamps atomically and bound I2C calls. */
#define BODY_ADDRESS 80u
#define BODY_LENGTH 64u
/* A new DRDY edge arrived before the stamped sample could be read. */
#define BODY_SAMPLE_REPLACED 1
typedef int (*body_read_fn)(void *,uint8_t,uint8_t,uint8_t *,uint16_t);
typedef int (*body_write_fn)(void *,uint8_t,uint8_t,uint8_t);
typedef struct {
    body_read_fn read; body_write_fn write; void *io;
    uint32_t boot,now,deadline,retry_ms,imu_seq,imu_at,adc_seq,adc_at;
    uint32_t acc_irq_at,gyr_irq_at;
    int16_t acc[3],gyr[3];
    uint16_t battery_mv,servo_mv;
    uint16_t current_adc,ntc_adc,vdda_mv;
    uint8_t phase,setting,fault,imu_valid,adc_valid,calibrated,acc_irq,gyr_irq;
} body_node;
void body_init(body_node *,uint32_t,uint32_t,body_read_fn,body_write_fn,void *);
void body_drdy(body_node *,uint8_t,uint32_t);
void body_tick(body_node *,uint32_t);
void body_adc(body_node *,uint16_t,uint16_t,uint32_t,uint8_t,uint32_t);
void body_snapshot(body_node *,uint8_t[BODY_LENGTH]);
uint8_t body_table(void *,uint16_t,uint16_t,uint8_t *);
uint16_t body_crc16(const uint8_t *,uint16_t);
#endif
