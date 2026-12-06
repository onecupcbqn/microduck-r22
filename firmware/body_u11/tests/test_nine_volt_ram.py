"""Exercise the actual 9 V SRAM executable using a synthetic power stage and timed peripherals.

This is a firmware regression, not a model of board-level switch/current protection.
"""
import argparse
import math
from pathlib import Path

from test_first_boost_ram import ARM, FIRE, DONE, FAULT, READY, ARMED, GPIO, PULSE, Bench

PWM = 0x40012C00
SERVO_MV_PER_COUNT = 3000 * 1500 / 1364 * (177 / 27) / 4095
MIN_PLATEAU_US = 2_000_000


class NineVolt(Bench):
    def __init__(self, image, condition="healthy"):
        super().__init__(image)
        self.condition = condition
        self.empty_scan_gap = 500  # faster simulated runs, still under firmware gap bound
        self.duty = 1.
        self.previous_adc_us = 0
        self.rail = self.raw[1] * SERVO_MV_PER_COUNT
        self.filtered = self.rail
        self.active_trace = []
        self.duty_trace = []
        self.peak_rail = 0.

    def check_pulse_configuration(self):
        assert self.read(PULSE + 0x28) == 4799
        assert self.read(PULSE + 0x2C) == 50009
        assert self.read(PULSE + 0x34) == 10
        assert self.read(GPIO) >> 10 & 3 == 1 and self.read(GPIO + 0x14) & (1 << 5)

    def check_command_configuration(self):
        assert self.read(GPIO) >> 10 & 3 == 2 and self.read(GPIO + 0x20) >> 20 & 15 == 5
        assert self.read(PWM + 0x2C) == 4799
        assert self.read(PWM + 0x28) == 0 and self.read(PWM) & 1
        assert self.read(PWM + 0x44) & (1 << 15) and self.read(PWM + 0x20) & 3 == 1
        assert self.read(PWM + 0x18) >> 4 & 7 == 6

    def on_write(self, cpu, access, at, size, value, opaque):
        super().on_write(cpu, access, at, size, value, opaque)
        if at == PWM + 0x34:
            assert 1920 <= value <= 4800, ("minimum duty", value)
            if value != 4800:
                self.check_command_configuration()
            self.duty = value / 4800
            self.duty_trace.append((self.now, value, self.live))

    def adc_sample(self, channel):
        if channel == 10 and self.live and self.condition == "reference":
            return 0
        if channel != 1:
            return self.raw[channel]
        dt = self.now - self.previous_adc_us
        self.previous_adc_us = self.now
        baseline = self.raw[1] * SERVO_MV_PER_COUNT
        want = baseline
        if self.live:
            want = 9721 - 1545 * self.duty
            if self.condition == "reversed":
                want = 8176 - 1545 * (1 - self.duty)
            elif self.condition == "ceiling":
                want = min(8750, want)
            elif self.condition == "no_rise":
                want = baseline
            elif self.condition == "overvoltage":
                want = 9650
            elif self.condition == "late_overvoltage" and self.now - self.edges[0][0] > 1_500_000:
                want = 9650
            elif self.condition == "feedback_low":
                want = 6000
        # Apply a first-order converter/command response and then the dominant
        # ADC divider RC. These are synthetic observations, not physical peaks.
        self.rail += (want - self.rail) * -math.expm1(-dt / 1400)
        self.filtered += (self.rail - self.filtered) * -math.expm1(-dt / 2390)
        if self.live:
            self.peak_rail = max(self.peak_rail, self.rail)
            self.active_trace.append((self.now, self.rail, self.filtered))
        return round(self.filtered / SERVO_MV_PER_COUNT)

    def ready(self):
        self.start()
        self.wait_state(READY)
        assert self.box(0) == 0x52325639 and self.box(1) == 2
        assert self.box(20) == self.nonce and self.box(4)
        assert not self.bursts and not self.live

    def fire(self):
        self.send(ARM)
        self.wait_state(ARMED)
        self.send(FIRE)

    def terminal(self):
        self.until(lambda: self.box(2) in (DONE, FAULT), "terminal", max_steps=40_000)
        assert not self.live and self.bursts == 1
        assert [edge[1] for edge in self.edges] == [True, False]
        elapsed = self.edges[1][0] - self.edges[0][0]
        # Edge resolution here is coarse (a complete ADC scan each step).
        assert 0 <= elapsed <= 5_001_000  # VREF can be invalid at the first observed high tick.
        self.send(ARM)
        self.step(10000)
        self.send(FIRE)
        self.step(10000)
        assert self.bursts == 1 and not self.live
        return elapsed


def exercise(image, scenarios):
    for case in scenarios:
        hw = NineVolt(image, case)
        hw.ready()
        if case == "early_fire":
            hw.send(FIRE)
            hw.wait_state(FAULT)
            assert hw.box(3) and not hw.bursts
            print("PASS early FIRE did not start the power stage", flush=True)
            continue
        hw.fire()
        if case == "halted":
            hw.until(lambda: hw.live, "scheduled rising edge")
            # No target instructions run from here to the hardware deadline.
            hw.advance(5_010_000)
            assert not hw.live and not hw.read(PULSE) & 1 and hw.bursts == 1
            print("PASS CPU paused, hardware deadline removed boost enable", flush=True)
            continue
        duration = hw.terminal()
        if case == "healthy":
            assert hw.box(2) == DONE and hw.box(3) == 0
            assert hw.box(22) * 1000 >= MIN_PLATEAU_US
            assert 8950 <= hw.box(23) <= 9050
            assert 8920 <= hw.box(24) <= hw.box(25) <= 9080
            assert hw.box(13) >= 10 and hw.box(12) < 9150 and hw.peak_rail < 9150
            changes = [(time, duty) for time, duty, live in hw.duty_trace if live]
            assert len(changes) >= 5 and min(duty for _, duty in changes) < 3000
            for (prev_us, prev_duty), (now_us, duty) in zip(changes, changes[1:]):
                if duty != prev_duty:
                    assert abs(duty - prev_duty) <= 32
                    assert now_us - prev_us >= 9000
            tail = [r for r in hw.active_trace if r[0] >= hw.edges[-1][0] - MIN_PLATEAU_US]
            assert tail and tail[-1][0] - tail[0][0] >= MIN_PLATEAU_US - 2500
            assert all(8950 <= rail <= 9050 for _, rail, _ in tail)
        else:
            faults = {"overvoltage": 13, "no_rise": 13, "reference": 2,
                      "late_overvoltage": 4, "feedback_low": 4, "ceiling": 14, "reversed": 14}
            assert hw.box(2) == FAULT and hw.box(3) == faults[case], (case, hw.box(3))
            if case in ("overvoltage", "no_rise", "reference", "feedback_low"):
                assert duration < 200_000, (case, duration)
            if case == "ceiling":
                assert hw.box(22) < MIN_PLATEAU_US / 1000
            if case == "late_overvoltage":
                assert 1_500_000 < duration < 1_540_000
        print(f"PASS {case}: {duration/1000:g} ms enabled; fault {hw.box(3)}, "
              f"held {hw.box(22)} ms; last {hw.box(23)} mV", flush=True)


CASES = ["healthy", "overvoltage", "late_overvoltage", "reversed", "ceiling", "no_rise",
         "reference", "feedback_low", "halted", "early_fire"]
if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("bin", type=Path)
    parser.add_argument("--case", choices=CASES)
    args = parser.parse_args()
    exercise(args.bin.read_bytes(), [args.case] if args.case else CASES)
