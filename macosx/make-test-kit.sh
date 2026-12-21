#!/bin/sh
# SPDX-License-Identifier: MIT
# Makes a complete Mac OS X kit from a saved Mac, for tests in NanoEmu and
# on your own iPod: Mac OS X 10.1 in QEMU (qemu-system-ppc, mac99) on
# nanokern, OSoniPodNano's own small kernel (no Linux), from its own Home
# tile. It holds Apple's Mac OS X (the disk and the saved RAM), so keep it
# to yourself: the public kit (kit/make-macosx-kit.sh) has none of it and
# makes it on each computer (macosx/make-macosx-image.sh).
#   sh macosx/make-test-kit.sh KIT_DIR QEMU_OUT STATE_DIR BASE_QCOW2 TILE_DIR
# QEMU_OUT: macosx/build-qemu.sh's output (qemu-system-ppc and its
# firmware); STATE_DIR: the saved Mac (macosx/make-macosx-image.py's
# OUT_DIR: ram.img, dev.state, disk.qcow2, cuda-ring.txt, and lists of
# changes to make to them, kernel-patches.txt and disk-patches.txt, empty
# for the builder's); BASE_QCOW2: the Mac's base disk (disk.qcow2's backing
# file, copied as cheetah.qcow2: MacOSPuma.img); TILE_DIR: the Mac OS X
# tile's folder from NanoApps' tools/build_apps.py (manifest.napp,
# app.hbapp, icon.bin; nanoapps/tiles.patch).
# nanokern is built here (nanokern/build.sh) and packed with the shim and
# device tree of the Linux build (SHIM and DTB, default build/shim.bin and
# build/os/os-off.dtb: make os-tiles).
set -eu
[ $# = 5 ] || { sed -n '3,20p' "$0"; exit 2; }
R=$(cd "$(dirname "$0")/.." && pwd)
KIT=$1; Q=$2; S=$3; BASE=$4; TILE=$5
SHIM=${SHIM:-$R/build/shim.bin}
DTB=${DTB:-$R/build/os/os-off.dtb}
for f in "$Q/qemu-system-ppc" "$Q/openbios-ppc" "$Q/qemu_vga.ndrv" "$Q/vgabios-stdvga.bin" "$S/ram.img" "$S/dev.state" \
	"$S/disk.qcow2" "$BASE" "$TILE/manifest.napp" "$TILE/app.hbapp" "$TILE/icon.bin" "$SHIM" "$DTB"; do
	[ -f "$f" ] || { echo "STOPPED: no $f"; exit 1; }
done
mkdir -p "$KIT"; KIT=$(cd "$KIT" && pwd)
N="$KIT/build-nanokern"
sh "$R/nanokern/build.sh" "$N" >/dev/null
python3 "$R/pack_linux.py" "$SHIM" "$N/nanokern.bin" "$DTB" "$N/macosx.bin" >/dev/null
D="$KIT/iPod"
rm -rf "$D"
mkdir -p "$D/iOS" "$D/MacOSX" "$D/Apps/MacOSX.nanoapp"
cp "$N/macosx.bin" "$D/iOS/macosx.bin"
for f in qemu-system-ppc openbios-ppc qemu_vga.ndrv vgabios-stdvga.bin; do cp "$Q/$f" "$D/MacOSX/$f"; done
# the big files as APFS clones where it can (instant, no space until
# changed), else copied
for f in ram.img dev.state disk.qcow2; do cp -c "$S/$f" "$D/MacOSX/$f" 2>/dev/null || cp "$S/$f" "$D/MacOSX/$f"; done
# Mac OS X 10.0's IOHIDSystem::relativePointerEvent (mach_kernel 0x218194,
# in the saved RAM at the same address) holds a mouse move back until the
# next screen refresh and scales what it held by the refresh time over the
# time since the last move: on a slow Mac (late refreshes) moves shrink,
# grow, or wait for the next one. Two branches make every move go to the
# pointer as it comes, one pixel a count: past the holding (+0x194, to
# +0x1e4) and past the scaling (+0x220, to +0x254). The bytes are checked
# first: another saved Mac stops here. A saved Mac of another version
# (10.1: IOHIDSystem is a kext, loaded where kextd put it) brings its own
# list, STATE_DIR/kernel-patches.txt: "RAM_OFFSET OLD NEW" a line
python3 - "$D/MacOSX/ram.img" "$S/kernel-patches.txt" <<'PY' || { echo "STOPPED: the saved Mac's kernel is not the one this knows"; exit 1; }
import os, sys
img, kp = sys.argv[1], sys.argv[2]
if os.path.exists(kp):
    P = [(int(a, 16), o, n) for a, o, n in (l.split() for l in open(kp) if l.strip() and not l.startswith("#"))]
else:
    F = 0x218194
    P = [(F + 0x194, "817f0004", "48000050"), (F + 0x220, "40800034", "48000034")]
f = open(img, "r+b")
for a, old, new in P:
    f.seek(a)
    if f.read(4).hex() != old: sys.exit(1)
for a, old, new in P:
    f.seek(a); f.write(bytes.fromhex(new))
f.close()
PY
# the saved Mac's AppleCuda object (its vtable, mach_kernel __vt_9AppleCuda,
# at physical 0x975c00): QEMU paces the mouse and keys by its ring of 8
# (NANO_CUDA_RING in run.txt, hw/misc/macio/cuda.c). Another version's
# STATE_DIR/cuda-ring.txt says where ("PA:VTABLE:IN"). Checked here too
RING=$(cat "$S/cuda-ring.txt" 2>/dev/null || echo 0x975c00:0x2d48d4)
python3 - "$D/MacOSX/ram.img" "$RING" <<'PY' || { echo "STOPPED: the saved Mac's AppleCuda is not where this expects it"; exit 1; }
import sys
pa, vt = (int(v, 16) for v in sys.argv[2].split(":")[:2])
f = open(sys.argv[1], "rb"); f.seek(pa)
if int.from_bytes(f.read(4), "big") != vt: sys.exit(1)
PY
cp -c "$BASE" "$D/MacOSX/cheetah.qcow2" 2>/dev/null || cp "$BASE" "$D/MacOSX/cheetah.qcow2"
# a saved Mac's changes to its system files on the disk too
# (STATE_DIR/disk-patches.txt, "DISK_OFFSET OLD NEW" a line, as
# kernel-patches.txt for its RAM: the same code, read again from the disk if
# the Mac ever drops it from its RAM), written into the kit's disk.qcow2
# with this computer's qemu-io (its base, cheetah.qcow2, stays as copied);
# each word is checked first
if [ -f "$S/disk-patches.txt" ]; then
	python3 - "$D/MacOSX/disk.qcow2" "$S/disk-patches.txt" <<'PY' || { echo "STOPPED: the saved Mac's disk is not the one this knows"; exit 1; }
import os, re, subprocess, sys, tempfile
img, dp = sys.argv[1], sys.argv[2]
P = [(int(a, 16), o, n) for a, o, n in (l.split() for l in open(dp) if l.strip() and not l.startswith("#"))]
def io(*c):
    return subprocess.run(["qemu-io", "-f", "qcow2"] + [a for x in c for a in ("-c", x)] + [img], capture_output=True, text=True, check=True).stdout
for a, old, new in P:
    got = "".join(re.findall(r"^[0-9a-f]+:\s+((?:[0-9a-f]{2} ){4})", io("read -v %d 4" % a), re.M)).replace(" ", "")
    if got != old: sys.exit(1)
with tempfile.TemporaryDirectory() as t:
    for a, old, new in P:
        p = os.path.join(t, "w"); open(p, "wb").write(bytes.fromhex(new))
        io("write -s %s %d 4" % (p, a))
        if "".join(re.findall(r"^[0-9a-f]+:\s+((?:[0-9a-f]{2} ){4})", io("read -v %d 4" % a), re.M)).replace(" ", "") != new: sys.exit(1)
PY
fi
for f in manifest.napp app.hbapp icon.bin; do cp "$TILE/$f" "$D/Apps/MacOSX.nanoapp/$f"; done
# the machine as it was saved (ramfile-state.py), its RAM from ram.img
# (pages read from the flash when the Mac touches them), the disk's changes
# in RAM (snapshot=on: Mac OS X starts the same every time), the iPod's
# screen with the Mac's way of using it, a 64 MB translation cache (opening
# a Finder window runs about 90,000 blocks: at 24 MB the cache filled and
# was translated again 5 times over; at a quarter of NanoEmu's speed the
# Applications window took 292 s with 24 MB, 219 s with 48, 217 with 64,
# 220 with 96; pages not in use are never in RAM, nanokern compresses
# cold ones), and the
# Mac's time six times slower than the iPod's (NANO_TB_DILATE, hw/ppc/ppc.c):
# the iPod runs QEMU 3 to 8 times slower than NanoEmu shows (TempleOS: 8 fps
# in NanoEmu, 1 on the iPod), where the Mac's 100 Hz clock work alone takes
# the whole CPU (NanoEmu at -icount shift=5: 0% idle, the pointer never
# moved); dilated 4 or 8 times the same Mac was 47% and 62% idle. And a
# warm-up after the restore (NANO_WARMUP, templeos/qemu/nano-ui.c): behind a
# "getting ready" screen the display opens and closes each menu, a Finder
# window and the right-click menu once, each step waiting for the iPod's CPU
# to rest, so these are translated and paged in before the first touch (the
# first time each took 20 to 40 s on the iPod, the second 3)
# The profiler (nanokern/prof.c, "nanokern prof": where the iPod's CPU
# spends its time, at the end of the load readout) is off: the two kits
# that had it on froze the iPod whole (with another change, not told apart
# since), and kits without it never did
sed "s/@CUDA_RING@/$RING/" "$R/macosx/run.txt.in" > "$D/MacOSX/run.txt"
# the saved Mac's RAM size (Mac OS X 10.4 needs 256 MB), and its own lines
# for run.txt (STATE_DIR/run-extra.txt: 10.4's warm-up keys)
MB=$(( $(wc -c < "$S/ram.img") / 1048576 ))
sed -i.bak -e "/^-m\$/{n;s/^128\$/$MB/;}" -e "s/size=128M,/size=${MB}M,/" "$D/MacOSX/run.txt" && rm -f "$D/MacOSX/run.txt.bak"
if [ -f "$S/run-extra.txt" ]; then
	grep -v '^nanokern title' "$D/MacOSX/run.txt" > "$D/MacOSX/run.txt.new"
	cat "$S/run-extra.txt" >> "$D/MacOSX/run.txt.new"
	grep '^nanokern title' "$D/MacOSX/run.txt" >> "$D/MacOSX/run.txt.new"
	mv "$D/MacOSX/run.txt.new" "$D/MacOSX/run.txt"
fi
# the kit's own name in its copy script: its record of what it replaced
sed "s/^NAME=macosx-[^a-z0-9-]*.*\$/NAME=$(basename "$KIT")/" "$R/kit/copy-macosx.sh" > "$KIT/copy-macosx.sh"
grep -q "^NAME=$(basename "$KIT")\$" "$KIT/copy-macosx.sh" || { echo "STOPPED: copy-macosx.sh has no NAME line to set"; exit 1; }
cp "$R/kit/eject-ipod.sh" "$KIT/eject-ipod.sh"
cp "$R/kit/macosx-README.txt" "$KIT/README.txt"
# nothing from this computer's paths or login in what goes to the iPod
LOGIN=$(id -un)
if grep -rl -e "/Users/" -e "$LOGIN" "$D/iOS" "$D/MacOSX/run.txt" "$D/MacOSX/qemu-system-ppc" "$D/Apps" 2>/dev/null; then
	echo "STOPPED: a local path or the login name is in the files above"; exit 1
fi
( cd "$KIT" && find iPod -type f | sort | while read -r f; do shasum -a 256 "$f"; done > SHA256SUMS.txt )
rm -rf "$N"
echo "make-test-kit: $KIT ($(du -sh "$D" | cut -f1)), $(wc -l < "$KIT/SHA256SUMS.txt" | tr -d ' ') files"
