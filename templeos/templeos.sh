#!/bin/sh
# SPDX-License-Identifier: MIT
# TempleOS 5.03 on the iPod nano 7G: Terry A. Davis's own TempleOS, its CD
# unchanged, in a 64-bit PC that QEMU 9.2 makes on the iPod's ARM CPU
# (there is no ARM TempleOS). Started by its Home tile (linux.bin's target
# "templeos") or from the Linux tile's shell: templeos.
#
# The iPod's own files are only read: the image (TempleOS/templeos.sqfs:
# QEMU, its firmware, TempleOS's CD and the machine saved at TempleOS's
# command line) and this script. TempleOS starts from that saved machine,
# so it is there in seconds; what is done in it lives in its RAM until the
# iPod restarts.
#
# Held on its side, Home on the right: the screen, touch as the mouse (a
# tap clicks, a press held clicks the right button, a drag drags), an
# on-screen PC keyboard (Home or Power hides it and brings it back),
# Volume +/- zooms (one to one, full width, the whole screen),
# Play/Pause is Enter. Hold Home 2 s for the iPod. Every step's result goes
# to the kernel log (dmesg | grep templeos:).
D=/mnt/ipod/TempleOS
M=/tmp/templeos
ST=/sys/module/nano7_lcd/parameters/status
k() { echo "templeos: $*" > /dev/kmsg; }
die() { k "STOPPED: $*"; echo "templeos: STOPPED: $*"; echo "TempleOS stopped: $*|Hold Home 2 s for the iPod" > $ST 2>/dev/null; exit 1; }
[ -f $D/templeos.sqfs ] || die "no $D/templeos.sqfs (copy the TempleOS kit first)"
k "start (UTC $(date -u '+%Y-%m-%d %H:%M:%S'))"
echo "Starting TempleOS" > $ST 2>/dev/null
# compressed swap: zstd, 128 MB. TempleOS's PC has 96 MB of memory (with
# 48 it started, but ran out at its personal menu), about 47 of it used
# after its start; the iPod has 57 MB in all. What is not in use goes into
# the swap, compressed (the swap takes memory only for what is in it).
if [ -e /sys/block/zram0 ] && ! grep -q zram0 /proc/swaps; then
  echo zstd > /sys/block/zram0/comp_algorithm 2>/dev/null
  echo 128M > /sys/block/zram0/disksize 2>/dev/null && mkswap /dev/zram0 >/dev/null 2>&1 && swapon /dev/zram0 && k "zram swap 128 MB"
fi
# the CPU at 684 MHz (the iOS port's own switch, as the other systems); an
# empty file TempleOS/noboost keeps 342 MHz
BOOST=/sys/module/nano7_cpufreq/parameters/ios_boost
mhz() { echo $(( $(cat /sys/devices/system/cpu/cpu0/cpufreq/cpuinfo_cur_freq 2>/dev/null || echo 0) / 1000 )); }
if [ -e $D/noboost ]; then
  k "CPU stays at $(mhz) MHz (noboost)"
elif [ -e $BOOST ]; then
  echo 1 > $BOOST 2>/dev/null; k "CPU $(mhz) MHz"
fi
mkdir -p $M && mount -t squashfs -o loop,ro $D/templeos.sqfs $M || die "the image does not mount"
for f in qemu-system-x86_64 machine.txt state.bin TempleOS.ISO bios-256k.bin; do
  [ -f $M/$f ] || die "the image has no $f"
done
k "$(grep MemAvailable /proc/meminfo | tr -s ' '); image $(cat $M/version.txt 2>/dev/null)"
# TempleOS's PC speaker (its hymns, Beep) to the iPod's sound, if this
# linux.bin has Linux's OSS emulation (/dev/dsp)
SND=
[ -e /dev/dsp ] && SND="-audiodev oss,id=snd0,out.frequency=44100,out.channels=2 -machine pcspk-audiodev=snd0"
[ -n "$SND" ] || k "no /dev/dsp: no sound"
# The machine is the one the state was saved in (machine.txt: no ACPI, 96
# MB, 1 MB of VGA memory, QEMU's clock counted in instructions); 8 MB for
# QEMU's translated code.
# QEMU's own messages (its sound, a state that did not load) go to the
# kernel log too
: > /tmp/templeos.log
( tail -f /tmp/templeos.log 2>/dev/null | while read -r l; do k "qemu: $l"; done ) &
# memory each minute: TempleOS's PC is larger than the iPod's free memory,
# the rest is in the compressed swap
( while sleep 60; do k "memory: $(grep -E '^(MemAvailable|SwapTotal|SwapFree):' /proc/meminfo | tr -s ' ' | tr '\n' ' ')"; done ) &
# shellcheck disable=SC2046,SC2086
$M/qemu-system-x86_64 -L $M $(cat $M/machine.txt) -cdrom $M/TempleOS.ISO -display nano \
  -accel tcg,tb-size=8 $SND -incoming file:$M/state.bin >> /tmp/templeos.log 2>&1
r=$?
k "QEMU ended ($r): $(tail -n 3 /tmp/templeos.log | tr '\n' ' ' | cut -c1-200)"
die "QEMU ended ($r)"
