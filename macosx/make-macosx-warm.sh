#!/bin/sh
# SPDX-License-Identifier: MIT
# Gives a Mac OS X kit (make-macosx-kit.sh's) its saved warm-up: the kit's
# own files start in NanoEmu (the iPod emulated, at full speed), the Mac
# warms up as it does on the iPod, then nanokern saves the whole QEMU
# (nanokern/ckpt.c: its threads, memory, files, the screen) to
# MacOSX/warm.nkc, and run.txt gets "nanokern resume /MacOSX/warm.nkc":
# the iPod goes on from there instead of warming up for minutes. If the
# kit's files change after this, nanokern sees it (sizes and samples of
# each) and starts the Mac from the beginning as before.
#   NANOEMU=QEMU sh macosx/make-macosx-warm.sh KIT_DIR
# NANOEMU: NanoEmu's qemu-system-arm, with emu/'s fixes (BUILDING.md).
set -eu
[ $# = 1 ] || { sed -n '3,12p' "$0"; exit 2; }
R=$(cd "$(dirname "$0")/../.." && pwd)
KIT=$(cd "$1" && pwd); D="$KIT/iPod"
E=${NANOEMU:-$(command -v qemu-system-arm || true)}
[ -f "$D/MacOSX/run.txt" ] && [ -f "$D/iOS/macosx.bin" ] || { echo "STOPPED: $KIT is not a Mac OS X kit"; exit 1; }
[ -n "$E" ] && [ -x "$E" ] || { echo "STOPPED: no NanoEmu (NANOEMU=its qemu-system-arm)"; exit 1; }
grep -q '^nanokern resume ' "$D/MacOSX/run.txt" && { echo "STOPPED: $KIT already resumes a saved Mac"; exit 1; }
W="$KIT/build-warm"
rm -rf "$W"; mkdir -p "$W"
# the volume: the kit's files, nothing else (the save checks them)
set --
for f in $(cd "$D" && find MacOSX iOS -type f | sort); do set -- "$@" --add "$D/$f=$f"; done
NK_VOL_MB=1400 NK_VOL_ARGS=--no-holes python3 "$R/nanokern/tests/nk_emu.py" "$D/iOS/macosx.bin" "$E" "$W/emu" 2 "$@" >"$W/volume.log" 2>&1 ||
	{ tail -5 "$W/volume.log"; echo "STOPPED: NanoEmu's volume"; exit 1; }
# the start, the warm-up, the save (QEMU asks for it 3 s after the warm-up)
cp "$D/MacOSX/run.txt" "$W/run.txt"
printf 'env NANO_CKPT=1\nnanokern checkpoint %s\n' "$W/warm.nkc" >> "$W/run.txt"
NK_REUSE_VOL=1 NK_RUN="$W/run.txt" QEMU_EXTRA="-semihosting-config enable=on,target=native" \
	python3 "$R/nanokern/tests/nk_osx.py" "$D/iOS/macosx.bin" "$E" "$W/emu" "w:saved for the iPod@1800" 60 >"$W/run.log" 2>&1 || true
grep -q "checkpoint: .*warm.nkc: .* pages" "$W/emu/log.txt" 2>/dev/null || { tail -20 "$W/emu/log.txt" 2>/dev/null; echo "STOPPED: the Mac was not saved"; exit 1; }
[ "$(head -c 8 "$W/warm.nkc")" = "NKCKPT01" ] || { echo "STOPPED: warm.nkc is not a saved program"; exit 1; }
# nothing of this computer's in it: its home folder, the login name (the
# Mac's own /Users/fbob is in its RAM, as in ram.img: not this computer's)
LOGIN=$(id -un)
if LC_ALL=C grep -a -q -e "$HOME" -e "$LOGIN" "$W/warm.nkc"; then
	echo "STOPPED: a local path or the login name is in warm.nkc"; exit 1
fi
cp "$W/warm.nkc" "$D/MacOSX/warm.nkc"
python3 - "$D/MacOSX/run.txt" <<'PY'
import sys
p = sys.argv[1]
L = open(p).read().splitlines()
i = next((k for k, l in enumerate(L) if l.startswith("nanokern title")), len(L))
L.insert(i, "nanokern resume /MacOSX/warm.nkc")
open(p, "w").write("\n".join(L) + "\n")
PY
( cd "$KIT" && find iPod -type f | sort | while read -r f; do shasum -a 256 "$f"; done > SHA256SUMS.txt )
grep "checkpoint: " "$W/emu/log.txt" | sed 's/^/make-macosx-warm: /'
rm -rf "$W"
echo "make-macosx-warm: $KIT ($(du -sh "$D" | cut -f1)), $(wc -l < "$KIT/SHA256SUMS.txt" | tr -d ' ') files"
