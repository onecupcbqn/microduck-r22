#!/bin/sh
set -eu
cd "$(dirname "$0")"
[ "$(id -u)" = 0 ]
./preflight.sh
[ -s build/r22-body ]
hookdir=$(pkg-config --variable=systemshutdowndir systemd 2>/dev/null) || hookdir=
if [ -z "$hookdir" ]; then
    if [ -x /usr/lib/systemd/systemd-shutdown ]; then hookdir=/usr/lib/systemd/system-shutdown
    else hookdir=/lib/systemd/system-shutdown; fi
fi
install -D -m755 build/r22-body /usr/local/sbin/r22-body
install -D -m755 build/r22-body "$hookdir/r22-body"
install -D -m755 r22-bodyctl /usr/local/sbin/r22-bodyctl
install -D -m644 r22-body.service /etc/systemd/system/r22-body.service
systemctl daemon-reload
echo 'Installed. Enable once the lifecycle U11 image is commissioned and UART3 belongs to this service.'
