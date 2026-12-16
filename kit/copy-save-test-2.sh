#!/bin/sh
# SPDX-License-Identifier: MIT
# The saving test's second step (save-test-2): puts the "Save Test" Home
# tile, its own kernel (iOS/savetest.bin, this step's) and two test files
# on the iPod. Opening the tile changes one of them, iOS/savetest2.img, to
# the other's contents through the save driver; after a restart the iPod's
# own software must still have it. Plain file copies, nothing else.
#
#   sh copy-save-test-2.sh            copy (iPod in Disk Mode)
#   sh copy-save-test-2.sh --check    only look
#   sh copy-save-test-2.sh --verify   after the test (Disk Mode): was the
#                                     file kept, and is every other file
#                                     as it was after the copy?
#   sh copy-save-test-2.sh --undo     take it all off again
#
# The six files are new ones (or save-test-1's tile and kernel, replaced):
# the other tiles, iOS/linux.bin and iOS/save-tiles are not touched, and
# without the Save Test tile nothing grants a write pool. After copying it
# records every file on the iPod (name, size, SHA-256), for --verify.
# Before it changes anything it checks:
# - with nano7kit: a nano7kit backup (./start nabase backup) finished in the
#   last 2 hours, and the iPod is mounted where that backup found it
#   (without nano7kit it goes on; every file it replaces is saved anyway);
# - each file matches this kit's SHA256SUMS.txt;
# - there is room on the iPod.
# A file already there under the same name is first copied to
# ~/nano7-tests/ipod-originals/save-test-2/<time>/ and checked. Each new file
# is copied under a temporary name, read back and checked.
#
# Settings for tests only: IPOD_VOLUME, IPOD_ORIGINALS, NABASE_BACKUPS,
# IPOD_TEST_DIR=1 (accept a plain folder as the iPod), IPOD_FREE_KB.
set -u

KIT=$(cd "$(dirname "$0")" && pwd)
KSUMS="$KIT/SHA256SUMS.txt"
ORIG=${IPOD_ORIGINALS:-$HOME/nano7-tests/ipod-originals}
SAVE_TOP=$ORIG/save-test-2
RECORD="$SAVE_TOP/last-copy.txt"
APP=Apps/SaveTest.nanoapp
IMG=iOS/savetest2.img
NEW=iOS/savetest2-new.bin
FILES="iOS/savetest.bin $APP/app.hbapp $APP/icon.bin $APP/manifest.napp $IMG $NEW"
MAX_AGE_MIN=120
SPARE_MB=10

die() {
	echo "STOPPED: $*"
	echo "Nothing more was changed. Send this Terminal text."
	exit 1
}
sha() { if command -v shasum >/dev/null 2>&1; then shasum -a 256 "$1" | cut -d' ' -f1; else sha256sum "$1" | cut -d' ' -f1; fi; }
size() { wc -c < "$1" | tr -d ' '; }
CPX=
t=$(mktemp "${TMPDIR:-/tmp}/savetest.XXXXXX") || die "no temporary file"
if cp -X "$KSUMS" "$t" 2>/dev/null; then CPX=-X; fi
rm -f "$t"
copy_checked() { # SRC DEST SHA
	mkdir -p "$(dirname "$2")" || return 1
	rm -f "$2.part"
	cp $CPX "$1" "$2.part" || { rm -f "$2.part"; return 1; }
	[ "$(sha "$2.part")" = "$3" ] || { rm -f "$2.part"; return 1; }
	mv -f "$2.part" "$2" || return 1
	[ "$(sha "$2")" = "$3" ]
}

MODE=copy
case "${1:-}" in
"") ;;
--check) MODE=check ;;
--undo) MODE=undo ;;
--verify) MODE=verify ;;
*) sed -n '9,15p' "$0"; exit 2 ;;
esac
[ -f "$KSUMS" ] || die "SHA256SUMS.txt is not next to this script"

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
	LAST=$(find "$BDIR" -mindepth 2 -maxdepth 2 -name backup.json -mmin -$MAX_AGE_MIN 2>/dev/null | sort | tail -n 1)
	# --verify only reads: any backup tells where the iPod is
	[ -n "$LAST" ] || [ "$MODE" != verify ] || LAST=$(find "$BDIR" -mindepth 2 -maxdepth 2 -name backup.json 2>/dev/null | sort | tail -n 1)
	[ -n "$LAST" ] || die "no backup from the last 2 hours in $BDIR. Run ./start nabase backup first and check it ends with NABASE_BACKUP_OK."
fi
BVOL=
[ -n "$LAST" ] && BVOL=$(sed -n 's/^  "volume": "\(.*\)",$/\1/p' "$LAST" | head -n 1)
VOL=${IPOD_VOLUME:-${BVOL:-/Volumes/IPOD}}
[ -z "$BVOL" ] || [ "$VOL" = "$BVOL" ] || die "the iPod is at $VOL but the backup was made from $BVOL"
if [ -z "${IPOD_VOLUME:-}" ] && [ -z "$BVOL" ] && [ ! -d "$VOL/Apps" ]; then
	found=; n=0
	for v in /Volumes/* /media/*/* /run/media/*/* /media/* /mnt/*; do
		[ -d "$v/Apps" ] && { [ -d "$v/NanoApps" ] || [ -d "$v/iOS" ]; } && { found=$v; n=$((n + 1)); }
	done
	[ $n -gt 1 ] && die "more than one iPod-like disk; say which: IPOD_VOLUME=FOLDER (where the iPod is mounted) sh $0"
	[ -n "$found" ] && VOL=$found
fi
[ -d "$VOL/Apps" ] || die "no iPod with NanoApps at $VOL (no Apps folder). Put it in Disk Mode and wait until the computer shows it (Finder, or the file manager on Linux)."
if [ "${IPOD_TEST_DIR:-0}" != 1 ]; then
	mp=$(df -P "$VOL" | awk 'NR == 2 { for (i = 1; i <= 5; i++) $i = ""; sub(/^ +/, ""); print }')
	# macOS paths ignore case: /Volumes/IPOD also finds an iPod named "iPod"
	# (Mac-formatted, HFS+); go on with the name it is mounted as
	[ "$mp" != "$VOL" ] && [ "$mp" -ef "$VOL" ] && VOL=$mp
	[ "$mp" = "$VOL" ] || die "$VOL is not a mounted disk"
fi
echo "iPod:    $VOL"
[ -n "$LAST" ] && echo "Backup:  $(dirname "$LAST")"

want() { sed -n "s|^\([0-9a-f]\{64\}\)  iPod/$1\$|\1|p" "$KSUMS"; }
cur() { if [ -f "$VOL/$1" ]; then sha "$VOL/$1"; else echo missing; fi; }

if [ "$MODE" = check ]; then
	for f in $FILES; do
		w=$(want "$f"); c=$(cur "$f")
		if [ "$c" = missing ]; then st="not on the iPod"
		elif [ -n "$w" ] && [ "$c" = "$w" ]; then st="this kit's"
		else st="another file"; fi
		printf '  %-34s %s\n' "$f" "$st"
	done
	if [ -f "$VOL/iOS/save-tiles" ]; then echo "  iOS/save-tiles                     there (this kit does not use it)"; fi
	echo "SAVETEST2_CHECK_DONE (nothing was changed)"
	exit 0
fi

STAMP=$(date +%Y%m%d-%H%M%S)

# every file on the iPod, sorted: SHA-256, size, path (macOS's own folders
# and files, and other hidden ones, left out)
# Every file's SHA-256, size and name. Fails at the first file it can't
# read, or if the iPod is gone at the end (it left Disk Mode while being
# read: kit-22's run printed a page of errors and then COPY_OK).
manifest() {
	(cd "$VOL" && find . -path './.?*' -prune -o -type f ! -name '._*' ! -name '.DS_Store' -print | sed 's|^\./||' | LC_ALL=C sort |
		while IFS= read -r f; do
			h=$(sha "$f" 2>/dev/null) && [ -n "$h" ] && s=$(size "$f" 2>/dev/null) && [ -n "$s" ] ||
				{ echo "  could not read $f" >&2; exit 1; }
			printf '%s %s %s\n' "$h" "$s" "$f"
		done) || return 1
	[ -d "$VOL/Apps" ]
}
GONE="the iPod could not be read to the end (did it leave Disk Mode?). Reading changes nothing on it: put it back in Disk Mode and run this step again"

if [ "$MODE" = verify ]; then
	[ -f "$RECORD" ] || die "no record of a copy in $SAVE_TOP: copy first (sh copy-save-test-2.sh)"
	[ "$(sed -n 's/^ipod //p' "$RECORD")" = "$VOL" ] || die "this kit was copied to another iPod place, not $VOL"
	SAVE=$(sed -n 's/^saved-in //p' "$RECORD")
	M0="$SAVE/manifest-after-copy.txt"
	[ -f "$M0" ] || die "no list of the iPod's files from the copy in $SAVE"
	echo "Reading every file on the iPod (a minute or two)..."
	M1="$SAVE/manifest-verify-$STAMP.txt"
	manifest > "$M1" || die "$GONE"
	w=$(want "$NEW"); o=$(want "$IMG"); c=$(cur "$IMG")
	if [ "$c" = "$w" ]; then saved=yes; echo "  $IMG: the new contents (the save driver's write was kept)"
	elif [ "$c" = "$o" ]; then saved=no; echo "  $IMG: still the old contents (not saved)"
	else saved=bad; echo "  $IMG: neither the old nor the new contents (SHA-256 $c)"; fi
	# every other file: as after the copy (the iPod's own iPod_Control may change)
	diff "$M0" "$M1" | sed -n 's/^[<>] [0-9a-f]* [0-9]* //p' | LC_ALL=C sort -u | grep -v "^$IMG\$" > "$SAVE/changed-$STAMP.txt"
	own=$(grep -c '^iPod_Control/' "$SAVE/changed-$STAMP.txt"); other=$(grep -vc '^iPod_Control/' "$SAVE/changed-$STAMP.txt")
	echo "  other files: $(wc -l < "$M1" | tr -d ' ') on the iPod; $other changed, added or gone outside iPod_Control"
	[ "$own" = 0 ] || echo "  ($own in iPod_Control, the iPod's own: play counts and the like)"
	grep -v '^iPod_Control/' "$SAVE/changed-$STAMP.txt" | head -n 20 | sed 's/^/    /'
	if [ "$saved" = yes ] && [ "$other" = 0 ]; then echo "SAVETEST2_VERIFY_PASSED: the iPod kept the new file, and nothing else changed"
	elif [ "$saved" = no ] && [ "$other" = 0 ]; then echo "SAVETEST2_VERIFY_NOT_SAVED: nothing changed (the write did not reach the iPod's disk); send this text"
	else echo "SAVETEST2_VERIFY_FAILED: send this text (lists in $SAVE)"; fi
	exit 0
fi

if [ "$MODE" = undo ]; then
	[ -f "$RECORD" ] || die "no record of a copy in $SAVE_TOP; nothing to undo"
	[ "$(sed -n 's/^ipod //p' "$RECORD")" = "$VOL" ] || die "this kit was copied to another iPod place, not $VOL"
	OLD=$(sed -n 's/^saved-in //p' "$RECORD")
	for f in $FILES; do
		h=$(sed -n "s|^hash \([0-9a-f]*\) $f\$|\1|p" "$RECORD" | tail -n 1)
		[ -n "$h" ] || continue
		# the test file is this kit's in either form, before or after the test
		[ "$f" = "$IMG" ] && [ "$(cur "$f")" = "$(want "$NEW")" ] && h=$(want "$NEW")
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
	rmdir "$VOL/$APP" 2>/dev/null && echo "removed  $APP (empty)"
	sync
	mv "$RECORD" "$RECORD.undone-$STAMP"
	echo "SAVETEST2_UNDO_OK: eject the iPod (sh $(dirname "$0")/eject-ipod.sh, or Finder or the file manager)."
	exit 0
fi

# ---- copy -------------------------------------------------------------------
echo "Checking the files..."
need=0
for f in $FILES; do
	w=$(want "$f"); s="$KIT/iPod/$f"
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
	if [ "$c" = "$w" ]; then echo "same     $f"; continue; fi
	# 1. keep the iPod's file (if any) before it is replaced
	if [ "$c" != missing ] && [ ! -f "$SAVE/$f" ]; then
		mkdir -p "$(dirname "$SAVE/$f")" && cp $CPX "$VOL/$f" "$SAVE/$f.part" && mv -f "$SAVE/$f.part" "$SAVE/$f" &&
			[ "$(sha "$SAVE/$f")" = "$c" ] || die "saving the iPod's $f to $SAVE failed"
		echo "kept     $f (the iPod's copy, in $SAVE)"
	fi
	# 2. copy under a temporary name, read back, then rename
	echo "hash $w $f" >> "$RECORD"
	copy_checked "$KIT/iPod/$f" "$VOL/$f" "$w" || die "the copy of $f failed or reads back wrong (sh copy-save-test-2.sh --undo takes the new files off)"
	echo "copied   $f"
done
sync
echo "Recording every file on the iPod, for --verify (a minute or two)..."
manifest > "$SAVE/manifest-after-copy.txt" || { rm -f "$SAVE/manifest-after-copy.txt"; die "$GONE"; }
echo "  $(wc -l < "$SAVE/manifest-after-copy.txt" | tr -d ' ') files"
echo "SAVETEST2_COPY_OK: eject the iPod (sh $(dirname "$0")/eject-ipod.sh, or Finder or the file manager)."
