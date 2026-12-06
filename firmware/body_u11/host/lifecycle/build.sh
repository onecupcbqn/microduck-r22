#!/bin/sh
set -eu
cd "$(dirname "$0")"
target_cc=${TARGET_CC:-aarch64-linux-gnu-gcc}
native_cc=${CC:-cc}
flags="-O2 -std=c11 -Wall -Wextra -Werror -ffunction-sections -fdata-sections -I../../core -static -Wl,--gc-sections"
common="body.c final.c ../../core/link.c ../../core/shutdown_bus.c ../../core/body_sensor.c"
mkdir -p build
$target_cc $flags -s main.c daemon.c transport.c $common -o build/r22-body
if [ "${1-}" = test ]; then
    core_tests="../../core/hub.c ../../core/lease.c ../../core/power_control.c ../../core/uv_shutdown.c ../../core/prefab_uv.c ../../core/button_control.c"
    $native_cc $flags -DBODY_LIFECYCLE -DBODY_REQUIRE_LEASE test_lifecycle.c $common $core_tests -o build/test-lifecycle
    ./build/test-lifecycle
    python3 -B test_motion.py
    readelf -h build/r22-body | grep AArch64
    if readelf -l build/r22-body | grep -q INTERP; then exit 1; fi
fi
