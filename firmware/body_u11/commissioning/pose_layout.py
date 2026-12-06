"""Generate the SWD pose monitor layout from the same Thumb ELF and C struct ABI."""
import hashlib
import json
from pathlib import Path
import struct
import subprocess
import tempfile

OFFSETS = (0, 4, 0x428, 0x7c0, 0x9c8, 0xb08, 0xc18)


def write_layout(source, elf, destination):
    binary = elf.with_suffix(".bin").read_bytes()
    symbols = subprocess.check_output(["arm-none-eabi-nm", "-n", str(elf)], text=True)
    names = {s[2]: int(s[0], 16) for line in symbols.splitlines() if len(s := line.split()) == 3}
    fields = ["imu_seq", "imu_at", "acc", "gyr", "fault", "imu_valid"]
    with tempfile.TemporaryDirectory() as tmp:
        obj = Path(tmp) / "layout.o"
        raw = Path(tmp) / "offsets"
        entries = [f"offsetof(body_hub, sensor.{key})" for key in fields]
        code = '#include "hub.h"\n#include <stddef.h>\nconst uint32_t offsets[]={' + ",".join(entries) + '};'
        subprocess.run(["arm-none-eabi-gcc", "-mcpu=cortex-m0plus", "-mthumb", "-fshort-enums",
                        "-DBODY_LIFECYCLE", "-DBODY_REQUIRE_LEASE", "-I"+str(source/"core"),
                        "-x", "c", "-", "-c", "-o", obj], input=code, text=True, check=True)
        subprocess.run(["arm-none-eabi-objcopy", "-j", ".rodata", "-O", "binary", obj, raw], check=True)
        offsets = dict(zip(fields, struct.unpack("<6I", raw.read_bytes())))
    assert offsets["gyr"] == offsets["acc"] + 6 and offsets["imu_at"] == offsets["imu_seq"] + 4
    layout = dict(address=names["hub"], ticks_ms=names["ticks_ms"], offsets=offsets,
                  signature=[struct.unpack_from("<I", binary, i)[0] for i in OFFSETS],
                  sha256=hashlib.sha256(binary).hexdigest(), size=len(binary))
    destination.write_text(json.dumps(layout, indent=2)+"\n")
