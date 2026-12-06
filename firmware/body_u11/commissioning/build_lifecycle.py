"""Build a board-specific C011F4 lifecycle image without altering the checkout."""
import argparse
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from pose_layout import write_layout

ROOT = Path(__file__).resolve().parents[1]


def fields(obj, allowed, required=()):
    if not isinstance(obj, dict):
        raise ValueError("expected a JSON object")
    unknown = obj.keys() - set(allowed)
    missing = set(required) - obj.keys()
    if missing or unknown:
        raise ValueError(f"missing {sorted(missing)}, unknown {sorted(unknown)}")


def integer(value, low, high, name):
    if type(value) is not int or not low <= value <= high:
        raise ValueError(f"{name} must be an integer in [{low}, {high}]")
    return value


def calibration(spec):
    if spec is None:
        return 1000000, 0
    fields(spec, ("gain_ppm", "offset_counts"), ("gain_ppm", "offset_counts"))
    return (integer(spec["gain_ppm"], 900000, 1100000, "gain_ppm"),
            integer(spec["offset_counts"], -100, 100, "offset_counts"))


def configuration(profile):
    fields(profile, ("servo_ids", "battery_adc", "servo_adc", "boost",
                     "verified_stop_reply_us", "verified_final_poweroff"))
    ids = profile.get("servo_ids", [14, 15])
    if not isinstance(ids, list) or not 1 <= len(ids) <= 15:
        raise ValueError("expected 1 to 15 servo IDs")
    for ident in ids:
        integer(ident, 1, 240, "servo ID")
    if len(set(ids)) != len(ids):
        raise ValueError("duplicate servo ID")
    bat = calibration(profile.get("battery_adc"))
    servo = calibration(profile.get("servo_adc"))
    flags = [flag for key, flag in (("battery_adc", "QUAL_BAT_ADC"), ("servo_adc", "QUAL_SERVO_ADC"))
             if profile.get(key) is not None]
    lo, hi, minimum, maximum, initial = 4000, 10000, 7000, 9300, 7000
    boost = profile.get("boost")
    if boost is not None:
        keys = ("high_duty_low_mv", "low_duty_high_mv", "min_mv", "max_mv", "startup_mv")
        fields(boost, keys, keys)
        lo, hi, minimum, maximum, initial = (integer(boost[k], 4000, 18000, k) for k in keys)
        if not (lo+50 <= minimum <= initial <= maximum <= min(hi, 9300)
                and minimum >= 7000 and minimum < maximum and hi-lo <= 9600):
            raise ValueError("incompatible calibrated endpoints, feedback reserve, startup or 9300 mV ceiling")
        if profile.get("battery_adc") is None or profile.get("servo_adc") is None:
            raise ValueError("active boost requires both measured ADC calibrations")
        flags.append("QUAL_PWM")
    stop = profile.get("verified_stop_reply_us")
    if stop is not None:
        integer(stop, 100, 6000, "verified_stop_reply_us")
        # Grant guard, each 11-byte STOP plus turnaround/reply, worst escaped report and OE release.
        if 300 + (110 + 50 + stop + 50) * len(ids) + 1790 + 50 + 30 >= 11000:
            raise ValueError("stop roster cannot complete within the 11 ms grant")
        flags.append("QUAL_STOP")
    final = profile.get("verified_final_poweroff", False)
    if type(final) is not bool:
        raise ValueError("verified_final_poweroff must be a boolean")
    if final:
        flags.append("QUAL_KERNEL")
    return f'''#include "firmware_config.h"
__attribute__((section(".board_config"),used))
const firmware_config target_config={{
    .magic=0x4d444346u,.version=1,
    .voltage={{.high_duty_low_mV={lo},.low_duty_high_mV={hi},
        .request_min_mV={minimum},.request_max_mV={maximum},.slew_mV_per_second=100,
        .settle_ms=100,.max_tick_gap_ms=10,.input_headroom_mV=100,.period_ticks=4800}},
    .initial_mv={initial},.bat_gain_ppm={bat[0]},.bat_offset={bat[1]},
    .servo_gain_ppm={servo[0]},.servo_offset={servo[1]},
    .stop_reply_us={stop if stop is not None else 400},.ids={{{",".join(map(str,ids))}}}
}};
__attribute__((section(".board_config"),used))
const uint32_t target_qualifications={"|".join(flags) or "0"};
'''


def build(profile, destination):
    config = configuration(profile)
    if destination.exists():
        raise ValueError("choose a new output directory")
    destination.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as work, tempfile.TemporaryDirectory(dir=destination.parent) as release:
        source = Path(work)
        for folder in ("core", "src", "include", "vendor", "bench"):
            shutil.copytree(ROOT/folder, source/folder)
        for name in ("build.py", "stm32c011f4.ld"):
            shutil.copyfile(ROOT/name, source/name)
        (source/"src/config.c").write_text(config)
        subprocess.run([sys.executable, "-B", "build.py", "--lifecycle"], cwd=source, check=True)
        result = Path(release)/"image"
        result.mkdir()
        built = source/"build/C011F4_LIFECYCLE"
        for name in ("body_C011F4_LIFECYCLE.hex", "body_C011F4_LIFECYCLE.bin",
                     "body_C011F4_LIFECYCLE.elf", "size_report.json"):
            shutil.copy2(built/name, result/name)
        write_layout(source, built/"body_C011F4_LIFECYCLE.elf", result/"lifecycle-profile.json")
        (result/"config.c").write_text(config)
        (result/"board_profile.json").write_text(json.dumps(profile, ensure_ascii=False, indent=2)+"\n")
        result.rename(destination)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("profile", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    try:
        build(json.loads(args.profile.read_text()), args.output)
    except (ValueError, OSError) as err:
        parser.exit(1, str(err)+"\n")
