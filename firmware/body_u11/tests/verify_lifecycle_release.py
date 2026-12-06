"""Build the shipping profile and a separate synthetic all-functions profile. Never flash the test fixture."""
import argparse
import copy
import hashlib
import json
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "commissioning"))
from build_lifecycle import build, configuration
from test_lifecycle_image import cold_start, image_bytes

# Intentionally non-default values exercise calibration arithmetic under link-time optimization.
FIXTURE = dict(servo_ids=[14, 15], battery_adc=dict(gain_ppm=1000123, offset_counts=1),
               servo_adc=dict(gain_ppm=999933, offset_counts=-1),
               boost=dict(high_duty_low_mv=8176, low_duty_high_mv=9721, min_mv=8450,
                          max_mv=9300, startup_mv=8500),
               verified_stop_reply_us=400, verified_final_poweroff=True)


def invalid_profiles():
    cases = []
    for key, value in (("servo_ids", [14, 14]), ("servo_ids", [0]), ("battery_adc", None),
                       ("servo_adc", {"gain_ppm": 1, "offset_counts": 0}), ("verified_final_poweroff", "yes")):
        cases.append(dict(FIXTURE, **{key: value}))
    for field, value in (("max_mv", 9400), ("startup_mv", 9600), ("min_mv", 8176)):
        p = copy.deepcopy(FIXTURE)
        p["boost"][field] = value
        cases.append(p)
    for p in cases:
        try:
            configuration(p)
        except ValueError:
            continue
        raise AssertionError(p)
    return len(cases)


def check(folder, default):
    stem = folder / "body_C011F4_LIFECYCLE.elf"
    size = json.loads((folder / "size_report.json").read_text())
    data = image_bytes(stem)
    assert size["flash_application"] == len(data)
    assert size["flash_remaining"] + len(data) + size["reserved_boot_journal"] == 16384
    assert size["ram_static"] + size["stack_reserved"] + size["ram_remaining"] == 6144
    tests = [cold_start(stem, True, 2100), cold_start(stem, True, 7000)]
    if default:
        tests += [cold_start(stem, False, 0), cold_start(stem, False, 0, 32)]
    else:
        assert all(case["boost_ever_enabled"] for case in tests), tests
        # Real kind-8 command, measured samples and kind-9 quiet grant, then power loss without FINAL.
        cycle = {"phase": "program"}
        tests.append(cold_start(stem, True, 0, cycle=cycle))
        cycle["phase"] = "restore"
        tests.append(cold_start(stem, True, 0, cycle=cycle))
        tests.append(cold_start(stem, True, 0, cycle={"phase": "fault"}))
    fields = ("flash_application", "reserved_boot_journal", "flash_remaining", "ram_static",
              "stack_reserved", "ram_remaining", "compiler")
    return dict(**{key: size[key] for key in fields}, hex_sha256=hashlib.sha256(stem.with_suffix(".hex").read_bytes()).hexdigest(),
                first_address=hex(0x08000000), last_address=hex(0x08000000+len(data)-1), emulated_boot=tests)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("release", type=Path, help="already-built exact delivery candidate from commissioning/build_lifecycle.py")
    parser.add_argument("report", type=Path)
    args = parser.parse_args()
    result = {"negative_profile_tests": invalid_profiles(), "commissioning": check(args.release, True)}
    with tempfile.TemporaryDirectory() as directory:
        target = Path(directory) / "fixture"
        build(FIXTURE, target)
        result["synthetic_all_functions"] = check(target, False)
    result["scope"] = "Actual F4 ELF and HEX, emulated peripheral registers. Synthetic calibration is test-only. No board readings."
    args.report.write_text(json.dumps(result, ensure_ascii=False, indent=2)+"\n")
    print(json.dumps(result, ensure_ascii=False, indent=2))


if __name__ == "__main__":
    main()
