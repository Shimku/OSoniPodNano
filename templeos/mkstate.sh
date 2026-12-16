#!/bin/sh
# SPDX-License-Identifier: MIT
# TempleOS's saved state: TempleOS started from its CD in this computer's
# QEMU (the same 9.2.4 and machine as the iPod's: templeos/machine.txt), its
# two questions answered "n" (install onto a hard drive, take the tour), and
# the whole machine saved at its command line. The iPod's QEMU starts from
# it (-incoming) in a few seconds instead of TempleOS starting from its CD,
# which compiles much of itself as it starts.
#   sh templeos/mkstate.sh QEMU_OUT TEMPLEOS_ISO STATE_OUT
# QEMU_OUT: templeos/build-qemu.sh's OUT_DIR (host/qemu-system-x86_64 and
# the firmware). TOS_BOOT_WAIT: seconds to TempleOS's first question (45).
#
# No ACPI and 1 MB of VGA memory: QEMU makes its ACPI tables' memory a
# whole number of the host's pages, 16 KB on an Apple Silicon Mac and 4 KB
# on the iPod, and a state saved with the one did not load with the other.
# Without them every block of memory is a multiple of 16 KB on both.
#
# The clock counted in instructions (-icount shift=auto, kept in the state):
# TempleOS counts its time in its timer's 1000 interrupts a second. Without
# it QEMU fires that timer from its main loop, which the iPod's Linux (100
# Hz, no high resolution timers) wakes only every 10 ms, so most of the
# interrupts were lost and TempleOS's time ran about 8 times slow: a 0.5 s
# Beep lasted 4 s, and a key took up to 1.4 s to show (0.1-0.25 s now;
# NanoEmu, tests/templeos_emu.py's machine). With it the
# timer fires at its exact instruction, and QEMU sets how much time each
# instruction counts for so that TempleOS keeps time with the iPod's clock.
set -eu
[ $# = 3 ] || { sed -n '3,12p' "$0"; exit 2; }
H=$(cd "$(dirname "$0")" && pwd)
Q=$(cd "$1" && pwd); ISO=$2; OUT=$3
[ -x "$Q/host/qemu-system-x86_64" ] || { echo "STOPPED: no $Q/host/qemu-system-x86_64 (templeos/build-qemu.sh)"; exit 1; }
T=$(mktemp -d "${TMPDIR:-/tmp}/tos.XXXXXX")
S=$T/m.sock
trap 'rm -rf "$T"' EXIT
# shellcheck disable=SC2046
"$Q/host/qemu-system-x86_64" -L "$Q" $(cat "$H/machine.txt") -cdrom "$ISO" -display none \
	-monitor "unix:$S,server,nowait" >"$T/qemu.log" 2>&1 &
QP=$!
m() { printf '%s\n' "$1" | nc -U "$S" 2>/dev/null; }
sleep "${TOS_BOOT_WAIT:-45}"
kill -0 $QP 2>/dev/null || { cat "$T/qemu.log"; echo "STOPPED: QEMU ended"; exit 1; }
m "sendkey n" >/dev/null; sleep 6
m "sendkey n" >/dev/null; sleep 15
# our patch (templeos/nano-patch.hc says what and why), typed at TempleOS's
# command line one key at a time, each line's result left on its screen
python3 - "$S" "$H/nano-patch.hc" <<'EOF_TYPE' || { echo "STOPPED: the patch was not typed"; exit 1; }
import socket, sys, time
SH = {'!': '1', '@': '2', '#': '3', '$': '4', '%': '5', '^': '6', '&': '7', '*': '8', '(': '9', ')': '0',
      '_': 'minus', '+': 'equal', '{': 'bracket_left', '}': 'bracket_right', '|': 'backslash',
      ':': 'semicolon', '"': 'apostrophe', '<': 'comma', '>': 'dot', '?': 'slash', '~': 'grave_accent'}
PL = {' ': 'spc', '-': 'minus', '=': 'equal', '[': 'bracket_left', ']': 'bracket_right', '\\': 'backslash',
      ';': 'semicolon', "'": 'apostrophe', ',': 'comma', '.': 'dot', '/': 'slash', '`': 'grave_accent'}
s = socket.socket(socket.AF_UNIX); s.connect(sys.argv[1]); f = s.makefile("rw")
def hmp(c):
    f.write(c + "\n"); f.flush()
    s.settimeout(2)
    try:
        s.recv(65536)
    except OSError:
        pass
hmp("")
for line in open(sys.argv[2]):
    line = line.rstrip("\n")
    if not line or line.startswith("//"):
        continue
    for ch in line:
        if ch.isupper():
            k = "shift-" + ch.lower()
        elif ch.isalnum():
            k = ch
        elif ch in SH:
            k = "shift-" + SH[ch]
        else:
            k = PL[ch]
        hmp("sendkey " + k)
        time.sleep(0.03)
    hmp("sendkey ret")
    time.sleep(4)
EOF_TYPE
# the last lines (the games compiled, the list printed) settle first
sleep 15
m "screendump $T/state.ppm" >/dev/null; sleep 1
# saved running: the iPod's QEMU then goes on at once when it has loaded it
rm -f "$OUT"
m "migrate file:$(cd "$(dirname "$OUT")" && pwd)/$(basename "$OUT")" >/dev/null
for i in $(seq 1 60); do
	st=$(m "info migrate" | tr -d '\r' | sed -n 's/^Migration status: //p')
	[ "$st" = completed ] && break
	[ "$st" = failed ] && { echo "STOPPED: the state was not saved"; exit 1; }
	sleep 1
done
m quit >/dev/null || true
wait $QP 2>/dev/null || true
cp "$T/state.ppm" "$OUT.ppm"
echo "mkstate: $OUT ($(wc -c < "$OUT" | tr -d ' ') bytes); the screen saved: $OUT.ppm"
