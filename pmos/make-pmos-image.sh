#!/bin/sh
# SPDX-License-Identifier: MIT
# Makes the postmarketOS image for the iPod on this computer (a Mac or
# Linux): images/iPod/postmarketOS/pmos.sqfs. Its inputs are postmarketOS's
# and Alpine's own armv7 packages, downloaded here from their servers
# (about 15 MB) and checked: the package lists by their signatures (keys/,
# the same keys postmarketOS installs), every package against the list.
# mkpmos.py unpacks them the way apk would and makes one read-only
# squashfs file (about 28 MB). pmos.lock names the packages and versions
# of the tested build; the servers keep only each package's newest build,
# so a package updated since then comes in its newer version (it says so).
# It then compares what is inside the image with the tested build
# (mac/IMAGE-CONTENTS.txt: each file's SHA-256, permissions and owner,
# each link): another mksquashfs can pack the same files into a different
# file.
#
#   sh mac/make-pmos-image.sh                make the image
#   sh mac/make-pmos-image.sh --tools        only check the tools
#
# Needs mksquashfs 4.6 or later with lz4 (android-images' --tools makes one,
# Homebrew's, or Linux's squashfs-tools), python3, curl and openssl. Only
# POSIX sh and python3 -I. Writes only inside this kit's folder: the
# downloads in dl/, the image in images/iPod/postmarketOS/, its check
# number in images/BUILT-SHA256SUMS.txt and its list of files in
# images/BUILT-CONTENTS.txt. The iPod is not touched
# (copy-pmos.sh does the copy).
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
KIT=$(dirname "$HERE")
OUT="$KIT/images"
DL="$KIT/dl"
for d in /usr/local/bin /opt/homebrew/bin; do
	[ -d "$d" ] && PATH="$PATH:$d"
done
for d in "$KIT"/../android-images-*/tools/bin "$KIT/tools/bin"; do
	[ -d "$d" ] && PATH="$d:$PATH"
done
export PATH
die() { echo "STOPPED: $*"; exit 1; }
sha256() { python3 -I -c 'import hashlib, sys
h = hashlib.sha256()
with open(sys.argv[1], "rb") as f:
    for b in iter(lambda: f.read(1 << 20), b""):
        h.update(b)
print(h.hexdigest())' "$1"; }
ok=1
command -v python3 >/dev/null || { echo "missing: python3 (a Mac: xcode-select --install; Linux: the python3 package)"; ok=0; }
command -v curl >/dev/null || { echo "missing: curl"; ok=0; }
command -v openssl >/dev/null || { echo "missing: openssl"; ok=0; }
if command -v mksquashfs >/dev/null; then
	v=$(mksquashfs -version 2>/dev/null | sed -n 's/^mksquashfs version \([0-9.]*\).*/\1/p' | head -n 1)
	case "$v" in 4.[6-9]*|[5-9]*) ;; *) echo "mksquashfs $v: 4.6 or later needed"; ok=0 ;; esac
	{ mksquashfs -help 2>&1; mksquashfs -help-section compression 2>&1; } | grep -q lz4 || { echo "this mksquashfs has no lz4"; ok=0; }
else
	echo "missing: mksquashfs (android-images' sh mac/make-android-images.sh --tools makes one; Linux: the squashfs-tools package)"; ok=0
fi
[ $ok = 1 ] || die "install what is missing, then run this again"
echo "tools: python3 $(python3 -I -c 'import platform; print(platform.python_version())'), $(command -v mksquashfs) ($(mksquashfs -version | head -n 1))"
[ "${1:-}" = --tools ] && { echo "PMOS_TOOLS_OK"; exit 0; }
mkdir -p "$OUT/iPod/postmarketOS" "$DL" || die "cannot make $OUT"
rm -f "$OUT/BUILT-SHA256SUMS.txt" "$OUT/BUILT-CONTENTS.txt"
echo "== postmarketOS 26.12 (Alpine 3.25, armv7): about 15 MB to download the first time"
PMOS_CONTENTS="$OUT/BUILT-CONTENTS.txt" MKSQUASHFS=$(command -v mksquashfs) python3 -I "$HERE/mkpmos.py" image "$HERE/pmos.lock" "$OUT/iPod/postmarketOS/pmos.sqfs.part" --cache "$DL" \
	|| die "making the image failed (the text above says why)"
mv -f "$OUT/iPod/postmarketOS/pmos.sqfs.part" "$OUT/iPod/postmarketOS/pmos.sqfs" || die "move failed"
h=$(sha256 "$OUT/iPod/postmarketOS/pmos.sqfs") && [ -n "$h" ] || die "could not read the image"
echo "$h  iPod/postmarketOS/pmos.sqfs" > "$OUT/BUILT-SHA256SUMS.txt" || die "could not write $OUT/BUILT-SHA256SUMS.txt"
# what is inside, against the tested build's list
python3 -I - "$OUT/BUILT-CONTENTS.txt" "$HERE/IMAGE-CONTENTS.txt" <<'EOF_PY' || die "could not compare the image's contents"
import sys
built, tested = sys.argv[1:3]
lines = open(built).read().splitlines()
try:
    want = open(tested).read().splitlines()
except OSError:
    print("  (no IMAGE-CONTENTS.txt to compare with)")
    sys.exit(0)
path = lambda l: l.split(" ", 4)[4]
a, b = {path(l): l for l in want}, {path(l): l for l in lines}
diff = sorted(k for k in set(a) | set(b) if a.get(k) != b.get(k))
if not diff:
    print("  contents: the same files as the tested build (%d)" % len(lines))
else:
    print("  contents: %d of %d differ from the tested build, the first: %s" % (len(diff), len(lines), ", ".join(diff[:4])))
    print("  (all of them: compare %s with %s)" % (built, tested))
EOF_PY
if grep -q "^$h  iPod/postmarketOS/pmos.sqfs\$" "$HERE/IMAGE-SHA256SUMS.txt" 2>/dev/null; then
	echo "  iPod/postmarketOS/pmos.sqfs: the same file as the tested build"
elif cmp -s "$OUT/BUILT-CONTENTS.txt" "$HERE/IMAGE-CONTENTS.txt"; then
	echo "  iPod/postmarketOS/pmos.sqfs: the same files as the tested build, packed differently (another mksquashfs): fine"
else
	echo "  iPod/postmarketOS/pmos.sqfs: differs from the tested build (newer packages above, or the files above; say so when you send results)"
fi
echo "  $(( $(du -sk "$OUT/iPod/postmarketOS" | cut -f1) / 1024 )) MB in $OUT/iPod/postmarketOS"
echo "PMOS_IMAGE_OK: next, sh $KIT/copy-pmos.sh"
