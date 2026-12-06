#include "body_sensor.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    uint8_t regs[2][128], bad_config;
    int acc_result, gyro_result;
} sensor_bus;

static int write_reg(void *ctx, uint8_t addr, uint8_t reg, uint8_t value) {
    sensor_bus *b = ctx;
    b->regs[addr == 0x68][reg] = value;
    return 0;
}

static int read_reg(void *ctx, uint8_t addr, uint8_t reg, uint8_t *out, uint16_t len) {
    sensor_bus *b = ctx;
    if (len == 6) {
        int rc = addr == 0x19 ? b->acc_result : b->gyro_result;
        if (rc) return rc;
    }
    memcpy(out, b->regs[addr == 0x68] + reg, len);
    if (addr == 0x68 && reg == 0x10) *out = (*out | 0x80) ^ b->bad_config;
    return 0;
}

static uint32_t configure(body_node *n, sensor_bus *b, uint32_t start) {
    b->regs[0][0] = 0x1e;
    b->regs[1][0] = 0x0f;
    body_init(n, 1, start, read_reg, write_reg, b);
    for (unsigned i = 0; i < 100; ++i) {
        body_tick(n, start + i);
        if (n->phase == 3 || n->fault == 4) return start + i;
    }
    assert(0 && "configuration did not finish");
    return 0;
}

int main(void) {
    body_node n;
    sensor_bus b = {0};
    b.bad_config = 1;
    configure(&n, &b, 0);
    assert(n.fault == 4);
    b.bad_config = 0;
    uint32_t t = configure(&n, &b, UINT32_MAX - 65);
    assert(n.phase == 3 && b.regs[0][0x40] == 0x8a && b.regs[1][0x10] == 5);
    body_tick(&n, t + 51);
    assert(!n.imu_valid && n.fault == 7 && n.imu_seq == 0);
    t += 52;
    body_drdy(&n, 3, t);
    body_tick(&n, t);
    assert(n.imu_seq == 1 && n.imu_at == t);

    body_drdy(&n, 1, t + 6);
    body_drdy(&n, 2, t + 10);
    body_tick(&n, t + 10);
    assert(n.imu_valid && n.imu_seq == 1 && n.imu_at == t && !n.acc_irq && n.gyr_irq);
    body_drdy(&n, 1, t + 11);
    body_tick(&n, t + 11);
    assert(n.fault == 0 && n.imu_seq == 2 && n.imu_at == t + 10);

    body_drdy(&n, 3, t + 20);
    b.acc_result = BODY_SAMPLE_REPLACED;
    body_tick(&n, t + 20);
    assert(n.imu_seq == 2 && !n.acc_irq && n.gyr_irq);
    b.acc_result = 0;
    body_drdy(&n, 1, t + 21);
    b.gyro_result = BODY_SAMPLE_REPLACED;
    body_tick(&n, t + 21);
    assert(n.imu_seq == 2 && n.acc_irq && !n.gyr_irq);
    b.gyro_result = 0;

    for (unsigned i = 30; i <= 80; i += 10) {
        body_drdy(&n, 1, t + i - 5);
        body_drdy(&n, 2, t + i);
        body_tick(&n, t + i);
    }
    assert(!n.imu_valid && n.fault == 6 && n.imu_seq == 2 && n.imu_at == t + 10);
    body_drdy(&n, 3, t + 81);
    body_tick(&n, t + 81);
    assert(n.imu_valid && !n.fault && n.imu_seq == 3);
    body_tick(&n, t + 132);
    assert(!n.imu_valid && n.fault == 7 && n.imu_seq == 3);
    body_drdy(&n, 3, t + 133);
    b.gyro_result = -1;
    body_tick(&n, t + 133);
    assert(n.fault == 5 && !n.imu_valid && n.imu_seq == 3);

    /* Independently drifting clocks, millisecond IRQ stamps, including wrap. */
    b.gyro_result = 0;
    t = configure(&n, &b, UINT32_MAX - 100);
    uint32_t next_acc = 1200, next_gyro = 300;
    for (uint32_t us = 0; us <= 1000000; us += 100) {
        if (us >= next_acc) {
            body_drdy(&n, 1, t + us / 1000);
            next_acc += 2491;
        }
        if (us >= next_gyro) {
            body_drdy(&n, 2, t + us / 1000);
            next_gyro += 10047;
        }
        body_tick(&n, t + us / 1000);
        assert(n.fault != 6 && n.fault != 7);
    }
    assert(n.imu_valid && n.imu_seq == 100);
    puts("PASS register readback, sample pairing, DRDY replacement, timeout, bus error and clock wrap");
}
