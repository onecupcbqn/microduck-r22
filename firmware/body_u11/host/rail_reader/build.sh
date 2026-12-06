#!/bin/sh
# Invoke from any directory. BODY_SRC locates the firmware accompanying this host tool.
set -eu
cd "$(dirname "$0")"
src=${BODY_SRC:-../source}
if [ -z "${BODY_SRC:-}" ] && [ ! -d "$src/core" ]; then
    src=../..
fi
cc=${CC:-cc}
out=${OUTPUT:-rail-read}
set -- "${1:-build}" "$src/core/link.c" "$src/core/shutdown_bus.c"
mode=$1
shift
case "$mode" in
build)
    "$cc" -std=c11 -O2 -Wall -Wextra -Werror -ffunction-sections -fdata-sections \
        -I"$src/core" rail_read.c "$@" -Wl,--gc-sections ${LDFLAGS:-} -o "$out"
    ;;
check)
    test_bin=$(mktemp)
    trap 'rm -f "$test_bin"' EXIT
    "$cc" -std=c11 -O2 -Wall -Wextra -Werror -ffunction-sections -fdata-sections \
        -I"$src/core" -I"$src/include" -I"$src/bench" -DRAIL_TEST \
        test_rail.c "$src/bench/rail_feedback.c" "$@" -Wl,--gc-sections -o "$test_bin"
    "$test_bin"
    ;;
*)  echo "Usage: $0 [build|check]" >&2; exit 2;;
esac
