#!/bin/sh
# SPDX-License-Identifier: MIT
# Makes Mac OS X 10.1 for the iPod on this computer (a Mac or Linux), in
# this kit's iPod/MacOSX folder. Its one input is the Internet Archive's
# copy of a PowerPC Mac's disk with Mac OS X 10.1 installed (item
# mac-ospuma, MacOSPuma.img, 1.1 GB), downloaded here and checked against
# its SHA-1 and SHA-256. Apple's software is NOT in this kit; it is only
# downloaded on this computer, for your own iPod.
#
#   sh mac/make-macosx-image.sh            make it
#   sh mac/make-macosx-image.sh --tools    only check the tools
#
# 1. QEMU for this computer (src/macosx/build-qemu.sh --host): the same
#    PowerPC Mac as the iPod's QEMU in iPod/MacOSX, built from QEMU 9.2.4's
#    source (download.qemu.org, checked) with our changes, about 3 minutes.
# 2. The download, about 1.1 GB from archive.org (it can take an hour or
#    more; run this again to go on where it stopped).
# 3. src/macosx/make-macosx-image.py: the disk's changes (in a disk of
#    their own, on top of the download), then the Mac started at the iPod's
#    shape, set up as a person would at its keyboard and mouse, and saved
#    running, about 10 minutes. Leave its window and this computer alone
#    meanwhile: it does not use your mouse or keyboard, but it needs the
#    CPU.
# 4. In iPod/MacOSX: the saved Mac (ram.img, dev.state, disk.qcow2), the
#    download as cheetah.qcow2 (the disk under it), run.txt with where the
#    saved Mac's input ring is; their check numbers in
#    BUILT-SHA256SUMS.txt. copy-macosx.sh then copies it all.
#
# Needs a C compiler, glib, pixman, ninja, pkg-config, curl and python3
# with venv (a Mac: xcode-select --install, then brew install glib pixman
# ninja pkg-config; Debian, Ubuntu: sudo apt install build-essential
# libglib2.0-dev libpixman-1-dev ninja-build pkg-config python3-venv
# curl), and about 6 GB free while it works (2 GB when it is done).
# Writes only inside this kit's folder: dl/, work/, iPod/MacOSX/,
# BUILT-SHA256SUMS.txt. The iPod is not touched.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
KIT=$(dirname "$HERE")
SRC="$KIT/src/macosx"
DL="$KIT/dl"
WK="$KIT/work"
M="$KIT/iPod/MacOSX"
URL="https://archive.org/download/mac-ospuma/MacOSPuma.img"
SIZE=1109000192
SHA1=54d7c82fba0e9e4051e1ad45c7c2d277447c5276
SHA256=@PUMA_SHA256@
for d in /usr/local/bin /opt/homebrew/bin; do
	[ -d "$d" ] && PATH="$PATH:$d"
done
export PATH
die() { echo "STOPPED: $*"; exit 1; }
digest() { python3 -I -c 'import hashlib, sys
h = hashlib.new(sys.argv[1])
with open(sys.argv[2], "rb") as f:
    for b in iter(lambda: f.read(1 << 20), b""):
        h.update(b)
print(h.hexdigest())' "$1" "$2"; }

ok=1
command -v python3 >/dev/null || { echo "missing: python3 (a Mac: xcode-select --install; Linux: the python3 package)"; ok=0; }
command -v curl >/dev/null || { echo "missing: curl"; ok=0; }
command -v cc >/dev/null || { echo "missing: a C compiler (a Mac: xcode-select --install; Debian, Ubuntu: build-essential)"; ok=0; }
for t in ninja pkg-config; do command -v $t >/dev/null || { echo "missing: $t (a Mac: brew install $t; Debian, Ubuntu: ninja-build, pkg-config)"; ok=0; }; done
if command -v pkg-config >/dev/null; then
	for p in glib-2.0 pixman-1; do pkg-config --exists $p || { echo "missing: $p (a Mac: brew install glib pixman; Debian, Ubuntu: libglib2.0-dev libpixman-1-dev)"; ok=0; }; done
fi
[ $ok = 1 ] || die "install what is missing, then run this again"
echo "tools: python3 $(python3 -I -c 'import platform; print(platform.python_version())'), $(command -v cc), $(command -v ninja), glib $(pkg-config --modversion glib-2.0), pixman $(pkg-config --modversion pixman-1)"
[ "${1:-}" = --tools ] && { echo "MACOSX_TOOLS_OK"; exit 0; }
for f in qemu-system-ppc openbios-ppc qemu_vga.ndrv vgabios-stdvga.bin run.txt.in; do
	[ -f "$M/$f" ] || die "no $M/$f: unpack the kit again"
done

# 1. this computer's QEMU
mkdir -p "$DL" "$WK"
if [ ! -x "$WK/qemu/host/qemu-system-ppc" ] || [ ! -x "$WK/qemu/host/qemu-io" ]; then
	echo "1. QEMU for this computer (about 3 minutes)"
	MACOSX_DL="$DL" MACOSX_WORK="$WK/qemu-build" sh "$SRC/build-qemu.sh" --host "$WK/qemu" || die "QEMU for this computer"
fi

# 2. the download (curl goes on where it stopped)
P="$DL/MacOSPuma.img"
if [ ! -f "$P" ] || [ "$(wc -c < "$P" | tr -d ' ')" != $SIZE ]; then
	echo "2. Mac OS X 10.1 from the Internet Archive (1.1 GB: this takes a while)"
	n=0
	until [ -f "$P.part" ] && [ "$(wc -c < "$P.part" | tr -d ' ')" = $SIZE ]; do
		n=$((n + 1)); [ $n -le 20 ] || die "the download keeps stopping; run this again later (it goes on where it stopped)"
		curl -fL -C - --retry 3 -o "$P.part" "$URL" || sleep 10
	done
	mv "$P.part" "$P"
fi
echo "2. checking the download"
[ "$(digest sha1 "$P")" = $SHA1 ] || die "$P is not the Internet Archive's MacOSPuma.img (its SHA-1 differs): delete it and run this again"
[ "$(digest sha256 "$P")" = $SHA256 ] || die "$P is not the MacOSPuma.img this was made for (its SHA-256 differs)"

# 3. the saved Mac
echo "3. Mac OS X set up for the iPod and saved (about 10 minutes)"
rm -rf "$WK/state"
python3 -I "$SRC/make-macosx-image.py" "$WK/qemu/host/qemu-system-ppc" "$M" "$P" "$WK/state" ||
	die "the Mac's set-up (its screenshots are in $WK/state/work)"

# 4. into iPod/MacOSX
echo "4. into iPod/MacOSX"
put() { rm -f "$2"; cp -c "$1" "$2" 2>/dev/null || cp --reflink=auto "$1" "$2" 2>/dev/null || cp "$1" "$2"; }
for f in ram.img dev.state disk.qcow2; do put "$WK/state/$f" "$M/$f" || die "could not copy $f"; done
put "$P" "$M/cheetah.qcow2" || die "could not copy the disk"
RING=$(cat "$WK/state/cuda-ring.txt")
sed "s/@CUDA_RING@/$RING/" "$M/run.txt.in" > "$M/run.txt" || die "run.txt"
rm -f "$M/warm.nkc"
(cd "$KIT" && for f in iPod/MacOSX/ram.img iPod/MacOSX/dev.state iPod/MacOSX/disk.qcow2 iPod/MacOSX/cheetah.qcow2 iPod/MacOSX/run.txt; do
	echo "$(digest sha256 "$f")  $f"; done > BUILT-SHA256SUMS.txt) || die "BUILT-SHA256SUMS.txt"
echo "Mac OS X is in $M ($(du -sh "$M" | cut -f1)). Next: sh copy-macosx.sh --check, then sh copy-macosx.sh (README.txt, step 3)."
echo "MACOSX_IMAGE_OK"
