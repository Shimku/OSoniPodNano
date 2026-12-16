#!/bin/sh
# SPDX-License-Identifier: MIT
# Builds QEMU 9.2.4's x86-64 PC (qemu-system-x86_64) for the iPod nano's
# Linux, with what TempleOS needs and nothing else, and the iPod's own
# display (templeos/qemu: the screen, touch, buttons and an on-screen
# keyboard). Static, musl, ARMv7-A, as the OS tiles' programs (tools/musl-cc,
# build/sysroot: run make os-tiles first). Also builds the same QEMU for
# this computer (templeos/mkstate.sh makes TempleOS's saved state with it).
#   sh templeos/build-qemu.sh OUT_DIR
# Sources (checked against SHA256 below) are taken from TOS_DL (default
# ~/Documents/nano7-os/dl: qemu/ and qemu-deps/) or downloaded there.
# Needs: the Arm GNU toolchain on the PATH (arm-none-eabi-*), python3.11 or
# later with meson and distlib (TOS_PYTHON, default the first python3.1x
# that has them), ninja, pkg-config; for the computer's own QEMU glib and
# pixman (Homebrew: brew install glib pixman).
#
# QEMU 9.2 is the last QEMU that runs 64-bit guests on 32-bit hosts (10.0
# took that out), and TempleOS is 64-bit only: there is no ARM TempleOS.
set -eu
[ $# = 1 ] || { sed -n '3,15p' "$0"; exit 2; }
R=$(cd "$(dirname "$0")/.." && pwd)
H="$R/templeos"
mkdir -p "$1"; OUT=$(cd "$1" && pwd)
W=${TOS_WORK:-$HOME/Documents/nano7-os/templeos-work}/cross
DL=${TOS_DL:-$HOME/Documents/nano7-os/dl}
SYSROOT=${SYSROOT:-$R/build/sysroot}
[ -f "$SYSROOT/lib/libc.a" ] || { echo "STOPPED: no musl in $SYSROOT (make os-tiles first)"; exit 1; }
command -v arm-none-eabi-gcc >/dev/null || { echo "STOPPED: arm-none-eabi-gcc not on the PATH (source ~/nano7/env.sh)"; exit 1; }
PY=${TOS_PYTHON:-}
if [ -z "$PY" ]; then
	for p in "${TOS_WORK:-$HOME/Documents/nano7-os/templeos-work}/py311/bin/python" python3.13 python3.12 python3.11; do
		if command -v "$p" >/dev/null && "$p" -c 'import tomllib, distlib, mesonbuild' 2>/dev/null; then PY=$(command -v "$p"); break; fi
	done
fi
[ -n "$PY" ] || { echo "STOPPED: no python3.11+ with meson and distlib (python3.11 -m venv V; V/bin/pip install meson distlib; TOS_PYTHON=V/bin/python)"; exit 1; }
MESON="$PY -m mesonbuild.mesonmain"
mkdir -p "$W" "$DL/qemu" "$DL/qemu-deps"

# ---- sources ----
get() { # DIR FILE URL SHA256
	f="$DL/$1/$2"
	if [ ! -f "$f" ]; then
		curl -sfL -o "$f.part" "$3" || { echo "STOPPED: could not download $3"; exit 1; }
		mv "$f.part" "$f"
	fi
	s=$(shasum -a 256 "$f" | cut -d' ' -f1)
	[ "$s" = "$4" ] || { echo "STOPPED: $f is not the file this was built with ($s)"; exit 1; }
}
get qemu qemu-9.2.4.tar.xz https://download.qemu.org/qemu-9.2.4.tar.xz f3cc1c4eabfdb288218ac3e33763dbe9e276d8bc890b867a2335d58de2ddd39a
get qemu-deps zlib-1.3.1.tar.gz https://zlib.net/fossils/zlib-1.3.1.tar.gz 9a93b2b7dfdac77ceba5a558a580e74667dd6fede4585b91eefb60f03b72df23
get qemu-deps pixman-0.44.2.tar.gz https://www.cairographics.org/releases/pixman-0.44.2.tar.gz 6349061ce1a338ab6952b92194d1b0377472244208d47ff25bef86fc71973466
get qemu-deps glib-2.82.5.tar.xz https://download.gnome.org/sources/glib/2.82/glib-2.82.5.tar.xz 05c2031f9bdf6b5aba7a06ca84f0b4aced28b19bf1b50c6ab25cc675277cbc3f

# ---- the iPod's compiler: clang for ARM Linux with musl (static, ARMv7-A,
# soft float, as tools/musl-cc and build/sysroot). Not the bare-metal GCC
# itself: its thread model is "single", so __thread was one variable shared
# by every thread (emulated TLS), and QEMU's vCPU thread saw the main
# thread's lock as its own (assertion in bql_lock_impl, NanoEmu, 13 Dec).
# clang gives real thread-local storage, which musl sets up. softfp: musl's
# calling convention (floats in integer registers) with the Cortex-A5's VFP
# (VFPv4-D16; no NEON) for the arithmetic, and libffi's VFP code assembles.
# Division helpers come from the Arm toolchain's libgcc; __clear_cache does
# not (the bare-metal libgcc's does nothing): qemu/nano-cacheflush.c, linked
# first, flushes the caches through Linux for QEMU's generated code.
P="$W/prefix"
mkdir -p "$P/lib/pkgconfig" "$P/include"
LLVM=${LLVM_BIN:-/opt/homebrew/opt/llvm/bin}
[ -x "$LLVM/clang" ] || LLVM=$(dirname "$(command -v clang)")
command -v ld.lld >/dev/null || [ -x "$LLVM/ld.lld" ] || { echo "STOPPED: no ld.lld (brew install lld)"; exit 1; }
RES=$("$LLVM/clang" -print-resource-dir)
LIBGCC=$(arm-none-eabi-gcc -march=armv7-a -marm -mfloat-abi=soft -print-libgcc-file-name)
# (-ffile-prefix-map: source paths in QEMU's messages relative to this
# folder, not this computer's own folders)
cat > "$W/cc" <<EOF
#!/bin/sh
F="--target=armv7a-unknown-linux-musleabi -march=armv7-a -mtune=cortex-a5 -mfloat-abi=softfp -mfpu=vfpv3-d16 -nostdinc -isystem $SYSROOT/include -isystem $RES/include -I$P/include -ffile-prefix-map=$W/="
for a; do case "\$a" in -c|-S|-E|-M|-MM) exec "$LLVM/clang" \$F "\$@" ;; esac; done
exec "$LLVM/clang" \$F -fuse-ld=lld -static -nostdlib $SYSROOT/lib/crt1.o $SYSROOT/lib/crti.o "\$@" $W/nano-cacheflush.o \\
	-L$P/lib -L$SYSROOT/lib -Wl,--start-group -lc $LIBGCC -Wl,--end-group $SYSROOT/lib/crtn.o
EOF
chmod 755 "$W/cc"
"$W/cc" -O2 -marm -c "$H/qemu/nano-cacheflush.c" -o "$W/nano-cacheflush.o" || { echo "STOPPED: nano-cacheflush.c"; exit 1; }
cat > "$W/cross.txt" <<EOF
[binaries]
c = '$W/cc'
ar = '$LLVM/llvm-ar'
ranlib = '$LLVM/llvm-ranlib'
strip = '$LLVM/llvm-strip'
pkg-config = 'pkg-config'

[built-in options]
default_library = 'static'

[properties]
needs_exe_wrapper = true
pkg_config_libdir = '$P/lib/pkgconfig'
# glib's checks that would run a program (they cannot here): musl's answers
growing_stack = false
have_c99_vsnprintf = true
have_c99_snprintf = true
have_unix98_printf = true
va_val_copy = true
have_proc_self_cmdline = true

[host_machine]
system = 'linux'
cpu_family = 'arm'
cpu = 'armv7'
endian = 'little'
EOF
export PKG_CONFIG_LIBDIR="$P/lib/pkgconfig"
unset PKG_CONFIG_PATH

# ---- zlib ----
if [ ! -f "$P/lib/libz.a" ]; then
	rm -rf "$W/zlib-1.3.1"
	tar -xzf "$DL/qemu-deps/zlib-1.3.1.tar.gz" -C "$W"
	( cd "$W/zlib-1.3.1" && CHOST=arm-linux CC="$W/cc" AR="$LLVM/llvm-ar" RANLIB="$LLVM/llvm-ranlib" \
		./configure --static --prefix="$P" >/dev/null && make -s libz.a >/dev/null && make -s install >/dev/null )
	echo "build-qemu: zlib"
fi

# ---- pixman (QEMU's display surfaces) ----
if [ ! -f "$P/lib/libpixman-1.a" ]; then
	rm -rf "$W/pixman-0.44.2" "$W/b-pixman"
	tar -xzf "$DL/qemu-deps/pixman-0.44.2.tar.gz" -C "$W"
	$MESON setup "$W/b-pixman" "$W/pixman-0.44.2" --cross-file "$W/cross.txt" --prefix "$P" --buildtype release \
		-Dtests=disabled -Ddemos=disabled -Dgtk=disabled -Dlibpng=disabled -Dopenmp=disabled \
		-Dneon=disabled -Da64-neon=disabled -Dmips-dspr2=disabled -Drvv=disabled >"$W/pixman.log" 2>&1 &&
		ninja -C "$W/b-pixman" install >>"$W/pixman.log" 2>&1 || { tail -20 "$W/pixman.log"; echo "STOPPED: pixman"; exit 1; }
	echo "build-qemu: pixman"
fi

# ---- glib (with pcre2 and libffi, glib's own subprojects, downloaded by meson) ----
if [ ! -f "$P/lib/libglib-2.0.a" ]; then
	rm -rf "$W/b-glib"
	[ -d "$W/glib-2.82.5" ] || tar -xJf "$DL/qemu-deps/glib-2.82.5.tar.xz" -C "$W"
	# pcre2 10.42 is pinned by its wrap's SHA-256; libffi's wrap follows a
	# branch, so it is pinned here to the commit the iPod's QEMU was built
	# with (meson's libffi port, 24 April 2026)
	sed -e 's/^revision=meson$/revision=83d0cfd00d7d37af4b4349511d29f1f0512621b3/' -e '/^depth=1$/d' \
		"$W/glib-2.82.5/subprojects/libffi.wrap" > "$W/libffi.wrap" && mv "$W/libffi.wrap" "$W/glib-2.82.5/subprojects/libffi.wrap"
	grep -q '^revision=83d0cfd00d7d37af4b4349511d29f1f0512621b3$' "$W/glib-2.82.5/subprojects/libffi.wrap" ||
		{ echo "STOPPED: glib's libffi.wrap is not the one expected"; exit 1; }
	# the folders glib looks in on the iPod (charset.alias, translations):
	# the system's, not this computer's install prefix, which glib would
	# otherwise keep inside QEMU (it installs nothing in either)
	sed -e "s|^glib_conf.set_quoted('GLIB_LOCALE_DIR', join_paths(glib_datadir, 'locale'))\$|glib_conf.set_quoted('GLIB_LOCALE_DIR', '/usr/share/locale')|" \
		"$W/glib-2.82.5/meson.build" > "$W/glib-meson.build" && mv "$W/glib-meson.build" "$W/glib-2.82.5/meson.build"
	grep -q "^glib_conf.set_quoted('GLIB_LOCALE_DIR', '/usr/share/locale')\$" "$W/glib-2.82.5/meson.build" ||
		{ echo "STOPPED: glib's meson.build is not the one expected"; exit 1; }
	$MESON setup "$W/b-glib" "$W/glib-2.82.5" --cross-file "$W/cross.txt" --prefix "$P" --buildtype release \
		-Dcharsetalias_dir=/usr/lib --force-fallback-for=pcre2,libffi -Dtests=false -Dinstalled_tests=false -Dnls=disabled -Dselinux=disabled \
		-Dxattr=false -Dlibmount=disabled -Dman-pages=disabled -Ddocumentation=false -Dintrospection=disabled \
		-Dsysprof=disabled -Dlibelf=disabled -Ddtrace=disabled -Dsystemtap=disabled -Dglib_debug=disabled \
		-Dglib_assert=false -Dglib_checks=false -Dbsymbolic_functions=false -Doss_fuzz=disabled \
		-Dpcre2:grep=false -Dpcre2:test=false >"$W/glib.log" 2>&1 &&
		ninja -C "$W/b-glib" install >>"$W/glib.log" 2>&1 || { tail -25 "$W/glib.log"; echo "STOPPED: glib"; exit 1; }
	echo "build-qemu: glib"
fi

# ---- QEMU 9.2.4: our changes (templeos/qemu) over the released source ----
# unpacked again when the device list or the patch changes; the display's
# sources are copied in when they differ (ninja then builds only them)
Q="$W/qemu-9.2.4"
STAMP=$(cat "$H/qemu/nano.mak" "$H/qemu/qemu-9.2.4-nano.patch" | shasum | cut -c1-16)
if [ ! -f "$Q/.nano-applied" ] || [ "$(cat "$Q/.nano-applied")" != "$STAMP" ]; then
	rm -rf "$Q" "$W/b-qemu-arm" "$W/b-qemu-host"
	tar -xJf "$DL/qemu/qemu-9.2.4.tar.xz" -C "$W"
	cp "$H/qemu/nano.mak" "$Q/configs/devices/x86_64-softmmu/nano.mak"
	( cd "$Q" && patch -s -p1 < "$H/qemu/qemu-9.2.4-nano.patch" )
	echo "$STAMP" > "$Q/.nano-applied"
fi
[ -f "$R/build/font8x8.h" ] || { echo "STOPPED: no build/font8x8.h (make os-tiles first)"; exit 1; }
put() { cmp -s "$1" "$2" || cp "$1" "$2"; }
put "$H/qemu/nano-display.c" "$Q/ui/nano.c"	# the iPod's display (-display nano)
put "$H/qemu/nano-ui.c" "$Q/ui/nano-ui.c"
put "$H/qemu/nano-ui.h" "$Q/ui/nano-ui.h"
put "$H/qemu/nano-pv.c" "$Q/hw/display/nano-pv.c"	# TempleOS's screen copy, native (vga.c)
put "$R/build/font8x8.h" "$Q/ui/font8x8.h"	# the kernel's 8 x 8 font (GPL-2.0)
QCONF="--target-list=x86_64-softmmu --without-default-features --without-default-devices --with-devices-x86_64=nano
	--enable-tcg --enable-pixman --disable-docs --disable-werror --python=$PY"

# for the iPod
if [ ! -f "$W/b-qemu-arm/build.ninja" ]; then
	mkdir -p "$W/b-qemu-arm"
	# (OSS: TempleOS's PC speaker to the iPod's sound, /dev/dsp: Linux's OSS emulation)
	( cd "$W/b-qemu-arm" && PKG_CONFIG=pkg-config "$Q/configure" --cross-prefix=arm-none-eabi- --cc="$W/cc" --disable-pie \
		--host-cc=cc --static --enable-oss $QCONF >configure.log 2>&1 ) || { tail -20 "$W/b-qemu-arm/configure.log"; echo "STOPPED: QEMU configure (iPod)"; exit 1; }
fi
ninja -C "$W/b-qemu-arm" qemu-system-x86_64 >"$W/qemu-arm.log" 2>&1 || { grep -A12 FAILED "$W/qemu-arm.log" | head -40; echo "STOPPED: QEMU (iPod)"; exit 1; }
echo "build-qemu: QEMU for the iPod"

# for this computer: the same QEMU, which makes TempleOS's saved state
# (templeos/mkstate.sh); its display is QEMU's own (nano is Linux only)
if [ ! -f "$W/b-qemu-host/build.ninja" ]; then
	mkdir -p "$W/b-qemu-host"
	( cd "$W/b-qemu-host" && unset PKG_CONFIG_LIBDIR && "$Q/configure" $QCONF >configure.log 2>&1 ) ||
		{ tail -20 "$W/b-qemu-host/configure.log"; echo "STOPPED: QEMU configure (this computer)"; exit 1; }
fi
( unset PKG_CONFIG_LIBDIR; ninja -C "$W/b-qemu-host" qemu-system-x86_64 >"$W/qemu-host.log" 2>&1 ) ||
	{ grep -A8 FAILED "$W/qemu-host.log" | head -30; echo "STOPPED: QEMU (this computer)"; exit 1; }
echo "build-qemu: QEMU for this computer"

# ---- out ----
mkdir -p "$OUT/host"
rm -f "$OUT/qemu-system-x86_64"
cp "$W/b-qemu-arm/qemu-system-x86_64" "$OUT/qemu-system-x86_64"
"$LLVM/llvm-strip" "$OUT/qemu-system-x86_64"
for f in bios-256k.bin vgabios-stdvga.bin kvmvapic.bin; do cp "$Q/pc-bios/$f" "$OUT/$f"; done
# a new file, not one copied over (macOS kills a binary changed in place)
rm -f "$OUT/host/qemu-system-x86_64"
cp "$W/b-qemu-host/qemu-system-x86_64" "$OUT/host/qemu-system-x86_64"
echo "build-qemu: $OUT: qemu-system-x86_64 ($(wc -c < "$OUT/qemu-system-x86_64" | tr -d ' ') bytes), its firmware, host/qemu-system-x86_64"
