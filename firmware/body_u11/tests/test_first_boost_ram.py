"""Exercise the exact RAM-only R22G first-boost image with a model of its peripherals.

The ADC samples and elapsed time are synthetic. Timer/GPIO/ADC checks verify the
commands produced by the target code; analog voltage, load and switching must be measured.
"""

import argparse
import struct
from pathlib import Path

from unicorn import (
    UC_ARCH_ARM,
    UC_HOOK_MEM_READ,
    UC_HOOK_MEM_WRITE,
    UC_MODE_MCLASS,
    UC_MODE_THUMB,
    Uc,
)
from unicorn.arm_const import UC_ARM_REG_PC, UC_ARM_REG_SP

SRAM = 0x20000000
BOX = 0x20001200
ARM_TIMER = 0x40000400
TIMER = 0x40002000
PULSE = 0x40014800
GPIO = 0x50000000
ADC = 0x40012400
RCC = 0x40021000
DEBUG = 0x40015800
BOOT, READY, ARMED, ACTIVE, DONE, FAULT, POST = range(7)
ARM, FIRE = 0x41524D31, 0x46495231


class Bench:
    def __init__(self, image, nonce=0x5A732B19):
        self.cpu = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
        m = self.cpu
        # Data is little-endian. No Flash mapping is supplied; any application Flash write faults.
        for base, length in [
            (SRAM, 0x2000),
            (0x1FFF7000, 0x1000),
            (0x40000000, 0x30000),
            (GPIO, 0x2000),
            (0xE000E000, 0x2000),
        ]:
            m.mem_map(base, length)
        assert len(image) < 0x1200
        m.mem_write(SRAM, image)
        self.nonce = nonce
        self.sp, self.entry = struct.unpack_from("<II", image)
        assert self.sp == SRAM + 6144 and self.entry & 1 and SRAM <= self.entry < SRAM + len(image)
        self.write(0x1FFF756A, 1500, 2)
        self.write(0x1FFF75A0, 16, 2)
        self.write(BOX + 80, nonce)
        self.write(DEBUG, 0x10016443)
        self.write(DEBUG + 8, 0xFFFFFFFF)
        self.write(DEBUG + 12, 0xFFFFFFFF)
        self.write(RCC, 0x500)
        self.write(GPIO + 0x10, 1 << 3)  # key released
        self.raw = {0: 1680, 1: 1335, 2: 10, 6: 1900, 10: 1364}
        self.now = 0
        self.wait = 4
        self.started = None
        self.edges = []
        self.live = False
        self.arm_start = None
        self.failure = None
        self.bursts = 0
        self.reset_requested = False
        self.empty_scan_gap = 0
        m.hook_add(UC_HOOK_MEM_READ, self.on_read, begin=0x40000000, end=GPIO + 0x1000)
        m.hook_add(UC_HOOK_MEM_WRITE, self.on_write, begin=0x40000000, end=GPIO + 0x1000)

        m.hook_add(UC_HOOK_MEM_WRITE, self.on_reset, begin=0xE000ED0C, end=0xE000ED0C)

    def on_reset(self, cpu, access, at, size, value, opaque):
        assert value >> 16 == 0x5FA and value & 4
        self.observe_pin()
        assert not self.live
        self.reset_requested = True
        cpu.emu_stop()

    def read(self, address, n=4):
        return int.from_bytes(self.cpu.mem_read(address, n), "little")

    def write(self, address, value, n=4):
        self.cpu.mem_write(address, value.to_bytes(n, "little"))

    def box(self, index):
        """Read the mailbox field at the documented 32-bit word index."""
        return self.read(BOX + 4 * index)

    def send(self, command, token=None):
        self.write(BOX + 6 * 4, self.box(4) if token is None else token)
        self.write(BOX + 5 * 4, command)

    def advance(self, us):
        self.now += us
        if self.started is not None:
            ticks = (self.now - self.started) * 48 // (self.read(PULSE + 0x28) + 1)
            if ticks > self.read(PULSE + 0x2C):
                self.started = None
                self.write(PULSE, self.read(PULSE) & ~1)
                self.write(PULSE + 0x24, 0)
            else:
                self.write(PULSE + 0x24, ticks)
        if (
            self.arm_start is not None
            and self.now - self.arm_start >= (self.read(ARM_TIMER + 0x2C) + 1) * 1000
        ):
            self.write(ARM_TIMER, self.read(ARM_TIMER) & ~1)
            self.write(ARM_TIMER + 0x10, self.read(ARM_TIMER + 0x10) | 1)
            self.arm_start = None
        self.observe_pin()

    def observe_pin(self):
        timer_count = self.read(PULSE + 0x24)
        active = (self.read(GPIO) >> 14 & 3) == 2 and (self.read(GPIO + 0x20) >> 28 & 15) == 5
        enabled = (self.read(PULSE + 0x44) & (1 << 15)) and self.read(PULSE + 0x20) & 1
        if active and enabled:
            assert self.read(PULSE + 0x18) >> 4 & 7 == 7, "EN pin must use PWM2"
            assert not self.read(PULSE + 0x20) & 2, "inverted TIM17 output"
            high = timer_count >= self.read(PULSE + 0x34)
        else:
            high = (self.read(GPIO) >> 14 & 3) == 1 and bool(self.read(GPIO + 0x14) & (1 << 7))
        if high != self.live:
            self.edges.append((self.now, high))
            self.live = high

    def on_read(self, cpu, access, at, size, value, opaque):
        if at == TIMER + 0x24:
            self.advance(self.wait)
            self.write(at, self.now & 0xFFFF)
        elif at == ADC:
            self.write(at, (1 << 13) | 5)
        elif at == ADC + 0x08:
            self.write(at, self.read(at) & ~((1 << 31) | (1 << 4) | (1 << 2)))
        elif at == ADC + 0x40:
            ch = self.read(ADC + 0x28)
            assert ch.bit_count() == 1, ch
            self.advance(5)
            channel = ch.bit_length() - 1
            if channel == 10 and self.empty_scan_gap:
                self.advance(self.empty_scan_gap)
            raw = self.adc_sample(channel)
            self.write(at, raw)
        elif at == GPIO + 0x10:
            self.observe_pin()
            val = (self.read(at) & ~((1 << 7) | (1 << 5))) | (self.read(GPIO + 0x14) & (1 << 5))
            self.write(at, val | (self.live << 7))

    def adc_sample(self, channel):
        raw = self.raw[channel]
        if self.live and channel == 1:
            return {"overvoltage": 1750, "saturated": 4095, "no_rise": raw}.get(self.failure, 1546)
        if self.live and self.failure == "reference" and channel == 10:
            return 0
        return raw

    def check_pulse_configuration(self):
        assert self.read(PULSE + 0x28) == 47
        assert self.read(GPIO) >> 10 & 3 == 1 and self.read(GPIO + 0x14) & (1 << 5), (
            "minimum command remains high"
        )
        assert self.read(PULSE + 0x2C) == 8999 and self.read(PULSE + 0x34) == 1000

    def on_write(self, cpu, access, at, size, value, opaque):
        if at == GPIO + 0x18:
            assert not value & ((1 << 7) | (1 << 4)), "no software assertion of BOOST_EN or system cut"
            odr = self.read(GPIO + 0x14)
            odr = (odr & ~(value >> 16)) | (value & 0xFFFF)
            self.write(GPIO + 0x14, odr)
        if at == PULSE and value & 1 and not self.read(PULSE) & 1:
            assert value & 8, "one-pulse mode"
            assert not self.read(RCC) & (7 << 11), "unexpected timer clock"
            assert not self.read(DEBUG + 12) & (1 << 18), "TIM17 stops if debugger halts the CPU"
            self.check_pulse_configuration()
            assert self.read(PULSE + 0x18) >> 4 & 7 == 7, "PWM2"
            self.started = self.now
            self.bursts += 1
        if at == PULSE and not value & 1:
            self.started = None

        if at == ARM_TIMER and value & 1 and not self.read(ARM_TIMER) & 1:
            assert (
                value & 8
                and self.read(ARM_TIMER + 0x28) == 47999
                and self.read(ARM_TIMER + 0x2C) in (9999, 19999)
            )
            assert not self.read(DEBUG + 8) & (1 << 1), "ARM expiry timer stops in debug"
            self.arm_start = self.now
        if at == ARM_TIMER and not value & 1:
            self.arm_start = None

    def start(self):
        self.cpu.reg_write(UC_ARM_REG_SP, self.sp)
        self.cpu.reg_write(UC_ARM_REG_PC, self.entry)

    def step(self, count=2000):
        self.cpu.emu_start(self.cpu.reg_read(UC_ARM_REG_PC) | 1, 0, count=count)
        self.observe_pin()

    def until(self, condition, label, max_steps=1800):
        for _ in range(max_steps):
            if condition():
                return
            self.step()
        raise AssertionError(
            (label, self.now, self.box(2), self.box(3), hex(self.cpu.reg_read(UC_ARM_REG_PC)))
        )

    def wait_state(self, state):
        self.until(lambda: self.box(2) == state, f"state {state}")


def exercise(image):
    def ready():
        hw = Bench(image)
        hw.start()
        hw.wait_state(READY)
        challenge = ((hw.nonce ^ ARM) * 2654435761) & 0xFFFFFFFF
        assert hw.box(0) == 0x52324254 and hw.box(1) == 1
        assert hw.box(20) == hw.nonce and hw.box(4) == (challenge or ARM)
        assert hw.bursts == 0 and not hw.live
        return hw

    def arm(hw):
        stale = hw.box(4)
        assert stale
        hw.send(ARM)
        hw.wait_state(ARMED)
        assert hw.box(4) and hw.box(4) != stale and hw.bursts == 0
        assert hw.read(ARM_TIMER + 0x2C) == 9999
        return stale

    def run_off(hw, end):
        hw.wait_state(end)
        assert not hw.live and hw.bursts == 1
        assert [e[1] for e in hw.edges] == [True, False], hw.edges
        assert 0 < hw.edges[1][0] - hw.edges[0][0] <= 8040
        hw.send(ARM)
        hw.step(20000)
        hw.send(FIRE)
        hw.step(20000)
        assert hw.box(2) == end and hw.bursts == 1 and not hw.live

    def require_timed_reset(hw):
        assert hw.read(ARM_TIMER + 0x2C) == 19999
        hw.advance(20_000_000)
        hw.step()
        assert hw.reset_requested and not hw.live

    blank = Bench(image, 0)
    blank.start()
    blank.wait_state(FAULT)
    assert blank.box(3) == 1 and not blank.bursts

    for channel, raw, expected in [(0, 1200, 3), (1, 1900, 4), (10, 1459, 5)]:
        hw = Bench(image)
        hw.raw[channel] = raw
        hw.start()
        hw.wait_state(FAULT)
        assert hw.box(3) == expected and not hw.bursts, (channel, hw.box(3))

    no_host = ready()
    # Make uncommanded, running READY age faster in model time. Each successive
    # sample is still within the 16-bit microsecond wrap interval.
    no_host.empty_scan_gap = 50_000
    no_host.until(lambda: no_host.box(2) == FAULT, "READY no-host expiry", max_steps=12000)
    assert no_host.box(3) == 12 and no_host.bursts == 0, (no_host.box(3), no_host.now, no_host.bursts)
    require_timed_reset(no_host)

    idle = ready()
    idle.step(100000)
    assert idle.box(2) == READY and not idle.edges
    idle.send(FIRE)
    idle.step(20000)
    assert not idle.edges and idle.bursts == 0 and idle.box(3) == 7

    stale = ready()
    old = arm(stale)
    stale.send(FIRE, old)
    stale.step(20000)
    assert not stale.edges and stale.bursts == 0 and stale.box(3) == 7

    expired = ready()
    arm(expired)
    expired.advance(10_000_100)
    expired.send(FIRE)
    expired.step(20000)
    assert expired.bursts == 0 and not expired.edges and expired.box(3) == 8

    for failure, expected in (
        (None, 0),
        ("overvoltage", 4),
        ("reference", 2),
        ("saturated", 2),
        ("no_rise", 9),
    ):
        hw = ready()
        hw.failure = failure
        arm(hw)
        hw.send(FIRE)
        run_off(hw, DONE if failure is None else FAULT)
        assert hw.box(3) == expected
        if failure == "overvoltage":
            assert hw.edges[1][0] - hw.edges[0][0] < 500
        if failure is None:
            assert 7990 <= hw.edges[1][0] - hw.edges[0][0] <= 8010
            assert 8050 <= hw.box(12) <= 8300 and hw.box(13) >= 2 and hw.box(14) < 7500
        require_timed_reset(hw)
        print("PASS", failure or "healthy", hw.edges, "fault", hw.box(3))

    halted = ready()
    arm(halted)
    halted.send(FIRE)
    halted.until(lambda: halted.live, "physical timer output high")
    # No target instruction can help with this turn-off.
    halted.advance(8200)
    assert not halted.live and halted.bursts == 1 and not halted.read(PULSE) & 1
    print("PASS hardware one-pulse output returned low with the emulated CPU paused")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("bin", type=Path)
    exercise(parser.parse_args().bin.read_bytes())
