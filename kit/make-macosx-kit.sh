#!/bin/sh
# SPDX-License-Identifier: MIT
# Assemble the Mac OS X kit (no Apple files in it: mac/make-macosx-image.sh
# makes Mac OS X on each computer from the Internet Archive's copy).
#   sh kit/make-macosx-kit.sh QEMU_OUT TILE_DIR OUT_DIR
# QEMU_OUT: macosx/build-qemu.sh's output (the iPod's qemu-system-ppc and
# its firmware); TILE_DIR: the Mac OS X tile from NanoApps (manifest.napp,
# app.hbapp, icon.bin; nanoapps/tiles.patch). nanokern is built here
# (nanokern/build.sh) and packed with the shim and device tree of the
# Linux build (build/shim.bin, build/os/os-off.dtb: make os-tiles).
set -eu
[ $# = 3 ] || { sed -n '3,10p' "$0"; exit 2; }
Q=$1; TILE=$2; OUT=$3
HERE=$(cd "$(dirname "$0")" && pwd); R=$(cd "$HERE/.." && pwd)
sha256() { python3 -I -c 'import hashlib, sys
h = hashlib.sha256()
with open(sys.argv[1], "rb") as f:
    for b in iter(lambda: f.read(1 << 20), b""):
        h.update(b)
print(h.hexdigest() + "  " + sys.argv[1])' "$1"; }
for f in "$Q/qemu-system-ppc" "$Q/openbios-ppc" "$Q/qemu_vga.ndrv" "$Q/vgabios-stdvga.bin" "$TILE/manifest.napp" "$TILE/app.hbapp" \
	"$TILE/icon.bin" "$R/build/shim.bin" "$R/build/os/os-off.dtb"; do
	[ -f "$f" ] || { echo "no $f"; exit 1; }
done
[ ! -e "$OUT" ] || { echo "$OUT exists; pick a new folder"; exit 1; }
mkdir -p "$OUT/iPod/iOS" "$OUT/iPod/MacOSX" "$OUT/iPod/Apps/MacOSX.nanoapp" "$OUT/mac" "$OUT/src/macosx/qemu" "$OUT/src/nanoapps" "$OUT/LICENSES"
OUT=$(cd "$OUT" && pwd)
N="$OUT/build-nanokern"
sh "$R/nanokern/build.sh" "$N" >/dev/null
python3 "$R/pack_linux.py" "$R/build/shim.bin" "$N/nanokern.bin" "$R/build/os/os-off.dtb" "$OUT/iPod/iOS/macosx.bin" >/dev/null
rm -rf "$N"
for f in qemu-system-ppc openbios-ppc qemu_vga.ndrv vgabios-stdvga.bin; do cp "$Q/$f" "$OUT/iPod/MacOSX/$f"; done
cp "$R/macosx/run.txt.in" "$OUT/iPod/MacOSX/run.txt.in"
for f in manifest.napp app.hbapp icon.bin; do cp "$TILE/$f" "$OUT/iPod/Apps/MacOSX.nanoapp/$f"; done
# the builder: this computer's QEMU (from QEMU's source and ours), the
# Mac's set-up and save; the download's SHA-256 written in
P=$(sed -n 's/^PUMA_SHA256=//p' "$R/macosx/puma.txt")
[ ${#P} = 64 ] || { echo "no PUMA_SHA256 in macosx/puma.txt"; exit 1; }
sed "s/@PUMA_SHA256@/$P/" "$R/macosx/make-macosx-image.sh" > "$OUT/mac/make-macosx-image.sh"
for f in build-qemu.sh make-macosx-image.py macdrive.py run.txt.in; do cp "$R/macosx/$f" "$OUT/src/macosx/"; done
for f in qemu-9.2.4-nano.patch qemu-9.2.4-ppc.patch nano-display.c nano-display-timing.patch nano-display-mac.patch nano-ui.c nano-ui.h \
	nano-pv.c nano-prof.c hot-functions.txt; do cp "$R/macosx/qemu/$f" "$OUT/src/macosx/qemu/"; done
cp "$R/nanoapps/tiles.patch" "$OUT/src/nanoapps/"
sed "s/^NAME=macosx-[^a-z0-9-]*.*\$/NAME=$(basename "$OUT")/" "$HERE/copy-macosx.sh" > "$OUT/copy-macosx.sh"
grep -q "^NAME=$(basename "$OUT")\$" "$OUT/copy-macosx.sh" || { echo "copy-macosx.sh has no NAME line to set"; exit 1; }
cp "$HERE/eject-ipod.sh" "$OUT/"
sed "s/@NAME@/$(basename "$OUT")/g" "$HERE/macosx-README.txt" > "$OUT/README.txt"
cp "$HERE/macosx-SOURCES.txt" "$OUT/SOURCES.txt"
for f in GPL-2.0.txt GPL-3.0.txt LGPL-2.1.txt LGPL-3.0.txt libffi-LICENSE.txt pcre2-LICENCE.txt pixman-COPYING.txt zlib-LICENSE.txt; do
	cp "$HERE/templeos-LICENSES/$f" "$OUT/LICENSES/" 2>/dev/null || cp "$HERE/os-tiles-LICENSES/$f" "$OUT/LICENSES/"
done
for f in musl-COPYRIGHT.txt NanoApps-LICENSE.txt OSoniPodNano-LICENSE.txt; do cp "$HERE/os-tiles-LICENSES/$f" "$OUT/LICENSES/"; done
chmod 755 "$OUT/copy-macosx.sh" "$OUT/eject-ipod.sh" "$OUT/mac/make-macosx-image.sh"
# nothing from this computer's paths or login in the kit
LOGIN=$(id -un)
if grep -rl -e "/Users/" -e "$LOGIN" "$OUT/iPod" "$OUT/mac" "$OUT/src" 2>/dev/null | grep -v '/make-macosx-image.py$'; then
	echo "a local path or the login name is in the files above"; exit 1
fi
grep -n "/Users/" "$OUT/src/macosx/make-macosx-image.py" | grep -v "/Users/fbob" && { echo "a local path in make-macosx-image.py"; exit 1; }
(cd "$OUT" && find . -type f ! -name SHA256SUMS.txt ! -name .DS_Store | sed 's|^\./||' | LC_ALL=C sort | while read -r f; do sha256 "$f"; done > SHA256SUMS.txt)
echo "made $OUT ($(( $(du -sk "$OUT" | cut -f1) / 1024 )) MB)"
