#!/bin/sh
# SPDX-License-Identifier: MIT
# Makes the webOS image for the iPod on this computer (a Mac or Linux):
# images/iPod/webOS/webos.sqfs. Its one input is Palm's webOS Doctor for
# the Pixi Plus (webOS 1.4.5), downloaded here from the Internet Archive
# (about 216 MB) and checked against its SHA-256. Palm's software is NOT
# in this kit; it is only downloaded on this computer, for your own iPod.
# mkwebos.py puts the phone's root file system, unchanged, into one
# read-only squashfs file (about 205 MB), and makes Palm's wallpaper
# 320 x 576 (the screen webOS draws on the iPod; webos.sh uses it in RAM):
# images/iPod/webOS/wallpaper.png.
#
#   sh mac/make-webos-image.sh                make the image
#   sh mac/make-webos-image.sh --tools        only check the tools
#
# Needs mksquashfs 4.6 or later with lz4: the one android-images' --tools
# made (android-images-*/tools/bin, next to this kit), Homebrew's, or
# Linux's squashfs-tools (Ubuntu 24.04 and later); and python3. Only POSIX
# sh and python3 -I (no tools of one system: the same on a Mac and on
# Linux). Writes only inside this kit's folder: the download in
# dl/, the image in images/iPod/webOS/, its check number in
# images/BUILT-SHA256SUMS.txt. The iPod is not touched (copy-webos.sh does
# the copy).
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
KIT=$(dirname "$HERE")
OUT="$KIT/images"
DL="$KIT/dl"
for d in /usr/local/bin /opt/homebrew/bin; do
	[ -d "$d" ] && PATH="$PATH:$d"
done
# tools a kit built (android-images' --build-tools) come before the system's:
# Ubuntu 22.04's own mksquashfs is 4.5, too old for this image
for d in "$KIT"/../android-images-*/tools/bin "$KIT/tools/bin"; do
	[ -d "$d" ] && PATH="$d:$PATH"
done
export PATH
die() { echo "STOPPED: $*"; exit 1; }
# SHA-256 of a file, with python3 (the same on every system)
sha256() { python3 -I -c 'import hashlib, sys
h = hashlib.sha256()
with open(sys.argv[1], "rb") as f:
    for b in iter(lambda: f.read(1 << 20), b""):
        h.update(b)
print(h.hexdigest())' "$1"; }

ok=1
command -v python3 >/dev/null || { echo "missing: python3 (a Mac: xcode-select --install; Linux: the python3 package)"; ok=0; }
if command -v mksquashfs >/dev/null; then
	v=$(mksquashfs -version 2>/dev/null | sed -n 's/^mksquashfs version \([0-9.]*\).*/\1/p' | head -n 1)
	case "$v" in 4.[6-9]*|[5-9]*) ;; *) echo "mksquashfs $v: 4.6 or later needed"; ok=0 ;; esac
	{ mksquashfs -help 2>&1; mksquashfs -help-section compression 2>&1; } | grep -q lz4 || { echo "this mksquashfs has no lz4"; ok=0; }
else
	echo "missing: mksquashfs (android-images' sh mac/make-android-images.sh --tools makes one; Linux: the squashfs-tools package)"; ok=0
fi
[ $ok = 1 ] || die "install what is missing, then run this again"
echo "tools: python3 $(python3 -I -c 'import platform; print(platform.python_version())'), $(command -v mksquashfs) ($(mksquashfs -version | head -n 1))"
[ "${1:-}" = --tools ] && { echo "WEBOS_TOOLS_OK"; exit 0; }

mkdir -p "$OUT/iPod/webOS" "$DL" || die "cannot make $OUT"
rm -f "$OUT/BUILT-SHA256SUMS.txt"
# an earlier webOS kit's download next to this one: used again (mkwebos.py
# checks it by its SHA-256 all the same)
JAR=webosdoctorp121ewweu-wr.jar
if [ ! -f "$DL/$JAR" ]; then
	for d in "$KIT"/../webos-*/dl; do
		[ -f "$d/$JAR" ] && [ "$(cd "$d" && pwd)" != "$(cd "$DL" && pwd)" ] || continue
		ln "$d/$JAR" "$DL/$JAR" 2>/dev/null || cp "$d/$JAR" "$DL/$JAR" || continue
		echo "  reusing $JAR from $(cd "$d/.." && pwd)/dl"
		break
	done
fi
echo "== webOS 1.4.5 image (Palm Pixi Plus): about 216 MB to download from the Internet Archive the first time"
MKSQUASHFS=$(command -v mksquashfs) python3 -I "$HERE/mkwebos.py" "$DL" "$OUT/iPod/webOS/webos.sqfs.part" "$OUT/iPod/webOS/wallpaper.png" \
	|| die "making the image failed (the text above says why)"
mv -f "$OUT/iPod/webOS/webos.sqfs.part" "$OUT/iPod/webOS/webos.sqfs" || die "move failed"
for f in iPod/webOS/webos.sqfs iPod/webOS/wallpaper.png; do
	h=$(sha256 "$OUT/$f") && [ -n "$h" ] || die "could not read $OUT/$f"
	echo "$h  $f"
done > "$OUT/BUILT-SHA256SUMS.txt" || die "could not write $OUT/BUILT-SHA256SUMS.txt"
h=$(sed -n 's/^\([0-9a-f]*\)  iPod\/webOS\/webos.sqfs$/\1/p' "$OUT/BUILT-SHA256SUMS.txt")
# a line per tested build (Homebrew's mksquashfs and the 4.6.1 that
# android-images' --tools makes pack the same files differently; both tested)
if grep -q "^$h  iPod/webOS/webos.sqfs\$" "$HERE/IMAGE-SHA256SUMS.txt"; then echo "  iPod/webOS/webos.sqfs: the same file as the tested build"
else echo "  iPod/webOS/webos.sqfs: differs from the tested build (made from the same checked download; say so when you send results)"; fi
echo "  $(( $(du -sk "$OUT/iPod/webOS" | cut -f1) / 1024 )) MB in $OUT/iPod/webOS"
echo "WEBOS_IMAGE_OK: next, sh $KIT/copy-webos.sh"
