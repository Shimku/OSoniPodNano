#!/bin/sh
# SPDX-License-Identifier: MIT
# Assemble the webOS kit (no Palm files in it).
#   sh make-webos-kit.sh OUT_DIR BUILT_DIR TILE_ZIP IMAGE_SHA256 OS_TILES_KIT_DIR [IMAGE_SHA256 ...]
# BUILT_DIR has touchhid, fbshim.so and fbscale (webos/build.sh); TILE_ZIP
# is NanoApps' webOS Home tile (./start package webos: webOS.nanoapp).
# IMAGE_SHA256 (the first, and any after OS_TILES_KIT_DIR): the image as
# tested, made with different mksquashfs builds (Homebrew's, the 4.6.1
# that android-images' --tools makes, an older kit's: the same files,
# packed differently).
set -eu
[ $# -ge 5 ] || { sed -n '3,9p' "$0"; exit 2; }
OUT=$1; BUILT=$2; TILE=$3; IMG=$4; TILES=$5; shift 5
HERE=$(cd "$(dirname "$0")" && pwd); WD="$HERE/../webos"
# "SHA-256  NAME" as sha256sum prints it, with python3 (a Mac or Linux)
sha256() { python3 -I -c 'import hashlib, sys
print(hashlib.sha256(open(sys.argv[1], "rb").read()).hexdigest() + "  " + sys.argv[1])' "$1"; }
rm -rf "$OUT"; mkdir -p "$OUT/mac" "$OUT/src" "$OUT/LICENSES" "$OUT/iPod/webOS"
cp "$WD/mkwebos.py" "$WD/make-webos-image.sh" "$OUT/mac/"
{ echo "$IMG  iPod/webOS/webos.sqfs"; for h in "$@"; do echo "$h  iPod/webOS/webos.sqfs"; done; } > "$OUT/mac/IMAGE-SHA256SUMS.txt"
cp "$WD/webos.sh" "$OUT/iPod/webOS/"
for f in touchhid fbshim.so fbscale; do cp "$BUILT/$f" "$OUT/iPod/webOS/"; done
chmod 755 "$OUT/iPod/webOS/"*
mkdir -p "$OUT/iPod/Apps"; python3 -I -c 'import sys, zipfile; zipfile.ZipFile(sys.argv[1]).extractall(sys.argv[2])' "$TILE" "$OUT/iPod/Apps"
for f in manifest.napp app.hbapp icon.bin; do [ -f "$OUT/iPod/Apps/webOS.nanoapp/$f" ] || { echo "no webOS.nanoapp/$f in $TILE"; exit 1; }; done
[ "$(ls "$OUT/iPod/Apps")" = webOS.nanoapp ] || { echo "$TILE has more than webOS.nanoapp"; exit 1; }
cp "$WD/touchhid.c" "$WD/fbshim.c" "$WD/fbscale.c" "$WD/build.sh" "$OUT/src/"
cp "$HERE/copy-webos.sh" "$HERE/eject-ipod.sh" "$OUT/"; cp "$HERE/webos-README.txt" "$OUT/README.txt"
cp "$HERE/../LICENSE" "$OUT/LICENSES/MIT.txt"
cp "$TILES/SHA256SUMS.txt" "$OUT/tiles-SHA256SUMS.txt"
basename "$TILES" > "$OUT/tiles-NAME.txt"
(cd "$OUT" && find . -type f ! -name SHA256SUMS.txt | sed 's|^\./||' | LC_ALL=C sort | while read -r f; do sha256 "$f"; done > SHA256SUMS.txt)
echo "made $OUT ($(( $(du -sk "$OUT" | cut -f1) / 1024 )) MB)"
