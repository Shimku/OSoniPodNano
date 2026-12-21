#!/bin/sh
# SPDX-License-Identifier: MIT
# The Mac OS X kit's one copy step: puts Mac OS X (QEMU, the Mac's disk,
# its saved RAM and state) in the iPod's MacOSX folder, its own small
# kernel in iOS/macosx.bin (nanokern: no Linux) and the Mac OS X Home tile
# in Apps/MacOSX.nanoapp. Nothing of the other tiles is touched. Plain file
# copies, nothing else.
#
#   sh copy-macosx.sh           copy (iPod in Disk Mode)
#   sh copy-macosx.sh --check   only look
#   sh copy-macosx.sh --undo    put back what was there before this copy
#                               (an earlier Mac OS X kit, if one was there)
#   sh copy-macosx.sh --remove  take Mac OS X off the iPod, whichever kit
#                               put it there (only its own files go)
#
# Before it changes anything it checks:
# - with nano7kit: a nano7kit backup (./start nabase backup) finished in the
#   last 2 hours, and the iPod is mounted where that backup found it
#   (without nano7kit it goes on; every file it replaces is saved anyway);
# - every file to copy matches its check number (SHA256SUMS.txt for the
#   kit's own files, BUILT-SHA256SUMS.txt for the Mac that
#   mac/make-macosx-image.sh made on this computer);
# - there is room on the iPod.
# Each file it replaces is first copied to
# ~/nano7-tests/ipod-originals/<this kit's name>/<time>/ and checked (not
# one this kit copied there itself before: what was there before that is
# kept already). Each new file is copied under a temporary name, read back
# and checked.
# The same on a Mac and on Linux: POSIX sh, and python3 -I for check
# numbers and the copies (data only: no Mac extras on the iPod's disk). The
# iPod is where nano7kit's backup found it, else the one disk with an Apps
# folder under /Volumes (a Mac) or /media, /run/media or /mnt (Linux).
#
# Settings for tests only: IPOD_VOLUME, IPOD_ORIGINALS, NABASE_BACKUPS,
# IPOD_TEST_DIR=1 (accept a plain folder as the iPod), IPOD_FREE_KB.
set -u

KIT=$(cd "$(dirname "$0")" && pwd)
KSUMS="$KIT/SHA256SUMS.txt"
BSUMS="$KIT/BUILT-SHA256SUMS.txt"	# what mac/make-macosx-image.sh made here (a kit with the Mac in it has none)
ORIG=${IPOD_ORIGINALS:-$HOME/nano7-tests/ipod-originals}
NAME=macosx-test	# the kit's own name, written here when the kit is made
SAVE_TOP=$ORIG/$NAME
RECORD="$SAVE_TOP/last-copy.txt"
FILES="iOS/macosx.bin Apps/MacOSX.nanoapp/manifest.napp Apps/MacOSX.nanoapp/app.hbapp Apps/MacOSX.nanoapp/icon.bin
MacOSX/run.txt MacOSX/qemu-system-ppc MacOSX/openbios-ppc MacOSX/qemu_vga.ndrv MacOSX/vgabios-stdvga.bin
MacOSX/cheetah.qcow2 MacOSX/disk.qcow2 MacOSX/ram.img MacOSX/dev.state MacOSX/warm.nkc"
# in a kit only if it has one: the Mac saved after its warm-up (make-macosx-warm.sh)
OPTIONAL="MacOSX/warm.nkc"
optional() { case " $OPTIONAL " in *" $1 "*) return 0 ;; esac; return 1; }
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
--remove) MODE=remove ;;
*) sed -n '9,15p' "$0"; exit 2 ;;
esac
[ -f "$KSUMS" ] || die "SHA256SUMS.txt is not next to this script"
[ -f "$KIT/iPod/MacOSX/ram.img" ] || [ "$MODE" = remove ] || [ "$MODE" = undo ] ||
	die "Mac OS X is not made yet: sh mac/make-macosx-image.sh first (README.txt, step 1)"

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
	[ -n "$LAST" ] || [ "$MODE" = check ] || die "no backup from the last 2 hours in $BDIR. Run ./start nabase backup first and check it ends with NABASE_BACKUP_OK."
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

# what each file should be (this kit's SHA256SUMS.txt, as iPod/PATH)
want() { cat "$KSUMS" "$BSUMS" 2>/dev/null | sed -n "s|^\([0-9a-f]\{64\}\)  iPod/$1\$|\1|p" | tail -n 1; }
cur() { if [ -f "$VOL/$1" ]; then sha "$VOL/$1"; else echo missing; fi; }

if [ "$MODE" = check ]; then
	for f in $FILES; do
		w=$(want "$f"); c=$(cur "$f")
		if [ -z "$w" ] && optional "$f"; then st="not in this kit"
		elif [ "$c" = missing ]; then st="not on the iPod"
		elif [ -n "$w" ] && [ "$c" = "$w" ]; then st="this kit's"
		else st="another file"; fi
		printf '  %-37s %s\n' "$f" "$st"
	done
	echo "MACOSX_CHECK_DONE (nothing was changed)"
	exit 0
fi

STAMP=$(date +%Y%m%d-%H%M%S)

if [ "$MODE" = remove ]; then
	# these files belong to the Mac OS X tile alone: any kit's copy goes
	for f in $FILES; do
		if [ -f "$VOL/$f" ]; then
			rm -f "$VOL/$f" || die "could not remove $f"
			echo "removed  $f"
		fi
	done
	rmdir "$VOL/MacOSX" 2>/dev/null && echo "removed  MacOSX (empty)"
	rmdir "$VOL/Apps/MacOSX.nanoapp" 2>/dev/null && echo "removed  Apps/MacOSX.nanoapp (empty)"
	sync
	[ -f "$RECORD" ] && mv "$RECORD" "$RECORD.removed-$STAMP"
	echo "MACOSX_REMOVE_OK: Mac OS X is off the iPod. Eject it (sh $(dirname "$0")/eject-ipod.sh, or Finder or the file manager)."
	exit 0
fi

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
	rmdir "$VOL/MacOSX" 2>/dev/null && echo "removed  MacOSX (empty)"
	rmdir "$VOL/Apps/MacOSX.nanoapp" 2>/dev/null && echo "removed  Apps/MacOSX.nanoapp (empty)"
	sync
	mv "$RECORD" "$RECORD.undone-$STAMP"
	echo "MACOSX_UNDO_OK: eject the iPod (sh $(dirname "$0")/eject-ipod.sh, or Finder or the file manager)."
	exit 0
fi

# ---- copy -------------------------------------------------------------------
echo "Checking the files (the Mac's disk is about 1.1 GB: this takes a while)..."
need=0
for f in $FILES; do
	w=$(want "$f"); s="$KIT/iPod/$f"
	[ -z "$w" ] && optional "$f" && continue
	[ -n "$w" ] || die "no check number for $f in this kit"
	[ -f "$s" ] && [ "$(sha "$s")" = "$w" ] || die "$s changed or is missing (copy the kit again)"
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
	[ -z "$w" ] && optional "$f" && continue
	if [ "$c" = "$w" ]; then echo "same     $f"; continue; fi
	# 1. keep the iPod's file (if any) before it is replaced, unless this
	#    kit copied it there itself (what was there before is kept already)
	r=$(sed -n "s|^hash \([0-9a-f]*\) $f\$|\1|p" "$RECORD" | tail -n 1)
	if [ "$c" != missing ] && [ "$c" != "$r" ] && [ ! -f "$SAVE/$f" ]; then
		mkdir -p "$(dirname "$SAVE/$f")" && cpdata "$VOL/$f" "$SAVE/$f.part" && mv -f "$SAVE/$f.part" "$SAVE/$f" &&
			[ "$(sha "$SAVE/$f")" = "$c" ] || die "saving the iPod's $f to $SAVE failed"
		echo "kept     $f (the iPod's copy, in $SAVE)"
	fi
	# 2. copy under a temporary name, read back, then rename
	echo "hash $w $f" >> "$RECORD"
	copy_checked "$KIT/iPod/$f" "$VOL/$f" "$w" || die "the copy of $f failed or reads back wrong (sh copy-macosx.sh --undo puts the old files back)"
	echo "copied   $f"
done
sync
echo "MACOSX_COPY_OK: eject the iPod (sh $(dirname "$0")/eject-ipod.sh, or Finder or the file manager)."
