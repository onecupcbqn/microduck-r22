"""Build a standalone SRAM-only R22G minimum-command, one-pulse test."""
import argparse
from pathlib import Path
import hashlib
import json
import subprocess

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--nine-volt", action="store_true", help="build the separate 5 s / 9.00 V bench image")
args = parser.parse_args()
OUT = ROOT / "build" / ("R22G_9V_RAM" if args.nine_volt else "R22G_FIRST_BOOST_RAM")
OUT.mkdir(parents=True, exist_ok=True)
elf = OUT / ("nine_volt.elf" if args.nine_volt else "first_boost.elf")
binary = elf.with_suffix(".bin")
flags = ["-mcpu=cortex-m0plus", "-mthumb", "-Os", "-std=gnu11", "-g",
         "-ffreestanding", "-fno-builtin", "-ffunction-sections", "-fdata-sections",
         "-fno-unwind-tables", "-fno-asynchronous-unwind-tables", "-Wall", "-Wextra", "-Werror"]
includes = ["-I" + str(ROOT / item) for item in ("vendor", "include", "core")]
sources = [HERE / "first_boost.c", HERE / "target.c", ROOT / "core/fixed_math.c",
           ROOT / "core/body_sensor.c", ROOT / "src/minic.c", ROOT / "src/udiv.S"]
if args.nine_volt:
    flags += ["-DBENCH_NINE_VOLT", "-Wl,--defsym=__nine_volt_mailbox=1"]
    sources.append(HERE / "nine_volt.c")
subprocess.run(["arm-none-eabi-gcc", *flags, *includes, *map(str, sources),
                "-nostdlib", "-Wl,--gc-sections", "-Wl,--fatal-warnings",
                "-Wl,-Map=" + str(elf.with_suffix(".map")), "-T" + str(HERE / "ram.ld"),
                "-lgcc", "-o", str(elf)], check=True)
subprocess.run(["arm-none-eabi-objcopy", "-O", "binary", str(elf), str(binary)], check=True)
image = binary.read_bytes()
report = {"format": "SRAM-only image", "origin": "0x20000000", "stack_top": "0x20001800",
          "mailbox": "0x20001200", "bytes": len(image), "sha256": hashlib.sha256(image).hexdigest()}
(OUT / "size_report.json").write_text(json.dumps(report, indent=2)+"\n")
print(json.dumps(report))
