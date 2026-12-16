#!/bin/sh
# SPDX-License-Identifier: MIT
# The OS tiles kit (os-tiles-22): plain file copies onto the iPod's disk in
# Disk Mode, nothing else. No firmware, no install, no restore.
#
#   sh copy-os-tiles.sh                copy all five Home tiles (Android,
#                                      Firefox OS, Sailfish, Chat, Linux), Chat's
#                                      TinyTalk 2 model and iOS/linux.bin,
#                                      the Linux that every tile starts
#   sh copy-os-tiles.sh --only LIST    only these tiles, a comma list of
#                                      android, firefoxos, sailfish, chat
#                                      and linux
#                                      (plus iOS/linux.bin; Chat's model
#                                      only with chat). Run it again later
#                                      to add the ones you left out.
#   sh copy-os-tiles.sh --check        only look: what is on the iPod now
#                                      (--only LIST works here too)
#   sh copy-os-tiles.sh --undo         put back exactly what was there
#                                      before (all that this kit copied)
#
# With nano7kit, run ./start nabase backup first. Before it changes anything
# it checks:
# - with nano7kit: a nano7kit backup finished in the last 2 hours, and the
#   iPod is mounted where that backup found it (without nano7kit it goes on:
#   NanoApps alone is enough, and every file it replaces is saved anyway);
# - every file to copy matches its check number (SHA256SUMS.txt here);
# - there is room on the iPod.
# Every file it replaces is first saved to
# ~/nano7-tests/ipod-originals/os-tiles-22/<time>/ and checked; every file it
# copies is read back and checked. It also takes away what the first tiles
# kit left that no longer belongs: iOS/.boot-once, saved first like
# everything else. (os-tiles-2 to 10 also took away that kit's Linux tile;
# since os-tiles-11 the Linux tile is this kit's own: a Linux shell.)
# Android, Firefox OS and Sailfish images are not in this kit: the ones
# already in the Android and Sailfish folders are used (Firefox OS's is
# Android/android-firefoxos.sqfs: Gonk is Android 4.0's lower half). A second copy adds only what the
# first one left out (--only): what this kit already copied stays as it is,
# and --undo still puts back everything as it was before the first copy.
# A kit with an iOS app in it replaces the iPod's iOS app only if there is
# one, and never with --only.
#
# Settings for tests only: IPOD_VOLUME, IPOD_ORIGINALS, NABASE_BACKUPS,
# IPOD_TEST_DIR=1 (accept a plain folder as the iPod), IPOD_FREE_KB.
set -u

NAME=os-tiles-22
TAG=OSTILES22
KIT=$(cd "$(dirname "$0")" && pwd)
SUMS="$KIT/SHA256SUMS.txt"
ORIG=${IPOD_ORIGINALS:-$HOME/nano7-tests/ipod-originals}
SAVE_TOP=$ORIG/$NAME
RECORD="$SAVE_TOP/last-copy.txt"
MAX_AGE_MIN=120
SPARE_MB=10
STALE="iOS/.boot-once"

die() {
	echo "STOPPED: $*"
	echo "Nothing more was changed. Send this Terminal text."
	exit 1
}

sha() {
	if command -v shasum >/dev/null 2>&1; then
		shasum -a 256 "$1" | cut -d' ' -f1
	else
		sha256sum "$1" | cut -d' ' -f1
	fi
}

size() { wc -c < "$1" | tr -d ' '; }

# The time zone Android, Sailfish and webOS show the time in: iOS/timezone
# on the iPod, one line such as Europe/London (the iPod's clock itself is
# UTC). Written by the copy when it isn't there, from IPOD_TIMEZONE or this
# computer's own zone; one already there is left as it is (edit it to
# change the zone; --undo takes it away only if this copy wrote it).
computer_tz() {
	z=${IPOD_TIMEZONE:-}
	if [ -z "$z" ] && command -v timedatectl >/dev/null 2>&1; then z=$(timedatectl show -p Timezone --value 2>/dev/null); fi
	if [ -z "$z" ] && [ -f /etc/timezone ]; then z=$(head -n 1 /etc/timezone); fi
	if [ -z "$z" ]; then l=$(readlink /etc/localtime 2>/dev/null) && case "$l" in *zoneinfo/*) z=${l#*zoneinfo/} ;; esac; fi
	case "$z" in ""|*[!A-Za-z0-9_+/-]*|/*|*..*) z= ;; esac
	echo "$z"
}

# copy without macOS extra data (no ._ files on the iPod)
CPX=
t=$(mktemp "${TMPDIR:-/tmp}/ostiles.XXXXXX") || die "no temporary file"
if cp -X "$SUMS" "$t" 2>/dev/null; then CPX=-X; fi
rm -f "$t"

copy_checked() { # SRC DEST SHA
	mkdir -p "$(dirname "$2")" || return 1
	rm -f "$2.part"
	cp $CPX "$1" "$2.part" || { rm -f "$2.part"; return 1; }
	mv -f "$2.part" "$2" || return 1
	[ "$(sha "$2")" = "$3" ]
}

usage() { sed -n '/^#   sh copy-os-tiles.sh  /,/^#$/p' "$0" | sed 's/^#//'; exit 2; }
MODE=copy
ONLY=
while [ $# -gt 0 ]; do
	case "$1" in
	--check) [ $MODE = copy ] || usage; MODE=check ;;
	--undo) [ $MODE = copy ] || usage; MODE=undo ;;
	--only) [ $# -ge 2 ] || usage; ONLY=$2; shift ;;
	--only=*) ONLY=${1#--only=} ;;
	*) usage ;;
	esac
	shift
done
if [ $MODE = undo ] && [ -n "$ONLY" ]; then
	echo "--undo puts back everything this kit copied; it takes no --only."
	exit 2
fi
# the tiles picked (--only), each with the iPod paths that belong to it
PICK="android firefoxos sailfish chat linux"
PRE=
if [ -n "$ONLY" ]; then
	PICK=
	for w in $(echo "$ONLY" | tr ',' ' '); do
		case "$w" in
		android) PRE="$PRE Apps/Android.nanoapp/" ;;
		firefoxos) PRE="$PRE Apps/FirefoxOS.nanoapp/" ;;
		sailfish) PRE="$PRE Apps/Sailfish.nanoapp/" ;;
		chat) PRE="$PRE Apps/Chat.nanoapp/ Apps/Data/TinyTalk/" ;;
		linux) PRE="$PRE Apps/Linux.nanoapp/" ;;
		*) echo "--only: no tile called \"$w\" (the tiles: android, firefoxos, sailfish, chat, linux)"; exit 2 ;;
		esac
		case " $PICK " in *" $w "*) ;; *) PICK="${PICK:+$PICK }$w" ;; esac
	done
	[ -n "$PICK" ] || usage
fi

[ -f "$SUMS" ] || die "SHA256SUMS.txt is not next to this script"
LIST=$(sed -n 's/^\([0-9a-f]\{64\}\)  iPod\/\(.*\)$/\1 \2/p' "$SUMS")
[ -n "$LIST" ] || die "SHA256SUMS.txt lists no iPod files"
hash_in() { echo "$LIST" | awk -v p="$1" '{ h = $1; $1 = ""; sub(/^ /, ""); if ($0 == p) print h }'; }
# --only: iOS/linux.bin and the picked tiles' files, nothing else
if [ -n "$ONLY" ]; then
	LIST=$(echo "$LIST" | awk -v pre="$PRE" 'BEGIN { n = split(pre, P, " ") }
		{ p = $0; sub(/^[0-9a-f]+ /, "", p); keep = (p == "iOS/linux.bin")
		  for (i = 1; i <= n; i++) if (index(p, P[i]) == 1) keep = 1
		  if (keep) print }')
	echo "$LIST" | grep -q ' iOS/linux\.bin$' || die "SHA256SUMS.txt lists no iPod/iOS/linux.bin"
fi

# ---- the backup gate ------------------------------------------------------
BDIR=
for d in "${NABASE_BACKUPS:-}" "$PWD/build/nanoapps-base-backups" \
	"$HOME/nano7/nano7kit-nabase/build/nanoapps-base-backups"; do
	if [ -n "$d" ] && [ -d "$d" ]; then BDIR=$d; break; fi
done
LAST=
if [ -z "$BDIR" ]; then
	# no nano7kit (NanoApps installed its own way): fine. The files this
	# replaces are still saved first and --undo puts them back.
	echo "No nano7kit backup found: going on without one. Every file this replaces"
	echo "is saved first, and --undo puts it back."
else
	LAST=$(find "$BDIR" -mindepth 2 -maxdepth 2 -name backup.json -mmin -$MAX_AGE_MIN 2>/dev/null | sort | tail -n 1)
	if [ "$MODE" != check ] && [ -z "$LAST" ]; then
		die "no backup from the last 2 hours in $BDIR. Run ./start nabase backup first and check it ends with NABASE_BACKUP_OK."
	fi
	[ -n "$LAST" ] || LAST=$(find "$BDIR" -mindepth 2 -maxdepth 2 -name backup.json 2>/dev/null | sort | tail -n 1)
fi
BVOL=
[ -n "$LAST" ] && BVOL=$(sed -n 's/^ *"volume": *"\([^"]*\)".*$/\1/p' "$LAST" | head -n 1)
VOL=${IPOD_VOLUME:-${BVOL:-/Volumes/IPOD}}
[ -z "$BVOL" ] || [ "$VOL" = "$BVOL" ] || die "the iPod is at $VOL but the backup was made from $BVOL"
# without a nano7kit backup to say where the iPod is: /Volumes/IPOD, or the
# one disk that looks like an iPod with NanoApps (an Apps folder, and a
# NanoApps or iOS folder; macOS mounts disks in /Volumes, Linux in
# /media/USER or /run/media/USER); IPOD_VOLUME=FOLDER picks one by hand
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
# the iOS app (iOSOniPodNano's, without its old Linux row) only replaces one
# that is there: an iPod with NanoApps but no iOS port gets no iOS tile
if [ ! -d "$VOL/Apps/iOS.nanoapp" ] && echo "$LIST" | grep -q ' Apps/iOS\.nanoapp/'; then
	LIST=$(echo "$LIST" | grep -v ' Apps/iOS\.nanoapp/')
	echo "iOS app: not on this iPod, so not added (the OS tiles do not need it)"
fi
[ -n "$LAST" ] && echo "Backup:  $(dirname "$LAST")"
[ -n "$ONLY" ] && echo "Tiles:   $(echo "$PICK" | sed 's/ /, /g') (and iOS/linux.bin, which every tile starts)"

# ---- check ----------------------------------------------------------------
if [ "$MODE" = check ]; then
	echo "$LIST" | while read -r h p; do
		if [ ! -f "$VOL/$p" ]; then st="not on the iPod"
		elif [ "$(sha "$VOL/$p")" = "$h" ]; then st="same as this kit"
		else st="different (not this kit's)"; fi
		printf '  %-34s %s\n' "$p" "$st"
	done
	for p in $STALE; do
		if [ -e "$VOL/$p" ]; then printf '  %-34s %s\n' "$p" "there (left by the first tiles kit; this kit takes it away)"
		else printf '  %-34s %s\n' "$p" "not there (good)"; fi
	done
	n=0
	for f in "$VOL"/Android/android*.sqfs; do
		[ -f "$f" ] || continue
		n=$((n + 1))
		case "$(basename "$f" | tr 'A-Z' 'a-z')" in
		android-firefoxos.sqfs) echo "  Android/$(basename "$f")   the Firefox OS tile starts it" ;;
		*) echo "  Android/$(basename "$f")   the Android tile lists it" ;;
		esac
	done
	[ $n -gt 0 ] || echo "  (no Android image in Android/: the Android tile will say so)"
	if [ -f "$VOL/Sailfish/sailfish.sqfs" ]; then echo "  Sailfish/sailfish.sqfs            the Sailfish tile starts it"
	else echo "  (no Sailfish/sailfish.sqfs: the Sailfish tile will say so)"; fi
	if [ -f "$VOL/iOS/timezone" ]; then printf '  %-34s %s\n' iOS/timezone "there: $(head -n 1 "$VOL/iOS/timezone" | tr -d '\r') (kept)"
	elif [ -n "$(computer_tz)" ]; then printf '  %-34s %s\n' iOS/timezone "not there: the copy writes $(computer_tz) (this computer's time zone)"
	else printf '  %-34s %s\n' iOS/timezone "not there, and this computer's zone is unknown: the systems show UTC (IPOD_TIMEZONE=Europe/London sets one)"; fi
	[ -f "$RECORD" ] && echo "Last copy: $(sed -n 's/^made //p' "$RECORD") (sh copy-os-tiles.sh --undo puts back what was there)"
	echo "${TAG}_CHECK_DONE (nothing was changed)"
	exit 0
fi

# ---- undo -----------------------------------------------------------------
if [ "$MODE" = undo ]; then
	[ -f "$RECORD" ] || die "no $RECORD: nothing was copied from this Mac, so there is nothing to undo"
	[ "$(sed -n 's/^ipod //p' "$RECORD")" = "$VOL" ] || die "the last copy went to another iPod place than $VOL"
	SAVE=$(sed -n 's/^saved-in //p' "$RECORD")
	[ -d "$SAVE" ] || die "the saved originals ($SAVE) are gone; use the nabase backup instead"
	bad=0
	while read -r tag a b; do
		case "$tag" in
		saved)	# saved SHA REL: put the original back
			[ -f "$SAVE/$b" ] && [ "$(sha "$SAVE/$b")" = "$a" ] || { echo "  $b: the saved copy is damaged"; bad=1; continue; }
			copy_checked "$SAVE/$b" "$VOL/$b" "$a" || { echo "  $b: could not put it back"; bad=1; continue; }
			echo "  $b: put back" ;;
		new)	# new REL: was not there before
			rm -f "$VOL/$a" && echo "  $a: taken away (was not there before)" ;;
		esac
	done < "$RECORD"
	[ $bad = 0 ] || die "some files could not be put back (above); the saved copies are in $SAVE"
	for d in Android FirefoxOS Sailfish Chat Linux; do
		rmdir "$VOL/Apps/$d.nanoapp" 2>/dev/null && echo "  Apps/$d.nanoapp: taken away (was not there before)"
	done
	for d in Apps/Data/TinyTalk Apps/Data; do
		rmdir "$VOL/$d" 2>/dev/null && echo "  $d: taken away (empty, was not there before)"
	done
	mv -f "$RECORD" "$RECORD.undone-$(date +%Y%m%d-%H%M%S)"
	sync
	echo "${TAG}_UNDO_OK (the saved copies stay in $SAVE)"
	exit 0
fi

# ---- copy -----------------------------------------------------------------
# after an earlier copy (say --only android): copy only what it left out
APPEND=
if [ -f "$RECORD" ]; then
	was=$(sed -n 's/^ipod //p' "$RECORD")
	[ "$was" = "$VOL" ] || die "this kit was already copied to $was, not $VOL. Run sh copy-os-tiles.sh --undo for that copy first."
	DONE=$(sed -n -e 's/^saved [0-9a-f]* //p' -e 's/^new //p' "$RECORD")
	LIST=$(echo "$LIST" | while read -r h p; do
		[ -n "$p" ] || continue
		echo "$DONE" | grep -qxF "$p" || echo "$h $p"
	done)
	[ -n "$LIST" ] || die "this kit was already copied ($(sed -n 's/^made //p' "$RECORD")), with everything you picked. To copy it again, run sh copy-os-tiles.sh --undo first."
	APPEND=1
	STALE=
	echo "Adding to the copy made $(sed -n 's/^made //p' "$RECORD") (what it copied stays as it is)"
fi
echo "Checking this kit's files..."
echo "$LIST" | while read -r h p; do
	[ -f "$KIT/iPod/$p" ] || { echo "missing iPod/$p"; exit 1; }
	[ "$(sha "$KIT/iPod/$p")" = "$h" ] || { echo "damaged iPod/$p"; exit 1; }
done || die "this kit's folder is incomplete or damaged (above); copy the kit to this Mac again"

need=0
for p in $(echo "$LIST" | awk '{ print $2 }'); do need=$((need + $(size "$KIT/iPod/$p"))); done
need_kb=$((need / 1024 + SPARE_MB * 1024))
free_kb=${IPOD_FREE_KB:-$(df -Pk "$VOL" | awk 'NR == 2 { print $4 }')}
[ "$free_kb" -ge "$need_kb" ] || die "not enough room on the iPod: $free_kb KB free, $need_kb KB needed"

STAMP=$(date +%Y%m%d-%H%M%S)
if [ -n "$APPEND" ]; then
	# the same record and folder: --undo then puts back what was there
	# before the first copy, for every file either copy touched
	SAVE=$(sed -n 's/^saved-in //p' "$RECORD")
	[ -n "$SAVE" ] && [ -d "$SAVE" ] || die "the first copy's saved files ($SAVE) are gone; use the nabase backup instead"
	{ cat "$RECORD"; echo "added $STAMP"; } > "$RECORD.new" || die "could not write $RECORD"
else
	SAVE="$SAVE_TOP/$STAMP"
	mkdir -p "$SAVE" || die "could not make $SAVE"
	{
		echo "made $STAMP"
		echo "ipod $VOL"
		echo "backup $(dirname "$LAST")"
		echo "saved-in $SAVE"
	} > "$RECORD.new" || die "could not write $RECORD"
fi

echo "Saving what is on the iPod now..."
for p in $(echo "$LIST" | awk '{ print $2 }') $STALE; do
	if [ -f "$VOL/$p" ]; then
		h=$(sha "$VOL/$p")
		copy_checked "$VOL/$p" "$SAVE/$p" "$h" || die "could not save $p to $SAVE"
		echo "saved $h $p" >> "$RECORD.new"
	else
		echo "new $p" >> "$RECORD.new"
	fi
done
TZW=
if [ ! -e "$VOL/iOS/timezone" ]; then
	TZW=$(computer_tz)
	[ -z "$TZW" ] || echo "new iOS/timezone" >> "$RECORD.new"
fi
mv -f "$RECORD.new" "$RECORD" || die "could not write $RECORD"

echo "Copying..."
echo "$LIST" | while read -r h p; do
	copy_checked "$KIT/iPod/$p" "$VOL/$p" "$h" || { echo "  $p: copy did not read back right"; exit 1; }
	echo "  $p"
done || die "a copy failed (above). sh copy-os-tiles.sh --undo puts back what was there"
for p in $STALE; do
	if [ -f "$VOL/$p" ]; then
		rm -f "$VOL/$p" && echo "  $p: taken away (saved)"
	fi
done
if [ -n "$TZW" ]; then
	mkdir -p "$VOL/iOS" && printf '%s\n' "$TZW" > "$VOL/iOS/timezone" || die "could not write iOS/timezone. sh copy-os-tiles.sh --undo puts back what was there"
	echo "  iOS/timezone: $TZW (this computer's time zone: Android, Sailfish and webOS show the time in it; edit the file to change it)"
elif [ -f "$VOL/iOS/timezone" ]; then
	echo "  iOS/timezone: $(head -n 1 "$VOL/iOS/timezone" | tr -d '\r') (kept)"
else
	echo "  iOS/timezone: not written (this computer's zone is unknown): the systems show UTC; to change that, put one line such as Europe/London in iOS/timezone on the iPod"
fi
sync
echo "Done. Eject the iPod (sh $(dirname "$0")/eject-ipod.sh, or Finder or the file manager), then on its Home Screen:"
for w in $PICK; do
	case "$w" in
	android) echo "  Android: pick a version (or it starts the only one); the images come from the Android kit" ;;
	firefoxos) echo "  Firefox OS: starts Firefox OS; its image comes from the Firefox OS kit" ;;
	sailfish) echo "  Sailfish: starts Sailfish OS; its image comes from the Sailfish kit" ;;
	chat) echo "  Chat: starts at once" ;;
	linux) echo "  Linux: starts at once" ;;
	esac
done
echo "  Back to the iPod from any of them: hold Home 2 s."
echo "${TAG}_COPY_OK"
