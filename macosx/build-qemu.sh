#!/bin/sh
# SPDX-License-Identifier: MIT
# Builds QEMU 9.2.4's PowerPC Mac (qemu-system-ppc: mac99) with our changes
# (macosx/qemu), for the iPod and for this computer.
#
#   sh macosx/build-qemu.sh OUT_DIR           both
#   sh macosx/build-qemu.sh --host OUT_DIR    only this computer's
#
# This computer's (OUT_DIR/host: qemu-system-ppc, qemu-img, qemu-io) starts
# Mac OS X and saves it running (macosx/make-macosx-image.py); the iPod's
# (OUT_DIR/qemu-system-ppc, with its firmware: openbios-ppc, qemu_vga.ndrv,
# vgabios-stdvga.bin) restores that save under nanokern. Both are the same
# source, so the iPod's QEMU reads what this computer's wrote.
#
# Needs, for this computer's: a C compiler, glib, pixman, ninja, pkg-config
# and python3 with its venv module (a Mac: xcode-select
# --install, then brew install glib pixman ninja pkg-config; Debian, Ubuntu:
# sudo apt install build-essential libglib2.0-dev libpixman-1-dev
# ninja-build pkg-config python3-venv). QEMU brings its own meson; its
# configure's distlib (and tomli, before python 3.11) come from PyPI.
# For the iPod's, also TempleOS's iPod compiler and libraries first
# (sh templeos/build-qemu.sh: TOS_WORK/cross), the Arm GNU toolchain and
# build/font8x8.h (make os-tiles).
# The QEMU source comes from download.qemu.org into MACOSX_DL (default
# TOS_DL, else ~/Documents/nano7-os/dl), checked against its SHA-256;
# the build is in MACOSX_WORK (default build/macosx-qemu).
#
# Our changes over TempleOS's QEMU patch (qemu/qemu-9.2.4-nano.patch, the
# iPod's display, the same as templeos/qemu's): qemu/qemu-9.2.4-ppc.patch
# (getrandom without waiting, a hook for the sampling profiler, the
# decrementer re-armed right after a restore, -global
# migration.x-ignore-shared for nanokern's guest RAM file, the ADB mouse's
# moves and clicks kept in order, none lost when the Mac reads CUDA's
# packets slowly, CUDA's packets paced (Mac OS X keeps only 8 for its work
# loop and drops the rest on a slow Mac), each mouse packet carrying the
# moves after it that go the same way, the Mac's time optionally slower
# than real time (NANO_TB_DILATE), the figures for the display's load
# readout, a CUDA watchdog that restarts input held up by a transfer the
# Mac never finishes, Mac OS X's interrupt on/off (mtmsr) without leaving
# the translated code, the jump cache kept for the kernel when only the
# user TLB is flushed, timebase reads without 64-bit divisions, no big lock
# for a PowerPC MSR write with nothing pending, the user's and the
# kernel's TLBs kept across Mac OS X's segment register switches and
# flushed only where a segment changed, a tlbie flushing only its own
# congruence class, the jump cache cleared by a counter, a short list of
# the screen's pages for the display's dirty tracking, TCG's liveness pass
# syncing only the globals that can need it, each guest memory access a
# call to a small routine shared by all accesses of its kind). The
# display (qemu/nano-display.c with nano-display-timing.patch and
# nano-display-mac.patch, qemu/nano-ui.c) has the Mac's way of using the
# iPod's screen when NANO_MAC is set: the trackpad, the zoom, the warm-up,
# the load readout.
#
# The iPod's QEMU has no NEON: the iPod's CPU is a Cortex-A5 r0p0 (MIDR
# 410fc050), and Arm's errata notice for the A5 r0 (ARM-EPM-025157) has
# 741950, "Data hazards between non-NEON FP and certain NEON instructions
# can deadlock the processor", with no workaround: a build with NEON froze
# the iPod whole. nanokern tells programs there is no NEON (hwcap.h), so
# QEMU's code generator does not use it either. QEMU's busiest functions
# come first and together (qemu/hot-functions.txt, from a run in NanoEmu
# with the iPod's caches modelled: qemu/hotorder.py over
# nanokern/tests/nanocache.c's counts), so fewer of their lines fall out of
# the iPod's 32 KB cache.
set -eu
HOST_ONLY=0
[ "${1:-}" = --host ] && { HOST_ONLY=1; shift; }
[ $# = 1 ] || { sed -n '3,9p' "$0"; exit 2; }
R=$(cd "$(dirname "$0")/.." && pwd)
H="$R/macosx/qemu"
mkdir -p "$1"; OUT=$(cd "$1" && pwd)
DL=${MACOSX_DL:-${TOS_DL:-$HOME/Documents/nano7-os/dl}}
W=${MACOSX_WORK:-$R/build/macosx-qemu}
mkdir -p "$DL/qemu" "$W"
sha256() { python3 -I -c 'import hashlib, sys
h = hashlib.sha256()
with open(sys.argv[1], "rb") as f:
    for b in iter(lambda: f.read(1 << 20), b""):
        h.update(b)
print(h.hexdigest())' "$1"; }
f="$DL/qemu/qemu-9.2.4.tar.xz"
if [ ! -f "$f" ]; then
	echo "build-qemu: downloading QEMU 9.2.4"
	curl -sfL -o "$f.part" https://download.qemu.org/qemu-9.2.4.tar.xz || { echo "STOPPED: could not download QEMU"; exit 1; }
	mv "$f.part" "$f"
fi
[ "$(sha256 "$f")" = f3cc1c4eabfdb288218ac3e33763dbe9e276d8bc890b867a2335d58de2ddd39a ] ||
	{ echo "STOPPED: $f is not QEMU 9.2.4 as released (its SHA-256 differs)"; exit 1; }
# python for QEMU's configure: 3.8 or later with venv, in a venv of its own
# here with distlib (and tomli before 3.11), the wheels from PyPI checked
# against their SHA-256 and installed without pip looking anything up
PY0=${MACOSX_PYTHON:-}
if [ -z "$PY0" ]; then
	for p in python3.14 python3.13 python3.12 python3.11 python3 python3.10 python3.9 python3.8; do
		if command -v "$p" >/dev/null && "$p" -c 'import sys, venv, ensurepip; sys.exit(sys.version_info < (3, 8))' 2>/dev/null; then PY0=$(command -v "$p"); break; fi
	done
fi
[ -n "$PY0" ] || { echo "STOPPED: no python3 3.8 or later with venv (a Mac: xcode-select --install; Debian, Ubuntu: sudo apt install python3-venv)"; exit 1; }
mkdir -p "$DL/python"
wheel() { # FILE URL SHA256
	w="$DL/python/$1"
	if [ ! -f "$w" ]; then
		curl -sfL -o "$w.part" "$2" || { echo "STOPPED: could not download $1"; exit 1; }
		mv "$w.part" "$w"
	fi
	[ "$(sha256 "$w")" = "$3" ] || { echo "STOPPED: $w is not the wheel this was built with"; exit 1; }
}
wheel distlib-0.4.5-py2.py3-none-any.whl https://files.pythonhosted.org/packages/1d/d5/c1a09b870fda9602ec8fd697dbf9db64c326221326739df18e40dc3c8e25/distlib-0.4.5-py2.py3-none-any.whl 5ecb9de421959c555a9c322614685c4584c5875030047663ae54042ffca80a61
WHEELS="$DL/python/distlib-0.4.5-py2.py3-none-any.whl"
if ! "$PY0" -c 'import tomllib' 2>/dev/null; then
	wheel tomli-2.2.1-py3-none-any.whl https://files.pythonhosted.org/packages/6e/c2/61d3e0f47e2b74ef40a68b9e6ad5984f6241a942f7cd3bbfbdbd03861ea9/tomli-2.2.1-py3-none-any.whl cb55c73c5f4408779d0cf3eef9f762b9c9f147a77de7b258bef0a5628adc85cc
	WHEELS="$WHEELS $DL/python/tomli-2.2.1-py3-none-any.whl"
fi
PY="$W/py/bin/python"
if ! "$PY" -c 'import distlib' 2>/dev/null; then
	rm -rf "$W/py"
	"$PY0" -m venv "$W/py" && "$PY" -m pip install -q --no-index --no-deps $WHEELS >/dev/null ||
		{ echo "STOPPED: a python for QEMU's configure (in $W/py)"; exit 1; }
fi
for t in ninja pkg-config; do command -v $t >/dev/null || { echo "STOPPED: no $t (a Mac: brew install glib pixman ninja pkg-config)"; exit 1; }; done
for p in glib-2.0 pixman-1; do pkg-config --exists $p || { echo "STOPPED: no $p for this computer (a Mac: brew install glib pixman; Debian, Ubuntu: libglib2.0-dev libpixman-1-dev)"; exit 1; }; done

# ---- the source: QEMU 9.2.4 as released, our patches, the display ----
Q="$W/qemu-9.2.4"
STAMP=$(cat "$H/qemu-9.2.4-nano.patch" "$H/qemu-9.2.4-ppc.patch" | python3 -I -c 'import hashlib, sys; print(hashlib.sha1(sys.stdin.buffer.read()).hexdigest()[:16])')
if [ ! -f "$Q/.ppc-applied" ] || [ "$(cat "$Q/.ppc-applied")" != "$STAMP" ]; then
	rm -rf "$Q" "$W/b-arm" "$W/b-host"
	tar -xJf "$f" -C "$W"
	( cd "$Q" && patch -s -p1 < "$H/qemu-9.2.4-nano.patch" && patch -s -p1 < "$H/qemu-9.2.4-ppc.patch" ) || { echo "STOPPED: our patches do not apply"; exit 1; }
	printf '# a Mac for Mac OS X: mac99 (NewWorld)\nCONFIG_MAC_NEWWORLD=y\nCONFIG_MAC_OLDWORLD=y\nCONFIG_VGA_PCI=y\n' \
		> "$Q/configs/devices/ppc-softmmu/nano.mak"
	echo "$STAMP" > "$Q/.ppc-applied"
fi
put() { cmp -s "$1" "$2" || cp "$1" "$2"; }
cp "$H/nano-display.c" "$W/nano.c.new"
( cd "$W" && patch -s nano.c.new < "$H/nano-display-timing.patch" && patch -s nano.c.new < "$H/nano-display-mac.patch" ) ||
	{ echo "STOPPED: the display's patches do not apply"; exit 1; }
put "$W/nano.c.new" "$Q/ui/nano.c"
put "$H/nano-ui.c" "$Q/ui/nano-ui.c"
put "$H/nano-ui.h" "$Q/ui/nano-ui.h"
put "$H/nano-pv.c" "$Q/hw/display/nano-pv.c"
put "$H/nano-prof.c" "$Q/ui/nano-prof.c"
if [ -f "$R/build/font8x8.h" ]; then
	put "$R/build/font8x8.h" "$Q/ui/font8x8.h"	# the kernel's 8 x 8 font (GPL-2.0), for the iPod's screen
elif [ $HOST_ONLY = 1 ]; then
	# this computer's QEMU never draws on an iPod's screen: a blank font
	# lets the display compile where it is built (Linux) without the kernel's
	[ -f "$Q/ui/font8x8.h" ] || printf 'static const unsigned char font8x8[2048] = { 0 };\n' > "$Q/ui/font8x8.h"
else
	echo "STOPPED: no build/font8x8.h (make os-tiles first)"; exit 1
fi
QCONF="--target-list=ppc-softmmu --without-default-features --without-default-devices --with-devices-ppc=nano
	--enable-tcg --enable-pixman --disable-docs --disable-werror --python=$PY"

# ---- for the iPod ----
if [ $HOST_ONLY = 0 ]; then
	C="${TOS_WORK:-$HOME/Documents/nano7-os/templeos-work}/cross"
	[ -x "$C/cc" ] && [ -f "$C/prefix/lib/libglib-2.0.a" ] || { echo "STOPPED: no TempleOS build in $C (sh templeos/build-qemu.sh first)"; exit 1; }
	LLVM=${LLVM_BIN:-/opt/homebrew/opt/llvm/bin}
	[ -x "$LLVM/llvm-strip" ] || LLVM=$(dirname "$(command -v llvm-strip)")
	BA="$W/b-arm"
	if [ ! -f "$BA/build.ninja" ]; then
		mkdir -p "$BA"
		# shellcheck disable=SC2086
		( cd "$BA" && PKG_CONFIG=pkg-config PKG_CONFIG_LIBDIR="$C/prefix/lib/pkgconfig" "$Q/configure" --cross-prefix=arm-none-eabi- \
			--cc="$C/cc" --disable-pie --host-cc=cc --static --extra-cflags="-ffunction-sections -ffile-prefix-map=$W/=" \
			--extra-ldflags="-Wl,--symbol-ordering-file=$H/hot-functions.txt -Wl,--no-warn-symbol-ordering" \
			$QCONF >configure.log 2>&1 ) || { tail -20 "$BA/configure.log"; echo "STOPPED: QEMU configure (iPod)"; exit 1; }
	fi
	PKG_CONFIG_LIBDIR="$C/prefix/lib/pkgconfig" ninja -C "$BA" qemu-system-ppc >"$W/arm.log" 2>&1 ||
		{ grep -A12 FAILED "$W/arm.log" | head -40; echo "STOPPED: QEMU (iPod)"; exit 1; }
	rm -f "$OUT/qemu-system-ppc" "$OUT/qemu-system-ppc.debug"
	cp "$BA/qemu-system-ppc" "$OUT/qemu-system-ppc.debug"	# for the profiler's addresses
	cp "$BA/qemu-system-ppc" "$OUT/qemu-system-ppc"
	"$LLVM/llvm-strip" "$OUT/qemu-system-ppc"
	echo "build-qemu: QEMU for the iPod"
fi

# ---- the firmware (the same for both) ----
for fw in openbios-ppc qemu_vga.ndrv vgabios-stdvga.bin; do cp "$Q/pc-bios/$fw" "$OUT/$fw"; done
# the Mac's video driver offers the iPod's shape, 1080 x 600 (Mac OS X needs
# 600 lines): its table of EDID established timings (QemuMacDrivers'
# QemuEdid.c) has 640 x 480 for byte 35 bit 5, the one 640 x 480 QEMU's EDID
# sets; that entry becomes 1080 x 600
python3 -I - "$OUT/qemu_vga.ndrv" <<'PY' || { echo "STOPPED: qemu_vga.ndrv is not the one this knows"; exit 1; }
import struct, sys
p = sys.argv[1]; b = bytearray(open(p, "rb").read()); t = 16612
ok = [(800, 600), (800, 600), (640, 480), (640, 480), (640, 480), (640, 480), (720, 400), (720, 400)]
if [struct.unpack(">II", b[t + k * 8:t + k * 8 + 8]) for k in range(8)] != ok: sys.exit(1)
b[t + 40:t + 48] = struct.pack(">II", 1080, 600); open(p, "wb").write(b)
PY

# ---- for this computer: the same QEMU, and the disk tools ----
if [ ! -f "$W/b-host/build.ninja" ]; then
	mkdir -p "$W/b-host"
	# shellcheck disable=SC2086
	( cd "$W/b-host" && unset PKG_CONFIG_LIBDIR && "$Q/configure" $QCONF --enable-tools >configure.log 2>&1 ) ||
		{ tail -20 "$W/b-host/configure.log"; echo "STOPPED: QEMU configure (this computer)"; exit 1; }
fi
( unset PKG_CONFIG_LIBDIR; ninja -C "$W/b-host" qemu-system-ppc qemu-img qemu-io >"$W/host.log" 2>&1 ) ||
	{ grep -A8 FAILED "$W/host.log" | head -30; echo "STOPPED: QEMU (this computer)"; exit 1; }
mkdir -p "$OUT/host"
for t in qemu-system-ppc qemu-img qemu-io; do rm -f "$OUT/host/$t"; cp "$W/b-host/$t" "$OUT/host/$t"; done
echo "build-qemu: $OUT: $([ $HOST_ONLY = 0 ] && echo "qemu-system-ppc for the iPod, ")its firmware, host/ (qemu-system-ppc, qemu-img, qemu-io)"
