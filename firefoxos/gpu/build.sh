#!/bin/sh
# SPDX-License-Identifier: MIT
# Builds Firefox OS's GL for the nano's GPU: OUT_DIR/libGLES_fxgl.so, which
# fxbuild.sh puts in the image as /system/lib/egl/libGLES_android.so. It is
# sfgl (sailfish-real/gpu: gl.c, prog.c, draw.c, mbx.c) with SF_ANDROID and
# this folder's EGL (egl.c), for Android 4.0's bionic: ARMv7-A Thumb-2,
# softfp with VFPv3-D16, no NEON, with clang + lld and no NDK, linked against
# stand-ins for bionic's libc and liblog (names and sonames only: on the
# iPod the real ones are used), as android/gpu/build.sh does for n7gl.
#   sh build.sh OUT_DIR      -> OUT_DIR/libGLES_fxgl.so
# Needs clang, ld.lld (Homebrew llvm and lld) and arm-none-eabi-gcc on PATH
# (source ~/nano7/env.sh) for libgcc's division helpers.
set -eu
[ $# = 1 ] || { sed -n '3,12p' "$0"; exit 2; }
HERE=$(cd "$(dirname "$0")" && pwd)
SF=$(cd "$HERE/../../sailfish-real/gpu" && pwd)
mkdir -p "$1"; OUT=$(cd "$1" && pwd)
LLVM_BIN=${LLVM_BIN:-/opt/homebrew/opt/llvm/bin}
[ -x "$LLVM_BIN/clang" ] || LLVM_BIN=$(dirname "$(command -v clang)")
LIBGCC=${LIBGCC:-$(arm-none-eabi-gcc -mthumb -march=armv7-a -mfloat-abi=softfp -mfpu=vfpv3-d16 -print-libgcc-file-name)}
[ -f "$LIBGCC" ] || { echo "no libgcc.a ($LIBGCC): source ~/nano7/env.sh"; exit 1; }
ARCH="--target=armv7a-none-linux-androideabi -march=armv7-a -mfpu=vfpv3-d16 -mfloat-abi=softfp"
CFLAGS="$ARCH -mthumb -O2 -fPIC -ffreestanding -nostdinc -fno-builtin -fno-math-errno -fno-stack-protector \
	-fvisibility=hidden -fno-exceptions -fno-unwind-tables -fno-asynchronous-unwind-tables -std=gnu99 \
	-Wall -Wextra -Werror -Wno-unused-parameter -DSF_ANDROID -I$HERE -I$SF"
LDFLAGS="-fuse-ld=lld -nostdlib -shared -Wl,--hash-style=sysv -Wl,-z,norelro -Wl,-z,max-page-size=4096 \
	-Wl,-z,noexecstack -Wl,--no-undefined -Wl,--build-id=none"
B="$OUT/obj"; rm -rf "$B"; mkdir -p "$B/stubs"
# eglGetProcAddress's table: every gl*/egl* function the sources define
sed -n 's/^E\{0,1\}API([^,]*, *\(e\{0,1\}gl[A-Za-z0-9_]*\),.*/\1/p' "$SF/gl.c" "$HERE/egl.c" | sort -u > "$B/names.txt"
{
	echo "/* made by build.sh: only these declarations, so the types do not clash */"
	echo "typedef void (*sf_proc)(void);"
	echo "struct sf_procname { const char *name; sf_proc fn; };"
	while read -r n; do echo "extern void $n(void);"; done < "$B/names.txt"
	echo "const struct sf_procname sf_procs[] = {"
	while read -r n; do echo "	{ \"$n\", (sf_proc)$n },"; done < "$B/names.txt"
	echo "};"
	echo "const int sf_nprocs = sizeof(sf_procs) / sizeof(sf_procs[0]);"
} > "$B/procs.c"
for f in mbx prog draw gl; do
	"$LLVM_BIN/clang" $CFLAGS -c -o "$B/$f.o" "$SF/$f.c"
done
"$LLVM_BIN/clang" $CFLAGS -c -o "$B/egl.o" "$HERE/egl.c"
"$LLVM_BIN/clang" $ARCH -fPIC -fvisibility=hidden -c -o "$B/procs.o" "$B/procs.c"
OBJS="$B/mbx.o $B/prog.o $B/draw.o $B/gl.o $B/egl.o $B/procs.o"
# stand-ins for bionic's libc and liblog: what the objects call (libgcc's
# __aeabi helpers are linked in)
stub() { # SONAME FUNCTIONS...
	so=$1; shift
	: > "$B/stubs/$so.c"
	for f in "$@"; do echo "void $f(void) {}" >> "$B/stubs/$so.c"; done
	"$LLVM_BIN/clang" $ARCH -fPIC -ffreestanding -nostdinc -fno-builtin -c -o "$B/stubs/$so.o" "$B/stubs/$so.c"
	"$LLVM_BIN/clang" $ARCH -fuse-ld=lld -nostdlib -shared -Wl,-soname,$so -o "$B/stubs/$so" "$B/stubs/$so.o"
}
"$LLVM_BIN/llvm-nm" -u $OBJS | awk 'NF == 2 && $1 == "U" { print $2 } NF == 1 { print $1 }' | grep -v ':$' | sort -u > "$B/used.txt"
"$LLVM_BIN/llvm-nm" --defined-only $OBJS | awk 'NF == 3 { print $3 }' | sort -u > "$B/defined.txt"
comm -23 "$B/used.txt" "$B/defined.txt" > "$B/undef.txt"
stub libc.so $(grep -v '^__aeabi_\|^__android_log' "$B/undef.txt")
stub liblog.so __android_log_print
echo "fxgl: from bionic's libc: $(grep -v '^__aeabi_\|^__android_log' "$B/undef.txt" | tr '\n' ' ')"
"$LLVM_BIN/clang" $ARCH $LDFLAGS -Wl,-soname,libGLES_android.so -o "$OUT/libGLES_fxgl.so" \
	$OBJS "$B/stubs/libc.so" "$B/stubs/liblog.so" "$LIBGCC"
"$LLVM_BIN/llvm-strip" --strip-unneeded "$OUT/libGLES_fxgl.so"
# every EGL/GL name exported, nothing else of ours
n=$("$LLVM_BIN/llvm-readelf" --dyn-syms -W "$OUT/libGLES_fxgl.so" | awk '$7 != "UND" && $5 == "GLOBAL" && $4 == "FUNC"' | wc -l | tr -d ' ')
want=$(grep -c . "$B/names.txt")
[ "$n" = "$want" ] || { echo "exports $n functions, want $want"; exit 1; }
# Android 4.0's linker: no thread-local storage, no relocations it does not know
if "$LLVM_BIN/llvm-readelf" -lW "$OUT/libGLES_fxgl.so" | grep -q ' TLS '; then echo "thread-local storage in it"; exit 1; fi
echo "built $OUT/libGLES_fxgl.so ($(wc -c < "$OUT/libGLES_fxgl.so" | tr -d ' ') bytes, $n functions)"
