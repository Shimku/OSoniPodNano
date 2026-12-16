#!/bin/sh
# SPDX-License-Identifier: MIT
# buffyboard for the iPod nano: postmarketOS's console keyboard, buffybox
# 3.6.0 (GPL-3.0-or-later), built as Alpine's own is (armv7, hard float,
# musl, against the same libinput, libudev and inih from Alpine 3.25) with
# two changes for the nano's 240 x 432 screen:
# - its font at FONT_PX (16) pixels instead of 32: its own OpenSans and
#   Font Awesome glyphs (shared/fonts/font_32.c) resampled by
#   scale_font.py. At 32 the letters were wider than the keys upright (the
#   first iPod test) and taller than them sideways;
# - BUFFYBOARD_KEYBOARD_PERCENT, the keyboard's share of the screen's
#   height (buffyboard-nano.patch); without it, as before.
# The image (../mkpmos.py) puts OUT in place of the package's
# /usr/bin/buffyboard (pmos/rootfs/usr/bin/buffyboard).
#
#   sh pmos/buffyboard/build.sh OUT_FILE
#
# Needs curl, python3, openssl, Homebrew's llvm (clang) and lld,
# and the ARM GNU toolchain (libgcc's helpers: ARMv7-A has no divide
# instruction). Works in BB_WORK (default ~/Documents/nano7-os/pmos-work/bb).
set -eu
[ $# = 1 ] || { sed -n '16p' "$0"; exit 2; }
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=$1
W=${BB_WORK:-$HOME/Documents/nano7-os/pmos-work/bb}
CACHE=${PMOS_CACHE:-$HOME/Documents/nano7-os/pmos-work/dl}
FONT_PX=${BB_FONT_PX:-16}
LLVM=${LLVM_BIN:-/opt/homebrew/opt/llvm/bin}
LLD=${LLD_BIN:-/opt/homebrew/opt/lld/bin}
ARMGCC=${ARMGCC:-$HOME/nano7/arm-gnu-toolchain-14.2.rel1-darwin-arm64-arm-none-eabi/bin/arm-none-eabi-gcc}
BB_URL=https://gitlab.postmarketos.org/postmarketOS/buffybox/-/archive/3.6.0/buffybox-3.6.0.tar.gz
BB_SHA=b2a31e7c7f0561a40fcd4b08c595daeb51be028b7f31aa5d807523cb63124b0f
LV_COMMIT=85aa60d18b3d5e5588d7b247abf90198f07c8a63   # buffybox 3.6.0's lvgl submodule
LV_URL=https://github.com/lvgl/lvgl/archive/$LV_COMMIT.tar.gz
LV_SHA=b32747cf6568d86a5cb9d30f53970bec1c7a322cb624c4158d4b0e348324146b

mkdir -p "$W/dl"
fetch() { # URL SHA256 FILE
	if [ ! -f "$3" ]; then
		curl -fsSL --retry 3 -o "$3.part" "$1" && mv -f "$3.part" "$3" || { echo "STOPPED: download of $1 failed"; exit 1; }
	fi
	[ "$(shasum -a 256 "$3" | cut -d' ' -f1)" = "$2" ] || { rm -f "$3"; echo "STOPPED: $3 is not the file this was made with"; exit 1; }
}
fetch "$BB_URL" "$BB_SHA" "$W/dl/buffybox-3.6.0.tar.gz"
fetch "$LV_URL" "$LV_SHA" "$W/dl/lvgl-$LV_COMMIT.tar.gz"

# Alpine's headers and libraries to build against (checked like the image's packages)
S="$W/sysroot"
[ -f "$S/usr/include/libinput.h" ] || python3 -I "$HERE/sysroot.py" "$S" "$CACHE"

# the sources, patched, and the font
rm -rf "${W:?}/src"; mkdir -p "$W/src"
tar -xzf "$W/dl/buffybox-3.6.0.tar.gz" -C "$W/src"
B="$W/src/buffybox-3.6.0"
rmdir "$B/lvgl" && tar -xzf "$W/dl/lvgl-$LV_COMMIT.tar.gz" -C "$W/src" && mv "$W/src/lvgl-$LV_COMMIT" "$B/lvgl"
(cd "$B" && patch -p1 -s < "$HERE/buffyboard-nano.patch")
# its own font_32.c at FONT_PX (scale_font.py: the 32 px glyphs resampled);
# the file and its name, bbx_font_32, stay as the theme refers to them
python3 -I "$HERE/scale_font.py" "$B/shared/fonts/font_32.c" "$FONT_PX" "$B/shared/fonts/font_32.c.new" &&
	mv -f "$B/shared/fonts/font_32.c.new" "$B/shared/fonts/font_32.c" || { echo "STOPPED: scale_font.py failed"; exit 1; }

# build: Alpine armv7's target (ARMv7-A, VFPv3-D16, hard float, Thumb-2);
# -ffile-prefix-map: source paths in lvgl's messages relative to buffybox,
# not this computer's folders
ARCH="--target=armv7-alpine-linux-musleabihf -march=armv7-a -mfpu=vfpv3-d16 -mfloat-abi=hard -mthumb"
CFLAGS="$ARCH --sysroot=$S -O2 -g0 -fPIE -ffunction-sections -fdata-sections -DBBX_APP_BUFFYBOARD \
	-DPROJECT_VERSION=\"3.6.0-nano\" -DLV_BIG_ENDIAN_SYSTEM=0 -DLV_USE_DRAW_SW_ASM=LV_DRAW_SW_ASM_NONE \
	-I$B -I$B/buffyboard -Wno-everything -ffile-prefix-map=$B/="
O="$W/obj"; rm -rf "${O:?}"; mkdir -p "$O"
SRCS=$(cd "$B" && { ls buffyboard/command_line.c buffyboard/config.c buffyboard/main.c buffyboard/sq2lv_layouts.c \
	buffyboard/terminal.c buffyboard/uinput_device.c shared/cursor/cursor.c shared/fonts/font_32.c \
	shared/cli_common.c shared/config.c shared/force_feedback.c shared/indev.c shared/log.c shared/theme.c \
	shared/themes.c squeek2lvgl/sq2lv.c; sh find-lvgl-sources.sh lvgl; })
n=0
for f in $SRCS; do
	n=$((n + 1))
	"$LLVM/clang" $CFLAGS -c -o "$O/$n.o" "$B/$f" || { echo "STOPPED: $f did not build"; exit 1; }
done
LIBGCC=$("$ARMGCC" -mthumb -march=armv7-a+fp -mfloat-abi=hard -print-libgcc-file-name)
"$LLD/ld.lld" -o "$OUT.part" --sysroot="$S" -m armelf_linux_eabi --hash-style=both --eh-frame-hdr \
	-dynamic-linker /lib/ld-musl-armhf.so.1 -pie -z relro -z now -z noexecstack --gc-sections --as-needed \
	"$S/usr/lib/Scrt1.o" "$S/usr/lib/crti.o" "$O"/*.o -L"$S/usr/lib" -L"$S/lib" \
	-linih -linput -ludev -lc "$LIBGCC" "$S/usr/lib/crtn.o" ||
	{ echo "STOPPED: the link failed"; exit 1; }
"$LLVM/llvm-strip" "$OUT.part"
mv -f "$OUT.part" "$OUT"
echo "buffyboard: $OUT ($(wc -c < "$OUT") bytes, font $FONT_PX px, $n sources)"
