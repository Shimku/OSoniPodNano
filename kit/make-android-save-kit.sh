#!/bin/sh
# SPDX-License-Identifier: MIT
# Assemble saving for Android (android-save), the opt-in step on top of a
# tiles kit whose linux.bin has the save driver (make os-tiles SAVE=1) and
# whose Android tile grants the write pool when iOS/save-tiles says on
# (NanoApps claude/android-save):
#   sh make-android-save-kit.sh TILES_KIT_DIR OUT_DIR
# The kit carries iOS/save-tiles ("on") and the empty data file (made here
# by android/mkdata.sh, 64 MB ext4, kept gzipped; the copy script unpacks
# one for each release), plus the tiles kit's SHA256SUMS.txt: its copy
# script checks the iPod has that kit's linux.bin and Android tile.
set -eu
[ $# = 2 ] || { sed -n '3,11p' "$0"; exit 2; }
TK=$(cd "$1" && pwd); OUT=$2
HERE=$(cd "$(dirname "$0")" && pwd)
sha256() { if command -v sha256sum >/dev/null 2>&1; then sha256sum "$@"; else shasum -a 256 "$@"; fi; }
[ -f "$TK/SHA256SUMS.txt" ] && [ -f "$TK/iPod/iOS/linux.bin" ] || { echo "$TK is not a tiles kit"; exit 1; }
LC_ALL=C grep -a -q "/iOS/save-tiles" "$TK/iPod/Apps/Android.nanoapp/app.hbapp" || { echo "that kit's Android tile grants no write pool (no iOS/save-tiles)"; exit 1; }
# (the kernel in linux.bin is compressed: whether it has the save driver
# cannot be read from it here; tests/android_tile_emu.py --save shows it saves)
rm -rf "$OUT"; mkdir -p "$OUT/iPod/iOS" "$OUT/data" "$OUT/LICENSES"
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
printf 'on\n' > "$OUT/iPod/iOS/save-tiles"
sh "$HERE/../android/mkdata.sh" "$T/data.img" 64 >/dev/null
gzip -9 -n -c "$T/data.img" > "$OUT/data/data-empty.img.gz"
printf 'data-empty-img %s\n' "$(sha256 "$T/data.img" | cut -d' ' -f1)" > "$OUT/data/DATA.txt"
cp "$TK/SHA256SUMS.txt" "$OUT/tiles-SHA256SUMS.txt"
basename "$TK" > "$OUT/tiles-NAME.txt"
cp "$HERE/copy-android-save.sh" "$HERE/eject-ipod.sh" "$OUT/"
cp "$HERE/android-save-README.txt" "$OUT/README.txt"
cp "$HERE/os-tiles-LICENSES/OSoniPodNano-LICENSE.txt" "$OUT/LICENSES/"
(cd "$OUT" && find . -type f ! -name SHA256SUMS.txt | sed 's|^\./||' | LC_ALL=C sort | while read -r f; do sha256 "$f"; done > SHA256SUMS.txt)
echo "made $OUT ($(du -sh "$OUT" | cut -f1))"
