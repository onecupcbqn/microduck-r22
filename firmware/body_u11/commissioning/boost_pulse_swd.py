"""Run a RAM-only boost bench image on the identified R22G using Windows ST-LINK."""
import argparse
import ctypes as C
import hashlib
import json
import secrets
import struct
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "host" / "pose_viewer"))
from probe import Library, ReadBuffers

SERIAL = b"00370058300000164E534857"
UID = "720054001950455547383020"
APPLICATION_HASH = "0b2a65f80e00e7f055438886cc042bcbcb49b749c8b32c9f134d3f403b234698"
FLASH = 0x08000000
RAM = 0x20000000
MAIL = RAM + 0x1200
VTOR = 0xE000ED08
DHCSR = 0xE000EDF0
GPIOA_IDR = 0x50000010
MAGIC = 0x52324254
NINE_VOLT_MAGIC = 0x52325639
FIELDS = ("magic version state fault challenge command token samples sys_mv servo_mv vdda_mv "
          "baseline_mv active_peak_mv active_samples post_mv current_adc ntc_adc active_min_mv "
          "pre_samples elapsed_us launch_nonce").split()
NINE_VOLT_FIELDS = FIELDS + ("duty_high_ticks continuous_in_band_ms final_active_mv "
                             "plateau_min_mv plateau_max_mv").split()


def check(result):
    if result != 0:
        raise RuntimeError("ST-LINK transfer failed (%s)" % result)


class Connection:
    def __init__(self, library, handle, nine_volt=False):
        self.h = handle
        self.lib = library
        self.magic = NINE_VOLT_MAGIC if nine_volt else MAGIC
        self.version = 2 if nine_volt else 1
        self.fields = NINE_VOLT_FIELDS if nine_volt else FIELDS
        def bind(name, *args):
            return library.bind("stlink_" + name, C.c_int, C.c_void_p, *args)
        self.write_word = bind("write_debug32", C.c_uint32, C.c_uint32)
        self.write_memory = bind("write_mem32", C.c_uint32, C.c_uint16)
        self.register = bind("write_reg", C.c_uint32, C.c_int)
        self.reset = bind("reset", C.c_int)
        self.run = bind("run", C.c_int)
        self.buffer = handle + ReadBuffers.q_buf.offset

    def word(self, address):
        value = C.c_uint32()
        check(self.lib.read(self.h, address, C.byref(value)))
        return value.value

    def bytes(self, base, length):
        out = bytearray()
        for offset in range(0, length, 128):
            n = min(128, length - offset)
            check(self.lib.read_memory(self.h, base + offset, n))
            out.extend(C.string_at(self.buffer, n))
        return bytes(out)

    def identify(self, original=None):
        uid = struct.pack("<III", *(self.word(0x1FFF7550 + i) for i in (0, 4, 8)))
        if (uid.hex() != UID or self.word(0x40015800) & 0xFFF != 0x443
                or self.word(0x1FFF75A0) & 0xFFFF != 16):
            raise RuntimeError("unexpected target identity")
        if original is None:
            if not self.matches(FLASH, 11264, APPLICATION_HASH):
                raise RuntimeError("original commissioning application did not match")
        else:
            if len(original) != 11264 or hashlib.sha256(original).hexdigest() != APPLICATION_HASH:
                raise RuntimeError("local reference application did not match")
            self.verify_bytes(FLASH, original)

    def verify_bytes(self, address, expected):
        for i in range(0, len(expected), 128):
            chunk = expected[i:i+128]
            for _ in range(5):
                if self.bytes(address+i, len(chunk)) == chunk:
                    break
            else:
                for j in range(0, len(chunk), 4):
                    value = struct.unpack_from("<I", chunk, j)[0]
                    if not any(self.word(address+i+j) == value for _ in range(3)):
                        raise RuntimeError("immutable readback differs at 0x%08x" % (address+i+j))

    def matches(self, address, length, digest):
        # Older probe firmware occasionally repeats the first word of a block.
        # Repeat immutable reads only. A control write may already have reached the MCU.
        for _ in range(2):
            try:
                if hashlib.sha256(self.bytes(address, length)).hexdigest() == digest:
                    return True
            except RuntimeError:
                continue
        words = (self.word(address + i) for i in range(0, length, 4))
        actual = b"".join(struct.pack("<I", word) for word in words)
        return hashlib.sha256(actual[:length]).hexdigest() == digest

    def state(self):
        data = {key: self.word(MAIL + i * 4) for i, key in enumerate(self.fields)}
        if data["magic"] != self.magic or data["version"] != self.version or self.word(VTOR) != RAM:
            raise RuntimeError("bench mailbox or vector table is not active")
        return data

    def release_vector_catch(self):
        # stlink_reset(3) arms debug vector catch; permit subsequent watchdog/reset
        # and hard fault handling to run with the USB probe left attached.
        demcr = 0xE000EDFC
        mask = (1 << 10) | (1 << 8) | 1
        value = self.word(demcr)
        if value & mask:
            check(self.write_word(self.h, demcr, value & ~mask))
            if self.word(demcr) & mask:
                raise RuntimeError("debug vector catch remains set")

    def restore(self):
        check(self.reset(self.h, 2))
        self.release_vector_catch()
        check(self.run(self.h, 0))
        deadline = time.monotonic() + 3
        last = None
        while time.monotonic() < deadline:
            time.sleep(.1)
            seq = self.word(0x20000684)
            if (last is not None and seq > last and self.word(VTOR) == FLASH
                    and self.word(GPIOA_IDR) & (1 << 7) == 0):
                return
            last = seq
        raise RuntimeError("original firmware restart and inactive enable were not verified")

    def wait_state(self, states, timeout):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if self.word(VTOR) == RAM and self.word(MAIL) == self.magic:
                state = self.word(MAIL + 8)
                if state in states:
                    return self.state()
                if state == 5:
                    raise RuntimeError("bench fault: " + json.dumps(self.state()))
            time.sleep(.025)
        raise RuntimeError("bench state timeout; no command was retried")

    def prepare(self, image):
        if self.word(VTOR) != FLASH or self.word(GPIOA_IDR) & (1 << 7):
            raise RuntimeError("expected original application and inactive boost enable")
        sp, entry = struct.unpack_from("<II", image)
        try:
            check(self.reset(self.h, 3))  # Cortex-M system reset with vector catch.
            for offset in range(0, len(image), 128):
                if not self.word(DHCSR) & (1 << 17):
                    raise RuntimeError("target is not in reset-halt during SRAM upload")
                chunk = image[offset:offset + 128]
                C.memmove(self.buffer, chunk, len(chunk))
                check(self.write_memory(self.h, RAM + offset, len(chunk)))
            self.verify_bytes(RAM, image)
            if not self.word(DHCSR) & (1 << 17):
                raise RuntimeError("target left reset-halt during upload")
            nonce = secrets.randbelow(0xFFFFFFFF) + 1
            for i in range(len(self.fields)):
                check(self.write_word(self.h, MAIL + 4 * i, 0))
            check(self.write_word(self.h, MAIL + 80, nonce))
            if self.word(MAIL + 80) != nonce or not self.word(DHCSR) & (1 << 17):
                raise RuntimeError("reset-halt or mailbox lost before launch")
            check(self.write_word(self.h, VTOR, RAM))
            check(self.register(self.h, sp, 13))
            check(self.register(self.h, entry & ~1, 15))
            self.release_vector_catch()
            check(self.run(self.h, 0))
            ready = self.wait_state({1}, 4)
            if ready["launch_nonce"] != nonce or self.word(GPIOA_IDR) & (1 << 7):
                raise RuntimeError("unexpected READY response")
            return ready
        except BaseException:
            self.restore()
            raise

    def pulse(self, image, nonce, minimum_result=None):
        if self.version == 2:
            verify_minimum_result(minimum_result)
        ready = self.state()
        if (ready["state"] != 1 or nonce != ready["launch_nonce"] or not nonce
                or not ready["challenge"] or self.word(DHCSR) & (1 << 17)
                or self.word(GPIOA_IDR) & (1 << 7)):
            raise RuntimeError("expected exact prepared, running and disabled RAM image")
        self.verify_bytes(RAM, image)
        baseline = self.state()
        if baseline["samples"] == ready["samples"] or baseline["state"] != 1:
            raise RuntimeError("fresh ADC updates required before one-shot")
        try:
            self.command(ready["challenge"], 0x41524D31)
            armed = self.wait_state({2}, 2)
            if (armed["launch_nonce"] != nonce or not armed["challenge"]
                    or armed["challenge"] == ready["challenge"]):
                raise RuntimeError("arm handshake did not advance")
            self.command(armed["challenge"], 0x46495231)
            done = self.wait_state({4, 5}, 8 if self.version == 2 else 2)
            print("PULSE_RESULT " + json.dumps(done), flush=True)
            if self.word(GPIOA_IDR) & (1 << 7):
                raise RuntimeError("enable read high after pulse")
            if self.version == 2 and done["state"] == 4:
                verify_nine_volt_plateau(done)
            return done
        finally:
            self.restore()
            print("Original application sampling again; enable low.", flush=True)

    def command(self, challenge, command):
        check(self.write_word(self.h, MAIL + 24, challenge))
        check(self.write_word(self.h, MAIL + 20, command))


def load_image(path, sha256):
    data = Path(path).read_bytes()
    if hashlib.sha256(data).hexdigest() != sha256 or not 8 <= len(data) <= MAIL - RAM:
        raise ValueError("RAM image size or release SHA-256 mismatch")
    sp, entry = struct.unpack_from("<II", data)
    if sp != RAM + 6144 or not entry & 1 or not RAM <= entry - 1 < RAM + len(data):
        raise ValueError("unexpected SRAM reset vector")
    return data + bytes((-len(data)) % 4)


def verify_minimum_result(record):
    if not isinstance(record, dict) or record.get("uid") != UID or record.get("application_sha256") != APPLICATION_HASH:
        raise ValueError("expected this board's completed minimum pulse record")
    data = record.get("telemetry", {})
    if (data.get("magic") != MAGIC or data.get("version") != 1 or data.get("state") != 4
            or data.get("fault") != 0 or not data.get("launch_nonce") or data.get("active_samples", 0) < 2):
        raise ValueError("minimum pulse was not successfully captured")
    # A rise from a diode-drop baseline alone does not establish net boost.
    if not (data["active_peak_mv"] >= data["baseline_mv"] + 120
            and data["sys_mv"] + 100 <= data["active_peak_mv"] < 8650):
        raise ValueError("minimum pulse did not show a clear positive boost above input within its guard")


def verify_nine_volt_plateau(data):
    if (data.get("fault") != 0 or data.get("continuous_in_band_ms", 0) < 2000
            or not 8920 <= data["plateau_min_mv"] <= data["final_active_mv"] <= data["plateau_max_mv"] <= 9080
            or not data["plateau_max_mv"] <= data["active_peak_mv"] < 9150):
        raise RuntimeError("9.00 V plateau was not verified from terminal telemetry")


def main():
    args = argparse.ArgumentParser(description=__doc__)
    sub = args.add_subparsers(dest="operation", required=True)
    for name in ("prepare", "pulse"):
        p = sub.add_parser(name)
        p.add_argument("image")
        p.add_argument("sha256", help="verified bench image digest")
        p.add_argument("--nine-volt", action="store_true", help="use the separate 9.00 V bench image")
        if name == "pulse":
            p.add_argument("nonce", type=lambda value: int(value, 0), help="from this READY run")
            p.add_argument("--minimum-result", type=Path, help="this board's successful minimum pulse JSON")
            p.add_argument("--result", type=Path, help="new path to save this pulse's result")
    sub.add_parser("restore")
    opt = args.parse_args()
    image = load_image(opt.image, opt.sha256) if opt.operation != "restore" else None
    minimum = None
    if opt.operation == "pulse" and opt.nine_volt:
        if opt.minimum_result is None:
            args.error("--nine-volt pulse needs --minimum-result from the earlier hardware pulse")
        minimum = json.loads(opt.minimum_result.read_text())
        verify_minimum_result(minimum)
    lib = Library()
    handle = lib.open(0, 0, SERIAL, 100)
    if not handle:
        raise RuntimeError("ST-LINK unavailable")
    try:
        board = Connection(lib, handle, getattr(opt, "nine_volt", False))
        reference = Path(__file__).resolve().parents[1] / "build/C011F4_LIFECYCLE/body_C011F4_LIFECYCLE.bin"
        board.identify(reference.read_bytes() if reference.is_file() else None)
        if opt.operation == "prepare":
            print("READY", json.dumps(board.prepare(image)))
        elif opt.operation == "pulse":
            output = opt.result.open("x", encoding="utf-8") if opt.result is not None else None
            try:
                result = board.pulse(image, opt.nonce, minimum)
                if output:
                    json.dump({"uid": UID, "application_sha256": APPLICATION_HASH,
                               "image_sha256": opt.sha256, "telemetry": result}, output, indent=2)
                    output.write("\n")
                if result["state"] != 4:
                    raise RuntimeError("bench pulse reported a fault")
            finally:
                if output:
                    output.close()
        else:
            vector = board.word(VTOR)
            halted = bool(board.word(DHCSR) & (1 << 17))
            # A lost link mid-upload can precede both VTOR relocation and mailbox init.
            partial_upload = halted and vector in (0, FLASH, RAM) and not board.word(GPIOA_IDR) & (1 << 7)
            if not partial_upload and not (vector == RAM and board.word(MAIL) in (MAGIC, NINE_VOLT_MAGIC)):
                raise RuntimeError("no active bench image or interrupted reset-halt to restore")
            board.restore()
    finally:
        lib.close(handle)


if __name__ == "__main__":
    main()
