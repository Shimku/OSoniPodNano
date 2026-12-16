#!/bin/sh
# SPDX-License-Identifier: MIT
# The webOS kit's one copy step: puts webOS (the image and its wallpaper
# made on this computer with mac/make-webos-image.sh, and this kit's start
# script and helpers) in the iPod's webOS folder, and its Home tile
# (Apps/webOS.nanoapp) next to the others. The tile, and the Linux tile's
# "webos", start it. Plain file copies, nothing else.
#
#   sh copy-webos.sh           copy (iPod in Disk Mode)
#   sh copy-webos.sh --check   only look
#   sh copy-webos.sh --undo    put back what was there before
#
# Needs the OS tiles kit named in tiles-NAME.txt on the iPod first (its
# copy-os-tiles.sh): its linux.bin has what webOS needs.
# Before it changes anything it checks:
# - with nano7kit: a nano7kit backup (./start nabase backup) finished in the
#   last 2 hours, and the iPod is mounted where that backup found it
#   (without nano7kit it goes on; every file it replaces is saved anyway);
# - the iPod's iOS/linux.bin is that kit's (its check number in
#   tiles-SHA256SUMS.txt);
# - the image matches images/BUILT-SHA256SUMS.txt (written when it was made),
#   and the other files this kit's SHA256SUMS.txt;
# - there is room on the iPod.
# Each file it replaces is first copied to
# ~/nano7-tests/ipod-originals/webos-7/<time>/ and checked (each webOS kit
# keeps its own record, so --undo puts back what the one before left; up
# to webos-3 the record was ipod-originals/webos/). Each new file is
# copied under a temporary name, read back and checked.
# The same on a Mac and on Linux: POSIX sh, and python3 -I for check
# numbers, file times and the copies (data only: no Mac extras on the
# iPod's disk). The iPod is where nano7kit's backup found it, else the
# one disk with an Apps folder under /Volumes (a Mac) or /media, /run/media
# or /mnt (Linux).
#
# Settings for tests only: IPOD_VOLUME, IPOD_ORIGINALS, NABASE_BACKUPS,
# IPOD_TEST_DIR=1 (accept a plain folder as the iPod), IPOD_FREE_KB.
set -u

KIT=$(cd "$(dirname "$0")" && pwd)
ISUMS="$KIT/images/BUILT-SHA256SUMS.txt"
KSUMS="$KIT/SHA256SUMS.txt"
FSUMS="$KIT/tiles-SHA256SUMS.txt"
ORIG=${IPOD_ORIGINALS:-$HOME/nano7-tests/ipod-originals}
NAME=webos-7
SAVE_TOP=$ORIG/$NAME
RECORD="$SAVE_TOP/last-copy.txt"
FILES="webOS/webos.sh webOS/touchhid webOS/fbshim.so webOS/fbscale webOS/webos.sqfs webOS/wallpaper.png
Apps/webOS.nanoapp/manifest.napp Apps/webOS.nanoapp/app.hbapp Apps/webOS.nanoapp/icon.bin"
TNAME=$(cat "$KIT/tiles-NAME.txt" 2>/dev/null); TNAME=${TNAME:-the OS tiles kit}
MAX_AGE_MIN=120
SPARE_MB=10

die() {
	echo "STOPPED: $*"
	echo "Nothing more was changed. Send this Terminal text."
	exit 1
}
command -v python3 >/dev/null 2>&1 || die "python3 is needed (a Mac: xcode-select --install; Linux: the python3 package)"
# a file's SHA-256, and a copy of its data only, with python3 (the same on
# every system; on a Mac, cp would also write ._ files onto the iPod's disk)
sha() { python3 -I -c 'import hashlib, sys
h = hashlib.sha256()
with open(sys.argv[1], "rb") as f:
    for b in iter(lambda: f.read(1 << 20), b""):
        h.update(b)
print(h.hexdigest())' "$1"; }
cpdata() { python3 -I -c 'import shutil, sys; shutil.copyfile(sys.argv[1], sys.argv[2])' "$1" "$2"; }
size() { wc -c < "$1" | tr -d ' '; }
copy_checked() { # SRC DEST SHA
	mkdir -p "$(dirname "$2")" || return 1
	rm -f "$2.part"
	cpdata "$1" "$2.part" || { rm -f "$2.part"; return 1; }
	[ "$(sha "$2.part")" = "$3" ] || { rm -f "$2.part"; return 1; }
	mv -f "$2.part" "$2" || return 1
	[ "$(sha "$2")" = "$3" ]
}

MODE=copy
case "${1:-}" in
"") ;;
--check) MODE=check ;;
--undo) MODE=undo ;;
*) sed -n '8,10p' "$0"; exit 2 ;;
esac
[ -f "$FSUMS" ] || die "tiles-SHA256SUMS.txt is not next to this script"
LINUX_SHA=$(sed -n 's/^\([0-9a-f]\{64\}\)  iPod\/iOS\/linux.bin$/\1/p' "$FSUMS")
[ -n "$LINUX_SHA" ] || die "tiles-SHA256SUMS.txt has no linux.bin line"

# ---- the backup gate (same as the other kits) ------------------------------
BDIR=
for d in "${NABASE_BACKUPS:-}" "$PWD/build/nanoapps-base-backups" \
	"$HOME/nano7/nano7kit-nabase/build/nanoapps-base-backups" "$HOME/nano7/nano7kit/build/nanoapps-base-backups"; do
	if [ -n "$d" ] && [ -d "$d" ]; then BDIR=$d; break; fi
done
LAST=
if [ -z "$BDIR" ]; then
	echo "No nano7kit backup found: going on without one. Every file this replaces"
	echo "is saved first, and --undo puts it back."
else
	# the newest DIR/*/backup.json, if it is from the last MAX_AGE_MIN minutes
	LAST=$(python3 -I -c 'import glob, os, sys, time
d, age = sys.argv[1], float(sys.argv[2]) * 60
new = [p for p in glob.glob(os.path.join(d, "*", "backup.json")) if time.time() - os.path.getmtime(p) < age]
print(sorted(new)[-1] if new else "")' "$BDIR" "$MAX_AGE_MIN")
	[ -n "$LAST" ] || die "no backup from the last 2 hours in $BDIR. Run ./start nabase backup first and check it ends with NABASE_BACKUP_OK."
fi
BVOL=
[ -n "$LAST" ] && BVOL=$(sed -n 's/^  "volume": "\(.*\)",$/\1/p' "$LAST" | head -n 1)
VOL=${IPOD_VOLUME:-${BVOL:-/Volumes/IPOD}}
[ -z "$BVOL" ] || [ "$VOL" = "$BVOL" ] || die "the iPod is at $VOL but the backup was made from $BVOL"
if [ -z "${IPOD_VOLUME:-}" ] && [ -z "$BVOL" ] && [ ! -d "$VOL/Apps" ]; then
	found=; n=0
	for v in /Volumes/* /media/* /media/*/* /run/media/*/* /mnt/*; do
		[ -d "$v/Apps" ] && { [ -d "$v/NanoApps" ] || [ -d "$v/iOS" ]; } && { found=$v; n=$((n + 1)); }
	done
	[ $n -gt 1 ] && die "more than one iPod-like disk; say which: IPOD_VOLUME=/path/to/the/iPod sh $0"
	[ -n "$found" ] && VOL=$found
fi
[ -d "$VOL/Apps" ] || die "no iPod with NanoApps at $VOL (no Apps folder). Put it in Disk Mode and wait until it shows as a disk (Finder, or your file manager on Linux)."
if [ "${IPOD_TEST_DIR:-0}" != 1 ]; then
	mp=$(df -P "$VOL" | awk 'NR == 2 { for (i = 1; i <= 5; i++) $i = ""; sub(/^ +/, ""); print }')
	# macOS paths ignore case: /Volumes/IPOD also finds an iPod named "iPod"
	# (Mac-formatted, HFS+); go on with the name it is mounted as
	[ "$mp" != "$VOL" ] && [ "$mp" -ef "$VOL" ] && VOL=$mp
	[ "$mp" = "$VOL" ] || die "$VOL is not a mounted disk"
fi
echo "iPod:    $VOL"
[ -n "$LAST" ] && echo "Backup:  $(dirname "$LAST")"

# what each file should be: the image and wallpaper from
# images/BUILT-SHA256SUMS.txt, the rest from this kit's SHA256SUMS.txt (as
# iPod/PATH)
want() {
	case "$1" in
	webOS/webos.sqfs|webOS/wallpaper.png) [ -f "$ISUMS" ] && sed -n "s|^\([0-9a-f]\{64\}\)  iPod/$1\$|\1|p" "$ISUMS" ;;
	*) sed -n "s|^\([0-9a-f]\{64\}\)  iPod/$1\$|\1|p" "$KSUMS" ;;
	esac
}
src() { case "$1" in webOS/webos.sqfs|webOS/wallpaper.png) echo "$KIT/images/iPod/$1" ;; *) echo "$KIT/iPod/$1" ;; esac; }
cur() { if [ -f "$VOL/$1" ]; then sha "$VOL/$1"; else echo missing; fi; }
cur_linux=missing; [ -f "$VOL/iOS/linux.bin" ] && cur_linux=$(sha "$VOL/iOS/linux.bin")

if [ "$MODE" = check ]; then
	if [ "$cur_linux" = "$LINUX_SHA" ]; then echo "  iOS/linux.bin          $TNAME's (has what webOS needs)"
	else echo "  iOS/linux.bin          NOT $TNAME's: copy $TNAME first (its copy-os-tiles.sh)"; fi
	for f in $FILES; do
		w=$(want "$f"); c=$(cur "$f")
		if [ "$c" = missing ]; then st="not on the iPod"
		elif [ -n "$w" ] && [ "$c" = "$w" ]; then st="this kit's"
		else st="another file"; fi
		printf '  %-34s %s\n' "$f" "$st"
	done
	[ -f "$ISUMS" ] || echo "  (no image made yet: sh mac/make-webos-image.sh)"
	echo "WEBOS_CHECK_DONE (nothing was changed)"
	exit 0
fi

STAMP=$(date +%Y%m%d-%H%M%S)

if [ "$MODE" = undo ]; then
	[ -f "$RECORD" ] || die "no record of a copy in $SAVE_TOP; nothing to undo"
	[ "$(sed -n 's/^ipod //p' "$RECORD")" = "$VOL" ] || die "this kit was copied to another iPod place, not $VOL"
	OLD=$(sed -n 's/^saved-in //p' "$RECORD")
	for f in $FILES; do
		h=$(sed -n "s|^hash \([0-9a-f]*\) $f\$|\1|p" "$RECORD" | tail -n 1)
		[ -n "$h" ] || continue
		if [ "$(cur "$f")" != "$h" ]; then
			echo "left     $f (not the file this script copied)"
		elif [ -f "$OLD/$f" ]; then
			copy_checked "$OLD/$f" "$VOL/$f" "$(sha "$OLD/$f")" || die "putting back $f failed; the saved copy is in $OLD"
			echo "put back $f (the one that was there before)"
		else
			rm -f "$VOL/$f" || die "could not remove $f"
			echo "removed  $f (there was none before)"
		fi
	done
	rmdir "$VOL/webOS" 2>/dev/null && echo "removed  webOS (empty)"
	rmdir "$VOL/Apps/webOS.nanoapp" 2>/dev/null && echo "removed  Apps/webOS.nanoapp (empty)"
	sync
	mv "$RECORD" "$RECORD.undone-$STAMP"
	echo "WEBOS_UNDO_OK: eject the iPod (sh $(dirname "$0")/eject-ipod.sh, or Finder or the file manager)."
	exit 0
fi

# ---- copy -------------------------------------------------------------------
[ "$cur_linux" = "$LINUX_SHA" ] || die "the iPod's iOS/linux.bin is not $TNAME's (webOS needs its System V IPC). Copy $TNAME first (its copy-os-tiles.sh, or check with copy-os-tiles.sh --check)."
[ -f "$ISUMS" ] || die "no image made yet. On this computer: sh $KIT/mac/make-webos-image.sh (README.txt, step 1)"
grep -q "  iPod/webOS/wallpaper.png\$" "$ISUMS" || die "the image was made by an older webOS kit (no wallpaper.png): run sh $KIT/mac/make-webos-image.sh again"
echo "Checking the files..."
need=0
for f in $FILES; do
	w=$(want "$f"); s=$(src "$f")
	[ -n "$w" ] || die "no check number for $f in this kit"
	[ -f "$s" ] && [ "$(sha "$s")" = "$w" ] || die "$s changed or is missing (the image: run mac/make-webos-image.sh again; another file: copy the kit again)"
	[ "$(cur "$f")" = "$w" ] || need=$((need + $(size "$s") / 1024))
done
free=${IPOD_FREE_KB:-$(df -Pk "$VOL" | awk 'NR == 2 { print $4 }')}
[ $((need + SPARE_MB * 1024)) -lt "$free" ] || die "not enough room on the iPod. This needs $((need / 1024 + 1)) MB plus $SPARE_MB MB to spare; there is $((free / 1024)) MB. Make room, then run this again."
echo "Room:    $((need / 1024 + 1)) MB to copy; the iPod has room"

if [ -f "$RECORD" ]; then
	SAVE=$(sed -n 's/^saved-in //p' "$RECORD")
	[ -n "$SAVE" ] && [ -d "$SAVE" ] || die "$RECORD names no folder; send this text"
else
	SAVE="$SAVE_TOP/$STAMP"
	mkdir -p "$SAVE" || die "could not make $SAVE"
	printf 'made %s\nipod %s\nbackup %s\nsaved-in %s\n' "$STAMP" "$VOL" "$(dirname "${LAST:-none}")" "$SAVE" > "$RECORD" || die "could not write $RECORD"
fi
for f in $FILES; do
	w=$(want "$f"); c=$(cur "$f")
	if [ "$c" = "$w" ]; then echo "same     $f"; continue; fi
	# 1. keep the iPod's file (if any) before it is replaced
	if [ "$c" != missing ] && [ ! -f "$SAVE/$f" ]; then
		mkdir -p "$(dirname "$SAVE/$f")" && cpdata "$VOL/$f" "$SAVE/$f.part" && mv -f "$SAVE/$f.part" "$SAVE/$f" &&
			[ "$(sha "$SAVE/$f")" = "$c" ] || die "saving the iPod's $f to $SAVE failed"
		echo "kept     $f (the iPod's copy, in $SAVE)"
	fi
	# 2. copy under a temporary name, read back, then rename
	echo "hash $w $f" >> "$RECORD"
	copy_checked "$(src "$f")" "$VOL/$f" "$w" || die "the copy of $f failed or reads back wrong (sh copy-webos.sh --undo puts the old files back)"
	echo "copied   $f"
done
sync
echo "WEBOS_COPY_OK: eject the iPod (sh $(dirname "$0")/eject-ipod.sh, or Finder or the file manager)."
