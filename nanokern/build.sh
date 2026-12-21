#!/bin/sh
# SPDX-License-Identifier: MIT
# Builds nanokern (nanokern.bin, linked at 0x09001000) and its bundle for the
# Home tiles' loader (nanokern-bundle.bin: shim + nanokern + the device tree,
# packed by pack_linux.py as Linux is).
#   sh nanokern/build.sh OUT_DIR
set -eu
[ $# = 1 ] || { sed -n '3,6p' "$0"; exit 2; }
H=$(cd "$(dirname "$0")" && pwd); R="$H/.."
mkdir -p "$1"; OUT=$(cd "$1" && pwd)
CC=arm-none-eabi-gcc
F="-march=armv7-a -mtune=cortex-a5 -marm -mfloat-abi=soft -mno-unaligned-access -O2 -g -ffreestanding -fno-builtin -nostdlib -Wall -Wextra -Wno-unused-parameter -Wno-unused-function -Wno-sign-compare -Wno-missing-field-initializers -ffile-prefix-map=$R/="
$CC $F -c "$H/start.S" -o "$OUT/start.o"
V="$R/vendor/iOSOniPodNano"	# the touch screen's transport (MIT), as our Linux port uses it
# the vDSO (vdso.h): position independent, one loadable segment (-N), no relocations
$CC -march=armv7-a -mtune=cortex-a5 -marm -mfloat-abi=soft -O2 -fPIC -ffreestanding -fno-builtin -nostdlib -Wall -Wextra -ffile-prefix-map=$R/= -c "$H/vdso/vdso.c" -o "$OUT/vdso.o"
arm-none-eabi-ld -shared -N --hash-style=sysv -soname=linux-vdso.so.1 --no-warn-rwx-segments -o "$OUT/vdso.full.so" "$OUT/vdso.o"
arm-none-eabi-strip -o "$OUT/vdso.so" "$OUT/vdso.full.so"
[ -z "$(arm-none-eabi-readelf -r "$OUT/vdso.so" | grep -v 'no relocations' | grep -v '^$')" ] || { echo "STOPPED: the vDSO has relocations"; exit 1; }
$CC $F -Wa,-I"$OUT" -c "$H/vdso_img.S" -o "$OUT/vdso_img.o"
for c in kmain printf dev lib nand fat mmu proc syscall vm sched signal vfs swap input prof clock kvdso ckpt bench; do $CC $F -I"$V" -c "$H/$c.c" -o "$OUT/$c.o"; done
$CC $F -I"$H/compat" -I"$V" -DBOARD_CONFIG_S5L8740_N31 -Wno-unused-variable -c "$V/n31_touch_transport.c" -o "$OUT/touch.o"
$CC $F -T "$H/link.ld" -o "$OUT/nanokern.elf" "$OUT/start.o" "$OUT/kmain.o" "$OUT/printf.o" "$OUT/dev.o" "$OUT/lib.o" "$OUT/nand.o" "$OUT/fat.o" "$OUT/mmu.o" "$OUT/proc.o" "$OUT/syscall.o" "$OUT/vm.o" "$OUT/sched.o" "$OUT/signal.o" "$OUT/vfs.o" "$OUT/swap.o" "$OUT/input.o" "$OUT/touch.o" "$OUT/prof.o" "$OUT/clock.o" "$OUT/kvdso.o" "$OUT/ckpt.o" "$OUT/bench.o" "$OUT/vdso_img.o" -lgcc
arm-none-eabi-objcopy -O binary "$OUT/nanokern.elf" "$OUT/nanokern.bin"
ls -l "$OUT/nanokern.bin"
