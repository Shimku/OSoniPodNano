#!/bin/sh
# SPDX-License-Identifier: MIT
# Assemble the Firefox OS kit (firefoxos-3).
#   sh kit/make-firefoxos-kit.sh PREBUILT_DIR OS_TILES_KIT_DIR OUT_DIR
# PREBUILT_DIR: what firefoxos/fxbuild.sh built for the iPod
# (libGLES_fxgl.so from firefoxos/gpu/build.sh, nano-permission,
# nano-vold, nano-ril and nano-keys from tools/musl-cc); OS_TILES_KIT_DIR: the OS tiles kit whose
# linux.bin starts Firefox OS (its SHA256SUMS.txt). No Mozilla or Android
# file is in the kit: mac/make-firefoxos-image.sh downloads Mozilla's and
# takes the Android 4.0 image the android-images kit made, on the computer
# it runs on.
set -eu
[ $# = 3 ] || { sed -n '3,11p' "$0"; exit 2; }
PRE=$1; TILES=$2; OUT=$3
HERE=$(cd "$(dirname "$0")" && pwd); R="$HERE/.."
sha256() { python3 -I -c 'import hashlib, sys
h = hashlib.sha256()
with open(sys.argv[1], "rb") as f:
    for b in iter(lambda: f.read(1 << 20), b""):
        h.update(b)
print(h.hexdigest() + "  " + sys.argv[1])' "$1"; }
for f in libGLES_fxgl.so nano-permission nano-vold nano-ril nano-keys; do
	[ -f "$PRE/$f" ] || { echo "no $PRE/$f"; exit 1; }
done
grep -q "  iPod/iOS/linux.bin\$" "$TILES/SHA256SUMS.txt" || { echo "$TILES has no iPod/iOS/linux.bin in its SHA256SUMS.txt"; exit 1; }
[ ! -e "$OUT" ] || { echo "$OUT exists; pick a new folder"; exit 1; }
mkdir -p "$OUT/mac/prebuilt" "$OUT/LICENSES" "$OUT/src"
cp "$R/firefoxos/make-firefoxos-image.sh" "$R/firefoxos/fxbuild.sh" "$R/firefoxos/IMAGE-SHA256SUMS.txt" \
	"$R/firefoxos/IMAGE-CONTENTS.txt" "$OUT/mac/"
cp "$PRE/libGLES_fxgl.so" "$PRE/nano-permission" "$PRE/nano-vold" "$PRE/nano-ril" "$PRE/nano-keys" "$OUT/mac/prebuilt/"
# their sources, and the GPU's (sfgl, shared with Sailfish)
mkdir -p "$OUT/src/firefoxos" "$OUT/src/sailfish-real"
cp -R "$R/firefoxos/." "$OUT/src/firefoxos/"
cp -R "$R/sailfish-real/gpu" "$OUT/src/sailfish-real/"
cp "$R/tools/musl-cc" "$OUT/src/musl-cc"
cp "$HERE/copy-firefoxos.sh" "$HERE/eject-ipod.sh" "$OUT/"
cp "$HERE/firefoxos-README.txt" "$OUT/README.txt"
cp "$HERE/firefoxos-SOURCES.txt" "$OUT/SOURCES.txt"
cp "$R/LICENSE" "$OUT/LICENSES/MIT.txt"
# musl, in nano-permission, nano-vold, nano-ril and nano-keys (static)
cp "$HERE/os-tiles-LICENSES/musl-COPYRIGHT.txt" "$OUT/LICENSES/"
cp "$TILES/SHA256SUMS.txt" "$OUT/tiles-SHA256SUMS.txt"
basename "$TILES" > "$OUT/tiles-NAME.txt"
chmod 755 "$OUT/copy-firefoxos.sh" "$OUT/eject-ipod.sh" "$OUT/mac/make-firefoxos-image.sh" "$OUT/mac/fxbuild.sh" \
	"$OUT/mac/prebuilt/nano-permission" "$OUT/mac/prebuilt/nano-vold" "$OUT/mac/prebuilt/nano-ril" \
	"$OUT/mac/prebuilt/nano-keys"
(cd "$OUT" && find . -type f ! -name SHA256SUMS.txt ! -name .DS_Store | sed 's|^\./||' | LC_ALL=C sort | while read -r f; do sha256 "$f"; done > SHA256SUMS.txt)
echo "made $OUT ($(( $(du -sk "$OUT" | cut -f1) / 1024 )) MB)"
