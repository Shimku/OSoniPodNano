#!/bin/sh
# SPDX-License-Identifier: MIT
# Saving for Android (android-save): Android keeps its data between starts.
# Puts on the iPod the opt-in iOS/save-tiles ("on") and one empty data file
# per Android release on the iPod (Android/data-REL.img, 64 MB each, for 1.6
# to 4.4); Android then keeps /data in its file (see the README). The
# linux.bin with the save driver and the Android tile that grants the write
# pool come with the tiles kit (tiles-NAME.txt): the iPod must have that
# kit's, or it stops. (A kit with them in its iPod/ folder copies them too.)
# Plain file copies, nothing else.
#
#   sh copy-android-save.sh                 copy (iPod in Disk Mode)
#   sh copy-android-save.sh --only 2.3,4.4  data files for these releases only
#   sh copy-android-save.sh --check         only look
#   sh copy-android-save.sh --undo          take it all off again (the data
#                                           files are copied to this Mac first)
#
# Before it changes anything it checks:
# - with nano7kit: a nano7kit backup (./start nabase backup) finished in the
#   last 2 hours, and the iPod is mounted where that backup found it
#   (without nano7kit it goes on; every file it replaces is saved anyway);
# - each file matches this kit's SHA256SUMS.txt;
# - there is room on the iPod.
# A file already there under the same name is first copied to
# ~/nano7-tests/ipod-originals/android-save/<time>/ and checked. A data
# file already on the iPod is never replaced (it holds what Android saved).
# Each new file is copied under a temporary name, read back and checked.
#
# Settings for tests only: IPOD_VOLUME, IPOD_ORIGINALS, NABASE_BACKUPS,
# IPOD_TEST_DIR=1 (accept a plain folder as the iPod), IPOD_FREE_KB.
set -u

KIT=$(cd "$(dirname "$0")" && pwd)
KSUMS="$KIT/SHA256SUMS.txt"
ORIG=${IPOD_ORIGINALS:-$HOME/nano7-tests/ipod-originals}
SAVE_TOP=$ORIG/android-save
RECORD="$SAVE_TOP/last-copy.txt"
APP=Apps/Android.nanoapp
# the iPod files this kit carries (its SHA256SUMS.txt's iPod/ lines)
FILES=$(sed -n 's|^[0-9a-f]\{64\}  iPod/\(.*\)$|\1|p' "$KIT/SHA256SUMS.txt" 2>/dev/null)
# and the tiles kit's files that must already be on the iPod
TSUMS="$KIT/tiles-SHA256SUMS.txt"
NEED="iOS/linux.bin $APP/app.hbapp"
EMPTY=data/data-empty.img.gz
RELS="1.6 2.2 2.3 4.0 4.2 4.4"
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
t=$(mktemp "${TMPDIR:-/tmp}/androidsave.XXXXXX") || die "no temporary file"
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

MODE=copy ONLY=
while [ $# -gt 0 ]; do
	case "$1" in
	--check) MODE=check ;;
	--undo) MODE=undo ;;
	--only) shift; ONLY=$(echo "${1:-}" | tr ',' ' ') ;;
	*) sed -n '10,15p' "$0"; exit 2 ;;
	esac
	shift
done
[ -f "$KSUMS" ] || die "SHA256SUMS.txt is not next to this script"
for r in $ONLY; do
	case " $RELS " in *" $r "*) ;; *) die "--only: $r is not one of $RELS" ;; esac
done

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
	[ -n "$LAST" ] || [ "$MODE" = check ] || die "no backup from the last 2 hours in $BDIR. Run ./start nabase backup first and check it ends with NABASE_BACKUP_OK."
	[ -n "$LAST" ] || LAST=$(find "$BDIR" -mindepth 2 -maxdepth 2 -name backup.json 2>/dev/null | sort | tail -n 1)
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
EMPTY_SHA=$(sed -n "s|^\([0-9a-f]\{64\}\)  $EMPTY\$|\1|p" "$KSUMS")
TILES=$(cat "$KIT/tiles-NAME.txt" 2>/dev/null)
twant() { [ -f "$TSUMS" ] && sed -n "s|^\([0-9a-f]\{64\}\)  iPod/$1\$|\1|p" "$TSUMS"; }
DATA_SHA=$(sed -n 's|^data-empty-img \([0-9a-f]\{64\}\)$|\1|p' "$KIT/data/DATA.txt" 2>/dev/null)
# the releases to give a data file: --only, else every Android image on the iPod
rels() {
	if [ -n "$ONLY" ]; then echo $ONLY; return; fi
	for r in $RELS; do [ -f "$VOL/Android/android-$r.sqfs" ] && printf '%s ' "$r"; done
}

if [ "$MODE" = check ]; then
	if [ -f "$TSUMS" ]; then
		for f in $NEED; do
			if [ "$(cur "$f")" = "$(twant "$f")" ]; then st="$TILES's (it can save)"
			else st="not $TILES's: copy $TILES first"; fi
			printf '  %-34s %s\n' "$f" "$st"
		done
	fi
	for f in $FILES; do
		w=$(want "$f"); c=$(cur "$f")
		if [ "$c" = missing ]; then st="not on the iPod"
		elif [ -n "$w" ] && [ "$c" = "$w" ]; then st="this kit's"
		else st="another file"; fi
		printf '  %-34s %s\n' "$f" "$st"
	done
	for r in $RELS; do
		f=Android/data-$r.img
		if [ -f "$VOL/$f" ]; then st="there ($(( $(size "$VOL/$f") / 1048576 )) MB; Android's saved data)"
		elif [ -f "$VOL/Android/android-$r.sqfs" ]; then st="not yet (the image is there)"
		else st="-"; fi
		printf '  %-34s %s\n' "$f" "$st"
	done
	echo "ANDROIDSAVE_CHECK_DONE (nothing was changed)"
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
	# the data files this script made: Android's saved data, kept on this Mac
	for f in $(sed -n 's|^data \(Android/data-[0-9.]*\.img\)$|\1|p' "$RECORD"); do
		[ -f "$VOL/$f" ] || continue
		mkdir -p "$OLD/saved-data" && cp $CPX "$VOL/$f" "$OLD/saved-data/${f##*/}.part" &&
			[ "$(sha "$OLD/saved-data/${f##*/}.part")" = "$(sha "$VOL/$f")" ] &&
			mv -f "$OLD/saved-data/${f##*/}.part" "$OLD/saved-data/${f##*/}" || die "copying $f to this Mac failed; it is still on the iPod"
		rm -f "$VOL/$f" || die "could not remove $f"
		echo "removed  $f (Android's saved data is in $OLD/saved-data/)"
	done
	rmdir "$VOL/$APP" 2>/dev/null && echo "removed  $APP (empty)"
	sync
	mv "$RECORD" "$RECORD.undone-$STAMP"
	echo "ANDROIDSAVE_UNDO_OK: eject the iPod (sh $(dirname "$0")/eject-ipod.sh, or Finder or the file manager)."
	exit 0
fi

# ---- copy -------------------------------------------------------------------
if [ -f "$TSUMS" ]; then
	for f in $NEED; do
		w=$(twant "$f")
		[ -n "$w" ] || die "tiles-SHA256SUMS.txt has no $f; copy this kit again"
		[ "$(cur "$f")" = "$w" ] || die "the iPod's $f is not $TILES's. Copy $TILES first (its linux.bin and Android tile are the ones that save), then run this again"
	done
fi
echo "Checking the files..."
need=0
for f in $FILES; do
	w=$(want "$f"); s="$KIT/iPod/$f"
	[ -n "$w" ] || die "no check number for $f in this kit"
	[ -f "$s" ] && [ "$(sha "$s")" = "$w" ] || die "$s changed or is missing (copy the kit again)"
	[ "$(cur "$f")" = "$w" ] || need=$((need + $(size "$s") / 1024))
done
[ -n "$EMPTY_SHA" ] && [ -f "$KIT/$EMPTY" ] && [ "$(sha "$KIT/$EMPTY")" = "$EMPTY_SHA" ] || die "$KIT/$EMPTY changed or is missing (copy the kit again)"
[ -n "$DATA_SHA" ] || die "no check number for the data file in data/DATA.txt"
R=$(rels)
[ -n "$R" ] || die "no Android image (Android/android-REL.sqfs, 1.6 to 4.4) on the iPod, and no --only"
newd=
for r in $R; do [ -f "$VOL/Android/data-$r.img" ] || newd="$newd $r"; done
for r in $newd; do need=$((need + 65536)); done
free=${IPOD_FREE_KB:-$(df -Pk "$VOL" | awk 'NR == 2 { print $4 }')}
[ $((need + SPARE_MB * 1024)) -lt "$free" ] || die "not enough room on the iPod. This needs $((need / 1024 + 1)) MB plus $SPARE_MB MB to spare; there is $((free / 1024)) MB. Make room (or name fewer releases with --only), then run this again."
echo "Room:    $((need / 1024 + 1)) MB to copy; the iPod has room"
echo "Data files for: $R"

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
	copy_checked "$KIT/iPod/$f" "$VOL/$f" "$w" || die "the copy of $f failed or reads back wrong (sh copy-android-save.sh --undo takes the new files off)"
	echo "copied   $f"
done
if [ -n "$newd" ]; then
	tmp=$(mktemp "${TMPDIR:-/tmp}/androidsave-data.XXXXXX") || die "no temporary file"
	gunzip -c "$KIT/$EMPTY" > "$tmp" && [ "$(sha "$tmp")" = "$DATA_SHA" ] || { rm -f "$tmp"; die "the data file does not unpack right (copy the kit again)"; }
	for r in $newd; do
		f=Android/data-$r.img
		echo "data $f" >> "$RECORD"
		copy_checked "$tmp" "$VOL/$f" "$DATA_SHA" || { rm -f "$tmp"; die "the copy of $f failed or reads back wrong (sh copy-android-save.sh --undo takes the new files off)"; }
		echo "copied   $f (empty: Android fills it at its next start)"
	done
	rm -f "$tmp"
fi
for r in $R; do [ -n "$(echo " $newd " | grep " $r ")" ] || echo "kept     Android/data-$r.img (already there: Android's saved data)"; done
sync
echo "ANDROIDSAVE_COPY_OK: eject the iPod (sh $(dirname "$0")/eject-ipod.sh, or Finder or the file manager)."
