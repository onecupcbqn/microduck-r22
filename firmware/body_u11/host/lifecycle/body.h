#pragma once
#include "transport.h"
#include <stdbool.h>
struct ticket { uint32_t boot,session; uint8_t token[16]; };
struct state {
    uint32_t boot, session, event, adc_seq,clicks;
    uint8_t mode, flags, roster, stop_status, reason, token[16];
    uint16_t attempted, acked, battery_mv, servo_mv;
    unsigned requested_mv,saved_mv,voltage_seq,voltage_flags,qualifiers;
    uint32_t imu_seq,imu_at,imu_age_ms,adc_age_ms;
    int16_t acc[3],gyr[3];
    uint16_t current_adc,ntc_adc,vdda_mv;
    bool sample, adc_fresh, calibrated,voltage_status,imu_fresh;
};
bool get_state(struct bus *, uint16_t seq,uint32_t boot,uint32_t seen,struct state *);
bool send_ready(struct bus *,uint16_t seq,const struct ticket *);
bool send_shutdown(struct bus *,uint16_t seq,const struct ticket *,bool final);
bool send_voltage(struct bus *,uint16_t seq,uint32_t boot,unsigned mv);
bool sync_action(struct bus *,uint16_t seq,uint32_t boot,uint32_t clicks,bool paused);
bool maintenance(struct bus *,uint16_t seq,uint32_t boot);
bool identify(struct bus *,unsigned id);
int native(struct bus *,unsigned id,unsigned position,unsigned ticks,bool read);
