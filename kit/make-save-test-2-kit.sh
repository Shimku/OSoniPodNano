#!/bin/sh
# SPDX-License-Identifier: MIT
# Assemble the saving test's second step (save-test-2):
#   sh make-save-test-2-kit.sh SAVETEST_BIN SAVETEST_ZIP OUT_DIR
# SAVETEST_BIN: make os-tiles SAVE=1 TILE_ARGS="nano7.savetest=2"
#   (build/os/linux-os.bin; the kit's iOS/savetest.bin)
# SAVETEST_ZIP: NanoApps claude/save-test, ./start package savetest
#   (build/packages/savetest.zip: the Save Test tile, as in save-test-1)
# The two test files (1 MB each, iOS/savetest2.img and iOS/savetest2-new.bin)
# are made here from fixed patterns.
set -eu
[ $# = 3 ] || { sed -n '3,9p' "$0"; exit 2; }
BIN=$1; ZIP=$2; OUT=$3
HERE=$(cd "$(dirname "$0")" && pwd)
sha256() { if command -v sha256sum >/dev/null 2>&1; then sha256sum "$@"; else shasum -a 256 "$@"; fi; }
grep -a -q "nano7.savetest=2" "$BIN" || { echo "$BIN was not made with TILE_ARGS=nano7.savetest=2"; exit 1; }
rm -rf "$OUT"; mkdir -p "$OUT/iPod/iOS" "$OUT/iPod/Apps/SaveTest.nanoapp" "$OUT/LICENSES"
cp "$BIN" "$OUT/iPod/iOS/savetest.bin"
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
(cd "$T" && unzip -q "$ZIP")
for f in app.hbapp icon.bin manifest.napp; do
	s=$(find "$T" -path "*.nanoapp/$f" | head -n 1)
	[ -n "$s" ] || { echo "the package has no .nanoapp/$f"; exit 1; }
	cp "$s" "$OUT/iPod/Apps/SaveTest.nanoapp/$f"
done
LC_ALL=C grep -a -q "savetest.bin" "$OUT/iPod/Apps/SaveTest.nanoapp/app.hbapp" || { echo "that tile does not start savetest.bin"; exit 1; }
LC_ALL=C grep -a -q "/iOS/linux.bin" "$OUT/iPod/Apps/SaveTest.nanoapp/app.hbapp" && { echo "that tile names linux.bin"; exit 1; }
python3 - "$OUT/iPod/iOS" <<'PY'
import hashlib, sys
for name, tag in (("savetest2.img", b"save-test-2 old %d"), ("savetest2-new.bin", b"save-test-2 new %d")):
    open("%s/%s" % (sys.argv[1], name), "wb").write(b"".join(hashlib.sha256(tag % i).digest() * 128 for i in range(256)))
PY
cp "$HERE/copy-save-test-2.sh" "$OUT/"
cp "$HERE/save-test-2-README.txt" "$OUT/README.txt"
for f in GPL-2.0.txt iOSOniPodNano-LICENSE.txt musl-COPYRIGHT.txt NanoApps-LICENSE.txt OSoniPodNano-LICENSE.txt \
	Tiny-2.1-LICENSE.txt llama2.c-LICENSE.txt; do cp "$HERE/os-tiles-LICENSES/$f" "$OUT/LICENSES/"; done
(cd "$OUT" && find . -type f ! -name SHA256SUMS.txt | sed 's|^\./||' | LC_ALL=C sort | while read -r f; do sha256 "$f"; done > SHA256SUMS.txt)
echo "made $OUT ($(du -sh "$OUT" | cut -f1))"
