#!/bin/sh
# SPDX-License-Identifier: MIT
# Assemble the postmarketOS kit (pmos-4).
#   sh kit/make-pmos-kit.sh TILE_ZIP OS_TILES_KIT_DIR OUT_DIR
# TILE_ZIP: NanoApps' postmarketOS Home tile (./start package pmos:
# postmarketOS.nanoapp); OS_TILES_KIT_DIR: the OS tiles kit whose linux.bin
# starts postmarketOS (its SHA256SUMS.txt; pmos/tests/pmos_emu.py passed
# with it). No postmarketOS package is in the kit: mac/make-pmos-image.sh
# downloads them on the computer it runs on. No linux.bin either.
set -eu
[ $# = 3 ] || { sed -n '3,9p' "$0"; exit 2; }
TILE=$1; TILES=$2; OUT=$3
HERE=$(cd "$(dirname "$0")" && pwd); R="$HERE/.."
sha256() { python3 -I -c 'import hashlib, sys
h = hashlib.sha256()
with open(sys.argv[1], "rb") as f:
    for b in iter(lambda: f.read(1 << 20), b""):
        h.update(b)
print(h.hexdigest() + "  " + sys.argv[1])' "$1"; }
grep -q "  iPod/iOS/linux.bin\$" "$TILES/SHA256SUMS.txt" || { echo "$TILES has no iPod/iOS/linux.bin in its SHA256SUMS.txt"; exit 1; }
[ ! -e "$OUT" ] || { echo "$OUT exists; pick a new folder"; exit 1; }
mkdir -p "$OUT/iPod/Apps" "$OUT/mac" "$OUT/LICENSES" "$OUT/src/nanoapps"
python3 -I -c 'import sys, zipfile; zipfile.ZipFile(sys.argv[1]).extractall(sys.argv[2])' "$TILE" "$OUT/iPod/Apps"
for f in manifest.napp app.hbapp icon.bin; do [ -f "$OUT/iPod/Apps/postmarketOS.nanoapp/$f" ] || { echo "no postmarketOS.nanoapp/$f in $TILE"; exit 1; }; done
[ "$(ls "$OUT/iPod/Apps")" = postmarketOS.nanoapp ] || { echo "$TILE has more than postmarketOS.nanoapp"; exit 1; }
# the image maker: mkpmos.py with its lock, keys and the iPod's files
cp "$R/pmos/make-pmos-image.sh" "$R/pmos/mkpmos.py" "$R/pmos/pmos.lock" "$R/pmos/IMAGE-SHA256SUMS.txt" \
	"$R/pmos/IMAGE-CONTENTS.txt" "$OUT/mac/"
cp -R "$R/pmos/keys" "$R/pmos/rootfs" "$OUT/mac/"
# our changes for postmarketOS (its start in linux.bin is the OS tiles kit's)
cp "$R/nanoapps/tiles.patch" "$OUT/src/nanoapps/"
cp -R "$R/pmos/tests" "$OUT/src/pmos-tests"
# our buffyboard's build (mac/rootfs/usr/bin/buffyboard; GPL-3.0)
mkdir -p "$OUT/src/buffyboard"
cp "$R/pmos/buffyboard/build.sh" "$R/pmos/buffyboard/sysroot.py" "$R/pmos/buffyboard/scale_font.py" \
	"$R/pmos/buffyboard/buffyboard-nano.patch" "$OUT/src/buffyboard/"
cp "$HERE/templeos-LICENSES/GPL-3.0.txt" "$OUT/LICENSES/"
cp "$HERE/copy-pmos.sh" "$HERE/eject-ipod.sh" "$OUT/"
cp "$HERE/pmos-README.txt" "$OUT/README.txt"
cp "$R/LICENSE" "$OUT/LICENSES/MIT.txt"
cp "$HERE/os-tiles-LICENSES/NanoApps-LICENSE.txt" "$OUT/LICENSES/"
cp "$HERE/pmos-SOURCES.txt" "$OUT/SOURCES.txt"
cp "$TILES/SHA256SUMS.txt" "$OUT/tiles-SHA256SUMS.txt"
basename "$TILES" > "$OUT/tiles-NAME.txt"
chmod 755 "$OUT/copy-pmos.sh" "$OUT/eject-ipod.sh" "$OUT/mac/make-pmos-image.sh" "$OUT/mac/mkpmos.py"
(cd "$OUT" && find . -type f ! -name SHA256SUMS.txt ! -name .DS_Store | sed 's|^\./||' | LC_ALL=C sort | while read -r f; do sha256 "$f"; done > SHA256SUMS.txt)
echo "made $OUT ($(( $(du -sk "$OUT" | cut -f1) / 1024 )) MB)"
