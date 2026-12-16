#!/bin/sh
# SPDX-License-Identifier: MIT
# Makes the Firefox OS image for the iPod on this computer (a Mac or Linux):
# images/iPod/Android/android-firefoxos.sqfs, which the Firefox OS tile
# starts (next to the Android images, as it starts the way they do). Its inputs:
# - your Android 4.0 image (the android-images kit made it next to this
#   kit: ../android-images-*/images/iPod/Android/android-4.0.sqfs; or
#   ANDROID40=/path/to/android-4.0.sqfs): Gonk, Firefox OS's base;
# - Mozilla's Firefox OS 1.0 engine and apps (Gaia), February 2013,
#   downloaded here from Mozilla's archive (about 100 MB; or taken from
#   an earlier Firefox OS kit's dl/ next to this one) and checked against
#   their SHA-256.
# mac/fxbuild.sh puts them together (our four small programs for the
# iPod come built, in mac/prebuilt/) and makes one read-only squashfs file
# (about 140 MB). It then compares what is inside with the tested build
# (mac/IMAGE-CONTENTS.txt: each file's SHA-256, permissions, each link):
# another mksquashfs can pack the same files into a different file.
#
#   sh mac/make-firefoxos-image.sh --build-tools   once: unsquashfs and
#                                                  mksquashfs 4.6.1, here
#   sh mac/make-firefoxos-image.sh                 make the image
#
# Needs python3, curl, and for --build-tools a C compiler and make (a Mac:
# xcode-select --install). Writes only inside this kit's folder: tools/,
# dl/, work/ and images/. The iPod is not touched (copy-firefoxos.sh does
# the copy).
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
KIT=$(dirname "$HERE")
OUT="$KIT/images"
DL="$KIT/dl"
for d in /usr/local/bin /opt/homebrew/bin; do
	[ -d "$d" ] && PATH="$PATH:$d"
done
PATH="$KIT/tools/bin:$PATH"
export PATH
die() { echo "STOPPED: $*"; exit 1; }
sha256() { python3 -I -c 'import hashlib, sys
h = hashlib.sha256()
with open(sys.argv[1], "rb") as f:
    for b in iter(lambda: f.read(1 << 20), b""):
        h.update(b)
print(h.hexdigest())' "$1"; }
command -v python3 >/dev/null || die "python3 is needed (a Mac: xcode-select --install)"
command -v curl >/dev/null || die "curl is needed"

# --build-tools: squashfs-tools 4.6.1 and lz4, the same sources and the same
# build as the android-images kit's (each checked by its SHA-256)
LZ4_URL=https://github.com/lz4/lz4/releases/download/v1.10.0/lz4-1.10.0.tar.gz
LZ4_SHA=537512904744b35e232912055ccf8ec66d768639ff3abe5788d90d792ec5f48b
SQ_URL=https://github.com/plougher/squashfs-tools/releases/download/4.6.1/squashfs-tools-4.6.1.tar.gz
SQ_SHA=94201754b36121a9f022a190c75f718441df15402df32c2b520ca331a107511c
get_src() { # URL SHA: into tools/src (or an android-images kit's, next to this one), checked, unpacked
	f="$KIT/tools/src/$(basename "$1")"
	if [ ! -f "$f" ]; then
		for o in "$KIT"/../android-images-*/tools/src/"$(basename "$1")"; do
			[ -f "$o" ] && cp "$o" "$f" && echo "  reusing $(basename "$1") from $(cd "$(dirname "$o")/../.." && pwd)" && break
		done
	fi
	if [ ! -f "$f" ]; then
		curl -fL --retry 3 -o "$f.part" "$1" && mv "$f.part" "$f" || die "download of $1 failed"
	fi
	[ "$(sha256 "$f")" = "$2" ] || { rm -f "$f"; die "$(basename "$f"): SHA-256 does not match (run this again)"; }
	(cd "$KIT/tools/src" && tar xf "$f") || die "unpacking $(basename "$f") failed"
}
if [ "${1:-}" = --build-tools ]; then
	command -v cc >/dev/null && command -v make >/dev/null || die "no compiler (a Mac: xcode-select --install), then run this again"
	S="$KIT/tools/src"
	mkdir -p "$S" "$KIT/tools/bin" || die "cannot make $KIT/tools"
	get_src "$LZ4_URL" "$LZ4_SHA"; get_src "$SQ_URL" "$SQ_SHA"
	L="$S/lz4-1.10.0/lib"
	echo "== lz4 (static library)"
	make -C "$L" liblz4.a > "$S/lz4.log" 2>&1 || die "lz4 build failed: $S/lz4.log"
	echo "== unsquashfs and mksquashfs 4.6.1 (gzip and lz4)"
	make -C "$S/squashfs-tools-4.6.1/squashfs-tools" mksquashfs unsquashfs GZIP_SUPPORT=1 LZ4_SUPPORT=1 XZ_SUPPORT=0 \
		LZO_SUPPORT=0 LZMA_XZ_SUPPORT=0 ZSTD_SUPPORT=0 EXTRA_CFLAGS="-std=gnu99 -I$L" EXTRA_LDFLAGS="-L$L" \
		> "$S/squashfs.log" 2>&1 || die "squashfs-tools build failed: $S/squashfs.log"
	cp "$S/squashfs-tools-4.6.1/squashfs-tools/mksquashfs" "$S/squashfs-tools-4.6.1/squashfs-tools/unsquashfs" "$KIT/tools/bin/" ||
		die "copy failed"
	echo "FXOS_TOOLS_OK: $KIT/tools/bin/unsquashfs and mksquashfs"
	exit 0
fi

for t in unsquashfs mksquashfs; do
	command -v $t >/dev/null || die "no $t: sh $HERE/make-firefoxos-image.sh --build-tools first"
	v=$($t -version 2>/dev/null | sed -n "s/^$t version \([0-9.]*\).*/\1/p" | head -n 1)
	case "$v" in 4.[6-9]*|[5-9]*) ;; *) die "$t $v: 4.6 or later needed (sh $HERE/make-firefoxos-image.sh --build-tools)" ;; esac
done
echo "tools: $(command -v unsquashfs), $(command -v mksquashfs) ($(mksquashfs -version | head -n 1))"

# your Android 4.0 image
A40=${ANDROID40:-}
if [ -z "$A40" ]; then
	# the newest android-images kit that has one (android-images-16 over -8:
	# by number, not by name)
	n=-1
	for f in "$KIT"/../android-images-*/images/iPod/Android/android-4.0.sqfs; do
		[ -f "$f" ] || continue
		k=${f%/images/iPod/Android/android-4.0.sqfs}; k=${k##*/android-images-}
		case $k in *[!0-9]*|'') continue;; esac
		[ "$k" -gt "$n" ] && { n=$k; A40=$f; }
	done
fi
[ -n "$A40" ] && [ -f "$A40" ] || die "no android-4.0.sqfs: make it with the android-images kit next to this one, or ANDROID40=/path/to/android-4.0.sqfs sh $0"
echo "Gonk:  $A40"

# Mozilla's Firefox OS 1.0 (the mozilla-b2g18_v1_0_0 nightly of 21 Feb 2013)
M=https://ftp.mozilla.org/pub/b2g/nightly/2013/02/2013-02-21-07-02-03-mozilla-b2g18_v1_0_0
mkdir -p "$DL" "$OUT/iPod/Android" || die "cannot make $DL"
for x in "b2g-18.0.en-US.eabi-arm.tar.gz 04fe38d7ab7d562429f4ffd000b02d4be812ca4a74a901035d4fd99ca2048d15" \
	"b2g-18.0.multi.linux-x86_64.tar.bz2 b5189c81baada24684179e0be3b6c8bdac887ff997486d3c8864c3c4c8980bbd"; do
	f=${x% *}; want=${x#* }
	# already downloaded by an earlier Firefox OS kit next to this one? (checked below all the same)
	if [ ! -f "$DL/$f" ]; then
		for o in "$KIT"/../firefoxos-*/dl/"$f"; do
			[ -f "$o" ] && cp "$o" "$DL/$f.part" && mv "$DL/$f.part" "$DL/$f" && echo "  reusing $f from $(cd "$(dirname "$o")/.." && pwd)" && break
		done
	fi
	if [ ! -f "$DL/$f" ]; then
		echo "== downloading $f from Mozilla's archive"
		curl -fL --retry 3 -o "$DL/$f.part" "$M/$f" && mv "$DL/$f.part" "$DL/$f" || die "download of $f failed"
	fi
	[ "$(sha256 "$DL/$f")" = "$want" ] || { rm -f "$DL/$f"; die "$f: SHA-256 does not match (run this again)"; }
	echo "  $f: checked"
done
rm -f "$OUT/BUILT-SHA256SUMS.txt" "$OUT/BUILT-CONTENTS.txt"
echo "== Firefox OS image (a few minutes)"
FX_WORK="$KIT/work" FX_PREBUILT="$HERE/prebuilt" sh "$HERE/fxbuild.sh" "$A40" "$DL/b2g-18.0.en-US.eabi-arm.tar.gz" \
	"$DL/b2g-18.0.multi.linux-x86_64.tar.bz2" "$OUT/iPod/Android/android-firefoxos.sqfs.part" > "$KIT/work.log" 2>&1 ||
	{ tail -5 "$KIT/work.log"; die "making the image failed (the whole log: $KIT/work.log)"; }
mv -f "$OUT/iPod/Android/android-firefoxos.sqfs.part" "$OUT/iPod/Android/android-firefoxos.sqfs" || die "move failed"
h=$(sha256 "$OUT/iPod/Android/android-firefoxos.sqfs")
echo "$h  iPod/Android/android-firefoxos.sqfs" > "$OUT/BUILT-SHA256SUMS.txt" || die "could not write BUILT-SHA256SUMS.txt"
# what went into it (fxbuild.sh's tree, $KIT/work/fx), against the tested build's
python3 -I - "$KIT/work/fx" "$HERE/IMAGE-CONTENTS.txt" "$OUT/BUILT-CONTENTS.txt" <<'EOF_PY' || die "could not list the image's contents"
import hashlib, os, stat, sys
top, tested, built = sys.argv[1:4]
lines = []
for d, ds, fs in os.walk(top):
    ds.sort()
    for n in sorted(ds + fs):
        p = os.path.join(d, n)
        r = os.path.relpath(p, top)
        st = os.lstat(p)
        if stat.S_ISLNK(st.st_mode):
            lines.append("l - %s %s" % (os.readlink(p), r))
        elif stat.S_ISDIR(st.st_mode):
            lines.append("d %04o - %s" % (stat.S_IMODE(st.st_mode), r))
        else:
            h = hashlib.sha256()
            with open(p, "rb") as f:
                for b in iter(lambda: f.read(1 << 20), b""):
                    h.update(b)
            lines.append("f %04o %s %s" % (stat.S_IMODE(st.st_mode), h.hexdigest(), r))
with open(built, "w") as f:
    f.write("".join(l + "\n" for l in lines))
try:
    want = open(tested).read().splitlines()
except OSError:
    print("  (no IMAGE-CONTENTS.txt to compare with)")
    sys.exit(0)
path = lambda l: l.split(" ", 3)[3]
a, b = {path(l): l for l in want}, {path(l): l for l in lines}
diff = sorted(k for k in set(a) | set(b) if a.get(k) != b.get(k))
if not diff:
    print("  contents: the same files as the tested build (%d)" % len(lines))
else:
    print("  contents: %d of %d differ from the tested build, the first: %s" % (len(diff), len(lines), ", ".join(diff[:4])))
    print("  (all of them: compare %s with %s)" % (built, tested))
EOF_PY
if grep -q "^$h  iPod/Android/android-firefoxos.sqfs\$" "$HERE/IMAGE-SHA256SUMS.txt" 2>/dev/null; then
	echo "  iPod/Android/android-firefoxos.sqfs: the same file as the tested build"
elif cmp -s "$OUT/BUILT-CONTENTS.txt" "$HERE/IMAGE-CONTENTS.txt"; then
	echo "  iPod/Android/android-firefoxos.sqfs: the same files as the tested build, packed differently (another mksquashfs): fine"
else
	echo "  iPod/Android/android-firefoxos.sqfs: differs from the tested build (the files above; say so when you send results)"
fi
echo "  $(( $(wc -c < "$OUT/iPod/Android/android-firefoxos.sqfs") / 1048576 )) MB"
echo "FXOS_IMAGE_OK: next, sh $KIT/copy-firefoxos.sh"
