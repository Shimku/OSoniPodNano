#!/bin/sh
# SPDX-License-Identifier: MIT
# Assemble the sfos-real-extra kit (no Jolla files in it).
#   sh make-sfos-real-extra.sh OUT_DIR BUILT_DIR IMAGE_SHA256 OS_TILES_KIT_DIR [IMAGE_SHA256_2]
# IMAGE_SHA256_2: the same image made with --build-tools' mksquashfs 4.6.1
# (the same files, packed differently), also tested.
# BUILT_DIR has usr/lib/nano-touchfix.so (touchfix.c built for VFPv3-D16) and
# usr/lib/libz.so.1.2.8, usr/lib/libpng15.so.15.21.0 (BUILD-open-libs.txt).
# SFREAL_TAR=FILE: an earlier kit's mac/sfreal-nano.tar.xz instead of one made
# here (BUILT_DIR is then not read): the image stays that kit's, byte for
# byte, while the start script, Home helper and Settings changes come from
# linux.bin (stage 1 puts them over the image's own).
set -eu
[ $# -ge 4 ] || { sed -n '3,6p' "$0"; exit 2; }
OUT=$1; BUILT=$2; IMG=$3; TILES=$4; IMG2=${5:-}
HERE=$(cd "$(dirname "$0")" && pwd); SR="$HERE/../sailfish-real"
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
rm -rf "$OUT"; mkdir -p "$OUT/mac" "$OUT/src" "$OUT/LICENSES"
sha256() { if command -v sha256sum >/dev/null 2>&1; then sha256sum "$@"; else shasum -a 256 "$@"; fi; }
if [ -n "${SFREAL_TAR:-}" ]; then
	cp "$SFREAL_TAR" "$OUT/mac/sfreal-nano.tar.xz"
else
	cp -a "$SR/rootfs/." "$T/"; cp -a "$BUILT/." "$T/"; chmod 755 "$T/init" "$T/usr/bin/invoker"
	echo 56 > "$T/android.zram"
	echo "Sailfish OS 1.1.6" > "$T/nano-os.name"
	python3 "$SR/detar.py" "$T" | xz -9e > "$OUT/mac/sfreal-nano.tar.xz"
fi
(cd "$OUT/mac" && sha256 sfreal-nano.tar.xz > sfreal-nano.sha256)
cp "$SR/mksfreal.py" "$SR/mkambience.py" "$SR/rpms.lock" "$SR/make-sfos-real-image.sh" "$OUT/mac/"
# the tested image (two mksquashfs builds) and the tested ambience (mkambience.py,
# the same files on every computer: ambience-SHA256SUMS.txt)
{ echo "$IMG  iPod/Sailfish/sailfish.sqfs"; [ -z "$IMG2" ] || echo "$IMG2  iPod/Sailfish/sailfish.sqfs"
  cat "$SR/ambience-SHA256SUMS.txt"; } > "$OUT/mac/IMAGE-SHA256SUMS.txt"
cp "$SR/touchfix.c" "$SR/BUILD-open-libs.txt" "$SR/rootfs/init" "$SR/rootfs/usr/bin/invoker" "$OUT/src/"
# how the programs in sfreal-nano.tar.xz are built (sh src/build-open-libs.sh WORK OUT)
cp "$SR/build-open-libs.sh" "$SR/openlibs.py" "$SR/jcc" "$SR/mksfreal.py" "$SR/detar.py" "$SR/resolve.py" "$OUT/src/"
cp "$HERE/copy-sfos-real.sh" "$OUT/"; cp "$HERE/sfos-real-README.txt" "$OUT/README.txt"; cp "$HERE/sfos-real-SOURCES.txt" "$OUT/SOURCES.txt"
cp "$HERE/sfos-faster-home-sfreal.conf" "$OUT/faster-home-sfreal.conf"
cp "$HERE/sfos-gpu.sh" "$HERE/eject-ipod.sh" "$OUT/"
cp "$TILES/SHA256SUMS.txt" "$OUT/tiles-SHA256SUMS.txt"
basename "$TILES" > "$OUT/tiles-NAME.txt"
cp "$HERE/sfos-real-LICENSES/"* "$OUT/LICENSES/"
(cd "$OUT" && find . -type f ! -name SHA256SUMS.txt | sed 's|^\./||' | LC_ALL=C sort | while read -r f; do sha256 "$f"; done > SHA256SUMS.txt)
echo "made $OUT ($(du -sh "$OUT" | cut -f1))"
