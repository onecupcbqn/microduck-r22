"""Verify the bytes and run from the release vector table with fixture clocks, ADC and button.

No analog regulator, Linux host, real Flash timing or mechanical button is simulated.
Requires python3-unicorn and arm-none-eabi-nm. Pass the ELF produced by build_lifecycle.py.
"""
import argparse
import json
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

from unicorn import Uc, UC_ARCH_ARM, UC_HOOK_MEM_READ, UC_HOOK_MEM_WRITE, UC_MODE_MCLASS, UC_MODE_THUMB
from unicorn.arm_const import UC_ARM_REG_SP

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "commissioning"))
from first_epoch import first_header
from hostwire import encode, voltage_request

FLASH = 0x08000000
JOURNAL = FLASH + 0x3000
GPIO_BSRR = 0x50000018
UART = 0x40013800
ADC = 0x40012400
TIMER = 0x40000400
WATCHDOG = 0x40003000


def image_bytes(elf):
    data = elf.with_suffix(".bin").read_bytes()
    image = {}
    base = 0
    eof = False
    for line in elf.with_suffix(".hex").read_text().splitlines():
        assert line.startswith(":") and not eof
        record = bytes.fromhex(line[1:])
        n, off, kind = struct.unpack_from(">BHB", record)
        assert len(record) == n + 5 and sum(record) % 256 == 0
        payload = record[4:-1]
        if kind == 0:
            for i, byte in enumerate(payload):
                addr = base + off + i
                assert FLASH <= addr < JOURNAL and addr not in image
                image[addr] = byte
        elif kind in (2, 4):
            assert n == 2
            base = int.from_bytes(payload, "big") << (4 if kind == 2 else 16)
        elif kind == 1:
            assert n == 0
            eof = True
        else:
            assert kind in (3, 5) and n == 4
    assert eof and len(data) == len(image)
    assert bytes(image[FLASH+i] for i in range(len(data))) == data
    sp, pc = struct.unpack_from("<II", data)
    assert sp == 0x20001800 and pc & 1 and pc-1 in image
    return data


def voltage_request_offset():
    with tempfile.TemporaryDirectory() as d:
        obj = Path(d) / "member.o"
        subprocess.run(["arm-none-eabi-gcc", "-mthumb", "-mcpu=cortex-m0plus", "-fshort-enums",
                        "-I"+str(ROOT/"core"), "-x", "c", "-", "-c", "-o", obj], check=True,
                       input='#include "voltage_control.h"\n#include <stddef.h>\nchar member[offsetof(vc_context, requested_mV) + 1];', text=True)
        symbol = subprocess.check_output(["arm-none-eabi-nm", "-S", str(obj)], text=True)
        return int(next(line.split()[1] for line in symbol.splitlines() if line.endswith(" member")), 16)-1


def cold_start(elf, provisioned, hold_ms, flash_kib=16, cycle=None):
    data = image_bytes(elf)
    symbols = subprocess.check_output(["arm-none-eabi-nm", "-n", str(elf)], text=True)
    sym = {s[2]: int(s[0], 16) for line in symbols.splitlines() if len(s := line.split()) == 3}
    m = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
    for base, size in [(FLASH, 0x4000), (0x1fff7000, 4096), (0x20000000, 8192),
                       (0x40000000, 0x30000), (0x50000000, 0x2000), (0xe000e000, 0x2000)]:
        m.mem_map(base, size)

    def write(at, value, size=4):
        m.mem_write(at, value.to_bytes(size, "little"))

    def read(at, size=4):
        return int.from_bytes(m.mem_read(at, size), "little")

    pages = b"\xff" * 4096
    if provisioned:
        pages = first_header(pages) + pages[16:]
    if cycle is not None and cycle.get("pages"):
        pages = cycle["pages"]
    m.mem_write(0x20001000, b"\xa5" * 2048)
    m.mem_write(FLASH, data + b"\xff" * (12288-len(data)) + pages)
    write(0x1fff75a0, flash_kib, 2)
    write(0x1fff756a, 1638, 2)
    write(0x40021000, 0x500)
    # I2C fails in this fixture. A sensor NACK must not prevent an emergency power cut.
    write(0x40005418, 1 << 15)
    ms = micro = scan = 0
    key_down = 200
    uart_enabled = False
    cut = None
    last_boost_action = None
    flash_writes = []
    faults = []
    requested = saved = None
    boost_ever_enabled = False

    def queue_frame(frame):
        # Feed the byte/time FIFO that the USART interrupt publishes to the parser.
        head = read(sym["rx_head"], 2)
        for byte in frame:
            pos = head & 255
            write(sym["rx_bytes"]+pos, byte, 1)
            write(sym["rx_times"]+pos*4, micro)
            head += 1
        write(sym["rx_head"], head, 2)

    def on_read(uc, access, at, size, value, user):
        nonlocal micro
        if at == TIMER + 0x24:
            micro += 1
            if not micro & 65535:
                write(TIMER + 0x10, read(TIMER + 0x10) | 1)
            write(at, micro & 65535)
        elif at == ADC + 8:
            write(at, read(at) & ~(1 << 31))
        elif at == ADC:
            write(at, (1 << 13) | 5)
        elif at == ADC + 0x40:
            servo_raw = 1630 if cycle is not None else 1490
            if cycle and cycle["phase"] == "fault" and 3000 <= ms < 3200:
                servo_raw = 4095
            write(at, (1610, servo_raw, 248, 2048, 1490)[(scan - 1) % 5])
        elif at == 0x40022010:
            write(at, 0)
        elif at == 0x50000010:
            write(at, 0 if key_down <= ms < key_down + hold_ms else 8)

    def on_write(uc, access, at, size, value, user):
        nonlocal ms, micro, scan, uart_enabled, cut, last_boost_action, boost_ever_enabled
        if at == WATCHDOG and value == 0xaaaa:
            ms += 5
            micro = ms * 1000
            write(sym["ticks_ms"], ms)
            write(sym["us_high"], micro & ~0xffff)
            write(TIMER + 0x10, read(TIMER + 0x10) & ~1)
            if cycle is not None and cycle["phase"] == "program":
                if ms == 150:
                    queue_frame(voltage_request(1, 8650, 5))
                elif ms == 6000:
                    queue_frame(encode(9, 6, struct.pack("<I", 1)))
            if ms >= 6600:
                uc.emu_stop()
        elif at == 0x40022008 and value == 0xcdef89ab:  # unlock KEYR sequence
            write(0x40022014, 0)
        elif at == GPIO_BSRR:
            if value & (1 << 7):
                boost_ever_enabled = True
                last_boost_action = True
            if value & (1 << 23):
                last_boost_action = False
            if value & (1 << 4):
                cut = ms
                uc.emu_stop()
        elif at == UART and value & 1:
            uart_enabled = True
        elif JOURNAL <= at < JOURNAL+4096:
            flash_writes.append(at)
        elif at == ADC + 0x28:
            scan += 1
            if not provisioned and scan >= 10:
                uc.emu_stop()
        elif at == sym["board_diag"] and value:
            faults.append((ms, micro, value, read(TIMER + 0x10)))
            if value == 1:
                uc.emu_stop()

    m.hook_add(UC_HOOK_MEM_READ, on_read, begin=0x40000000, end=0x50002000)
    m.hook_add(UC_HOOK_MEM_WRITE, on_write)
    stack, start = struct.unpack_from("<II", data)
    m.reg_write(UC_ARM_REG_SP, stack)
    m.emu_start(start, 0, count=7000000)
    fault = read(sym["board_diag"])
    if flash_kib != 16 or not provisioned:
        assert fault and not uart_enabled and not flash_writes and cut is None, (fault, uart_enabled)
        assert not boost_ever_enabled
        assert m.mem_read(JOURNAL, 4096) == pages
    else:
        fault_test = cycle and cycle["phase"] == "fault"
        assert uart_enabled and fault == (0x400 if fault_test else 0) and scan, (ms, fault, scan, faults)
        if fault_test:
            assert boost_ever_enabled and last_boost_action is False
            assert flash_writes == [JOURNAL+16, JOURNAL+20]
        elif cycle is not None:
            state = cycle["phase"]
            expected = (16, 20, 24, 28) if state == "program" else (32, 36)
            assert flash_writes == [JOURNAL+i for i in expected], (flash_writes, fault, state, read(sym["saved_mv"],2))
            saved = read(sym["saved_mv"], 2)
            requested = read(sym["voltage"] + voltage_request_offset())
            assert saved == requested == 8650, (saved, requested)
            cycle["pages"] = bytes(m.mem_read(JOURNAL, 4096))
        else:
            assert flash_writes == [JOURNAL+16, JOURNAL+20], flash_writes
        if hold_ms >= 6000:
            assert cut is not None and 6000 <= cut-key_down <= 6010, (cut, ms, fault)
            assert last_boost_action is False
        else:
            assert ms >= 6600 and cut is None, (ms, cut)
        # The delivered commissioning profile never enables boost.
        if read(sym["target_qualifications"]) == 0:
            assert not boost_ever_enabled
    sampled_stack = bytes(m.mem_read(0x20001000, 2048))
    high_water = len(sampled_stack.lstrip(b"\xa5"))
    assert high_water < 2048
    return dict(provisioned=provisioned, flash_kib=flash_kib, hold_ms=hold_ms,
                observed_fixture_stack_bytes=high_water, case=cycle["phase"] if cycle else "button",
                stored_mv=saved, controller_requested_mv=requested,
                fault=fault, last_ms=ms, kill_ms=cut, uart=uart_enabled,
                journal_word_writes=len(flash_writes), boost_ever_enabled=boost_ever_enabled)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    args = parser.parse_args()
    print(json.dumps([cold_start(args.elf, False, 0, 32), cold_start(args.elf, False, 0),
                      cold_start(args.elf, True, 2100), cold_start(args.elf, True, 7000)], indent=2))
