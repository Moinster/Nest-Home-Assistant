#!/usr/bin/env bash
# Collect a hardware/software inventory from a freshly flashed Nest over SSH.
# Usage: NEST=<nest ip> scripts/inventory.sh   -> writes docs/device-inventory.txt
# Read-only: it only runs listing commands on the device.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
: "${NEST:?set NEST=<nest ip>}"
OUT="$ROOT/docs/device-inventory.txt"

ssh "root@$NEST" 'sh -s' > "$OUT" 2>&1 <<'EOF'
sec() { echo; echo "===== $1"; }
sec uname;        uname -a
sec cmdline;      cat /proc/cmdline
sec cpuinfo;      cat /proc/cpuinfo
sec meminfo;      head -5 /proc/meminfo
sec df;           df -h
sec mount;        mount
sec tty;          ls -l /dev/tty* 2>/dev/null
sec input;        ls -l /dev/input/ 2>/dev/null; cat /proc/bus/input/devices
sec fb;           ls -l /dev/fb* 2>/dev/null
for f in virtual_size bits_per_pixel stride modes name; do
  echo "fb0/$f: $(cat /sys/class/graphics/fb0/$f 2>/dev/null)"; done
sec i2c;          ls /sys/bus/i2c/devices/ 2>/dev/null
for d in /sys/bus/i2c/devices/*; do echo "$d: $(cat $d/name 2>/dev/null)"; done
sec iio;          ls /sys/bus/iio/devices/ 2>/dev/null
sec power_supply; for d in /sys/class/power_supply/*; do echo "-- $d"; cat $d/uevent 2>/dev/null; done
sec sensors-ish;  find /sys -maxdepth 6 \( -name '*lux*' -o -name '*als*' -o -name '*prox*' -o -name '*pir*' \) 2>/dev/null | head -50
sec processes;    ps w 2>/dev/null || ps
sec open-ttys;    for p in /proc/[0-9]*; do ls -l $p/fd 2>/dev/null | grep -q tty && { echo "-- $p $(cat $p/cmdline | tr '\0' ' ')"; ls -l $p/fd | grep tty; }; done
sec stty;         for t in /dev/ttyO0 /dev/ttyO1 /dev/ttyO2 /dev/ttyO3 /dev/ttyS0 /dev/ttyS1 /dev/ttyS2; do [ -e $t ] && { echo "-- $t"; stty -F $t -a 2>&1 | head -2; }; done
sec init;         cat /etc/inittab 2>/dev/null; ls -l /etc/init.d/ 2>/dev/null
sec nest-files;   ls -la /nestlabs /etc/nestlabs /media 2>/dev/null
sec net;          ifconfig 2>/dev/null; cat /etc/resolv.conf 2>/dev/null
sec libc;         ls -l /lib/libc* /lib/ld-* 2>/dev/null
sec dmesg;        dmesg | tail -150
EOF
echo "Wrote $OUT"
