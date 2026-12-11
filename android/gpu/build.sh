#!/bin/sh
# SPDX-License-Identifier: MIT
# Builds n7gl (libGLES_n7.so) for Android 4.0 to 4.4 on the nano: ARMv7-A
# Thumb-2, softfp with VFPv3-D16 (Android's armeabi-v7a), no NEON, with
# clang + lld and no NDK: it links against small stand-ins for bionic's
# libc, libdl, liblog, libhardware and libm (the functions it calls, with
# their sonames), so nothing of Google's is needed to build it; on the iPod
# the real ones are used. Division helpers from the ARM GNU toolchain's
# libgcc.a for the same CPU, linked in statically.
#   sh build.sh OUT_DIR      -> OUT_DIR/libGLES_n7.so
# Needs clang, ld.lld (Homebrew llvm and lld) and arm-none-eabi-gcc on PATH
# (source ~/nano7/env.sh), python3.
set -eu
[ $# = 1 ] || { sed -n '3,13p' "$0"; exit 2; }
HERE=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$1"; OUT=$(cd "$1" && pwd)
LLVM_BIN=${LLVM_BIN:-/opt/homebrew/opt/llvm/bin}
[ -x "$LLVM_BIN/clang" ] || LLVM_BIN=$(dirname "$(command -v clang)")
LIBGCC=${LIBGCC:-$(arm-none-eabi-gcc -mthumb -march=armv7-a -mfloat-abi=softfp -mfpu=vfpv3-d16 -print-libgcc-file-name)}
[ -f "$LIBGCC" ] || { echo "no libgcc.a ($LIBGCC): source ~/nano7/env.sh"; exit 1; }
ARCH="--target=armv7a-none-linux-androideabi -march=armv7-a -mfpu=vfpv3-d16 -mfloat-abi=softfp"
CFLAGS="$ARCH -mthumb -O2 -fPIC -ffreestanding -nostdinc -fno-builtin -fno-stack-protector -fvisibility=hidden \
	-fno-exceptions -fno-unwind-tables -fno-asynchronous-unwind-tables -Wall -Wextra -Werror -Wno-unused-parameter"
LDFLAGS="-fuse-ld=lld -nostdlib -shared -Wl,--hash-style=sysv -Wl,-z,norelro -Wl,-z,max-page-size=4096 \
	-Wl,-z,noexecstack -Wl,--no-undefined -Wl,--build-id=none"
B="$OUT/obj"; rm -rf "$B"; mkdir -p "$B/stubs"
python3 "$HERE/gen.py" "$HERE/names.txt" "$B" >/dev/null
# stand-ins for the system libraries (names and sonames only)
stub() { # SONAME FUNCTIONS...
	so=$1; shift
	: > "$B/stubs/$so.c"
	for f in "$@"; do echo "void $f(void) {}" >> "$B/stubs/$so.c"; done
	"$LLVM_BIN/clang" $ARCH -fPIC -ffreestanding -nostdinc -fno-builtin -c -o "$B/stubs/$so.o" "$B/stubs/$so.c"
	"$LLVM_BIN/clang" $ARCH -fuse-ld=lld -nostdlib -shared -Wl,-soname,$so -o "$B/stubs/$so" "$B/stubs/$so.o"
}
stub libc.so malloc calloc realloc free memcpy memset memcmp strlen strcmp strncmp snprintf vsnprintf \
	open close read write ioctl _exit mmap munmap pthread_mutex_lock pthread_mutex_unlock \
	pthread_key_create pthread_getspecific pthread_setspecific gettimeofday gettid
stub libdl.so dlopen dlsym dlerror
stub liblog.so __android_log_print
stub libhardware.so hw_get_module
stub libm.so sinf cosf sqrtf
for c in main egl gl mbxs; do
	"$LLVM_BIN/clang" $CFLAGS -c -o "$B/$c.o" "$HERE/$c.c"
done
"$LLVM_BIN/clang" $CFLAGS -c -o "$B/impl.o" "$B/impl.c"
"$LLVM_BIN/clang" $ARCH -c -o "$B/forward.o" "$B/forward.S"
"$LLVM_BIN/clang" $ARCH $LDFLAGS -Wl,-soname,libGLES_n7.so -o "$OUT/libGLES_n7.so" \
	"$B/forward.o" "$B/impl.o" "$B/main.o" "$B/egl.o" "$B/gl.o" "$B/mbxs.o" \
	"$B/stubs/libc.so" "$B/stubs/libdl.so" "$B/stubs/liblog.so" "$B/stubs/libhardware.so" "$B/stubs/libm.so" \
	"$LIBGCC"
"$LLVM_BIN/llvm-strip" --strip-unneeded "$OUT/libGLES_n7.so"
# every EGL/GL name exported, nothing else of ours
n=$("$LLVM_BIN/llvm-readelf" --dyn-syms -W "$OUT/libGLES_n7.so" | awk '$7 != "UND" && $5 == "GLOBAL" && $4 == "FUNC"' | wc -l | tr -d ' ')
want=$(grep -c . "$HERE/names.txt")
[ "$n" = "$want" ] || { echo "exports $n functions, want $want"; exit 1; }
echo "built $OUT/libGLES_n7.so ($(wc -c < "$OUT/libGLES_n7.so" | tr -d ' ') bytes, $n functions)"
