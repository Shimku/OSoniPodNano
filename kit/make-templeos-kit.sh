#!/bin/sh
# SPDX-License-Identifier: MIT
# Assemble the TempleOS kit (templeos-5).
#   sh kit/make-templeos-kit.sh TILE_ZIP IMAGE OS_TILES_KIT_DIR OUT_DIR
# TILE_ZIP: NanoApps' TempleOS Home tile (./start package templeos:
# TempleOS.nanoapp); IMAGE: templeos/make-templeos-image.sh's
# templeos.sqfs; OS_TILES_KIT_DIR: the OS tiles kit whose linux.bin starts
# TempleOS (its SHA256SUMS.txt; templeos/tests/templeos_emu.py passed
# with it). The kit has no linux.bin of its own.
set -eu
[ $# = 4 ] || { sed -n '3,9p' "$0"; exit 2; }
TILE=$1; IMG=$2; TILES=$3; OUT=$4
HERE=$(cd "$(dirname "$0")" && pwd); R="$HERE/.."
# "SHA-256  NAME" as sha256sum prints it, with python3 (a Mac or Linux)
sha256() { python3 -I -c 'import hashlib, sys
h = hashlib.sha256()
with open(sys.argv[1], "rb") as f:
    for b in iter(lambda: f.read(1 << 20), b""):
        h.update(b)
print(h.hexdigest() + "  " + sys.argv[1])' "$1"; }
[ -f "$TILES/SHA256SUMS.txt" ] || { echo "no $TILES/SHA256SUMS.txt"; exit 1; }
grep -q "  iPod/iOS/linux.bin\$" "$TILES/SHA256SUMS.txt" || { echo "$TILES has no linux.bin"; exit 1; }
[ "$(head -c 4 "$IMG" | od -An -c | tr -d ' ')" = hsqs ] || { echo "$IMG is not a squashfs image"; exit 1; }
[ ! -e "$OUT" ] || { echo "$OUT exists; pick a new folder"; exit 1; }
mkdir -p "$OUT/iPod/TempleOS" "$OUT/iPod/Apps" "$OUT/LICENSES" "$OUT/src/nanoapps"
cp "$IMG" "$OUT/iPod/TempleOS/templeos.sqfs"
cp "$R/templeos/templeos.sh" "$OUT/iPod/TempleOS/"
python3 -I -c 'import sys, zipfile; zipfile.ZipFile(sys.argv[1]).extractall(sys.argv[2])' "$TILE" "$OUT/iPod/Apps"
for f in manifest.napp app.hbapp icon.bin; do [ -f "$OUT/iPod/Apps/TempleOS.nanoapp/$f" ] || { echo "no TempleOS.nanoapp/$f in $TILE"; exit 1; }; done
[ "$(ls "$OUT/iPod/Apps")" = TempleOS.nanoapp ] || { echo "$TILE has more than TempleOS.nanoapp"; exit 1; }
# our changes for TempleOS (its start in linux.bin is the OS tiles kit's)
cp -R "$R/templeos" "$OUT/src/"
cp "$R/nanoapps/tiles.patch" "$OUT/src/nanoapps/"
cp "$HERE/copy-templeos.sh" "$HERE/eject-ipod.sh" "$OUT/"
cp "$HERE/templeos-README.txt" "$OUT/README.txt"
cp "$HERE/templeos-SOURCES.txt" "$OUT/SOURCES.txt"
cp "$HERE/templeos-LICENSES/"* "$OUT/LICENSES/"
# QEMU (GPL-2.0) and musl in it, the tile (NanoApps), our scripts (OSoniPodNano)
for f in GPL-2.0.txt musl-COPYRIGHT.txt NanoApps-LICENSE.txt OSoniPodNano-LICENSE.txt; do cp "$HERE/os-tiles-LICENSES/$f" "$OUT/LICENSES/"; done
cp "$TILES/SHA256SUMS.txt" "$OUT/tiles-SHA256SUMS.txt"
basename "$TILES" > "$OUT/tiles-NAME.txt"
chmod 755 "$OUT/copy-templeos.sh" "$OUT/eject-ipod.sh" "$OUT/iPod/TempleOS/templeos.sh"
(cd "$OUT" && find . -type f ! -name SHA256SUMS.txt ! -name .DS_Store | sed 's|^\./||' | LC_ALL=C sort | while read -r f; do sha256 "$f"; done > SHA256SUMS.txt)
echo "made $OUT ($(( $(du -sk "$OUT" | cut -f1) / 1024 )) MB)"
