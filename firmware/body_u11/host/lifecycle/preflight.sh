#!/bin/sh
# Read-only inventory. Run before installing on TaiShanPi.
set -u
ok=0
need() { if ! "$@"; then echo "REVIEW: $*"; ok=1; fi; }
printf 'Machine / OS / PID1\n'
uname -a
tr '\000' '\n' </proc/device-tree/compatible 2>/dev/null || :
readlink /proc/1/exe
systemctl --version | head -n 1
need test "$(uname -m)" = aarch64
need test "$(cat /proc/1/comm)" = systemd
need test -c /dev/ttyS3
need test -c /dev/gpiochip3
need test -x /bin/systemctl
need test -x /usr/bin/python3
need test "$(findmnt -no FSTYPE /run)" = tmpfs
printf 'UART/gpio/clock ownership and pinctrl\n'
readlink -f /sys/class/tty/ttyS3/device/driver
cat /sys/kernel/debug/gpio 2>/dev/null | grep -E 'gpio3|r22' || :
grep -Eh 'uart3|gpio3-1' /sys/kernel/debug/pinctrl/*/pinmux-pins 2>/dev/null || :
if ! python3 - <<'CHECK'
import fcntl, glob, os, struct, sys
try:
    with open('/dev/gpiochip3','rb',buffering=0) as chip:
        raw=bytearray(68)
        fcntl.ioctl(chip,0x8044B401,raw,True) # GPIO_GET_CHIPINFO_IOCTL
        name,label,lines=struct.unpack('32s32sI',raw)
        if label.split(b'\0')[0]!=b'gpio3' or lines<=1:
            raise ValueError('gpiochip3 is not the expected Rockchip bank')
    device=os.stat('/dev/ttyS3').st_rdev
    users=set()
    for path in glob.glob('/proc/[0-9]*/fd/*'):
        try:
            if os.stat(path).st_rdev==device:
                users.add(path.split('/')[2])
        except FileNotFoundError:
            pass
    if users:
        raise ValueError('UART3 held by PID(s) '+','.join(sorted(users)))
    print('gpio3:1 present and ttyS3 unclaimed')
except (ValueError,OSError) as err:
    sys.exit(str(err))
CHECK
then ok=1; fi
if systemctl is-active --quiet r22-servo-swing.service; then echo 'Existing motion owner active'; ok=1; fi
printf 'Mounted filesystems, swap, block-device tree\n'
findmnt -o TARGET,SOURCE,FSTYPE,OPTIONS
cat /proc/swaps
lsblk -o NAME,TYPE,MOUNTPOINT || :
printf 'Poweroff / late hooks / initramfs\n'
systemctl cat systemd-poweroff.service || :
hookdir=$(pkg-config --variable=systemshutdowndir systemd 2>/dev/null) || hookdir=
if [ -z "$hookdir" ]; then
    if [ -x /usr/lib/systemd/systemd-shutdown ]; then hookdir=/usr/lib/systemd/system-shutdown
    else hookdir=/lib/systemd/system-shutdown; fi
fi
need test -x "$(dirname "$hookdir")/systemd-shutdown"
echo "hookdir=$hookdir"
if [ -d "$hookdir" ]; then find "$hookdir" -type f -o -type l; fi
if [ -x /run/initramfs/shutdown ]; then echo 'Later initramfs teardown present; automatic cut inhibited'; ok=1; fi
echo 'Review remaining shutdown hooks, eMMC cache/flush and backfeed during instrumented poweroff before qualifying U11 FINAL.'
exit "$ok"
