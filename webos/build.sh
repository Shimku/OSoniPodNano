#!/bin/sh
# SPDX-License-Identifier: MIT
# Builds webOS's three helpers for the iPod into OUT_DIR:
#   sh webos/build.sh OUT_DIR    (the Arm GNU toolchain on the PATH; after make
#                                 os-tiles, for tools/musl-cc and build/sysroot;
#                                 SYSROOT=DIR for another tree's)
# touchhid and fbscale run in the Linux tile (musl, static); fbshim.so is
# loaded into webOS's LunaSysMgr (glibc 2.5, ARMv6, soft float calls), so
# it is built with no C library at all: system calls of its own, and only
# errno from webOS's libc.
set -eu
OUT=$1; R=$(cd "$(dirname "$0")/.." && pwd); W="$R/webos"
mkdir -p "$OUT"
for p in touchhid fbscale; do
	SYSROOT="${SYSROOT:-$R/build/sysroot}" CROSS=arm-none-eabi- "$R/tools/musl-cc" -O2 -Wall -Wno-format-truncation -o "$OUT/$p" "$W/$p.c"
	arm-none-eabi-strip "$OUT/$p"
done
arm-none-eabi-gcc -O2 -Wall -fPIC -shared -nostdlib -fno-tree-loop-distribute-patterns -march=armv6 -marm \
	-mfloat-abi=soft -Wl,-soname,fbshim.so -Wl,--hash-style=sysv -o "$OUT/fbshim.so" "$W/fbshim.c" -lgcc
ls -l "$OUT"
