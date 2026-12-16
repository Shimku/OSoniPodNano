#!/bin/sh
# SPDX-License-Identifier: MIT
# The GPU switch for Android 4.0 to 5.0 (experimental): an empty file
# Android/gpu on the iPod makes Android put its screen together on the GPU
# (android/gpu, n7gl in linux.bin); without it Android draws as before.
# This only makes or removes that one empty file.
#
#   sh android-gpu.sh on       (iPod in Disk Mode)
#   sh android-gpu.sh off
#   sh android-gpu.sh          says whether it is on
#
# Settings for tests only: IPOD_VOLUME, IPOD_TEST_DIR=1 (accept a plain
# folder as the iPod).
set -u
KIT=$(cd "$(dirname "$0")" && pwd)
die() {
	echo "STOPPED: $*"
	echo "Nothing was changed. Send this Terminal text."
	exit 1
}
sha() { if command -v shasum >/dev/null 2>&1; then shasum -a 256 "$1" | cut -d' ' -f1; else sha256sum "$1" | cut -d' ' -f1; fi; }

MODE=status
case "${1:-}" in
"") ;;
on|off) MODE=$1 ;;
*) sed -n '7,9p' "$0"; exit 2 ;;
esac
VOL=${IPOD_VOLUME:-/Volumes/IPOD}
if [ -z "${IPOD_VOLUME:-}" ] && [ ! -d "$VOL/Apps" ]; then
	found=; n=0
	for v in /Volumes/* /media/*/* /run/media/*/* /media/* /mnt/*; do
		[ -d "$v/Apps" ] && { [ -d "$v/NanoApps" ] || [ -d "$v/iOS" ]; } && { found=$v; n=$((n + 1)); }
	done
	[ $n -gt 1 ] && die "more than one iPod-like disk; say which: IPOD_VOLUME=FOLDER (where the iPod is mounted) sh $0 $MODE"
	[ -n "$found" ] && VOL=$found
fi
[ -d "$VOL/Apps" ] || die "no iPod with NanoApps at $VOL. Put it in Disk Mode and wait until the computer shows it (Finder, or the file manager on Linux)."
if [ "${IPOD_TEST_DIR:-0}" != 1 ]; then
	mp=$(df -P "$VOL" | awk 'NR == 2 { for (i = 1; i <= 5; i++) $i = ""; sub(/^ +/, ""); print }')
	# macOS paths ignore case: /Volumes/IPOD also finds an iPod named "iPod"
	# (Mac-formatted, HFS+); go on with the name it is mounted as
	[ "$mp" != "$VOL" ] && [ "$mp" -ef "$VOL" ] && VOL=$mp
	[ "$mp" = "$VOL" ] || die "$VOL is not a mounted disk"
fi
[ -d "$VOL/Android" ] || die "no Android folder on the iPod at $VOL: copy the Android images first (copy-android-images.sh)"
F="$VOL/Android/gpu"
echo "iPod:    $VOL"
# the GPU needs a linux.bin that has it (an older one leaves the file alone)
want=$(sed -n 's/^\([0-9a-f]\{64\}\)  iPod\/iOS\/linux.bin$/\1/p' "$KIT/tiles-SHA256SUMS.txt" 2>/dev/null)
tname=$(cat "$KIT/tiles-NAME.txt" 2>/dev/null)
if [ -n "$want" ] && [ -f "$VOL/iOS/linux.bin" ] && [ "$(sha "$VOL/iOS/linux.bin")" != "$want" ]; then
	echo "Note: the iPod's iOS/linux.bin is not ${tname:-the tiles kit}'s; an older one ignores the switch."
fi
case "$MODE" in
status)
	if [ -e "$F" ]; then echo "ANDROID_GPU_IS_ON (Android/gpu is there)"; else echo "ANDROID_GPU_IS_OFF"; fi ;;
on)
	if [ -e "$F" ] && [ ! -f "$F" ]; then die "Android/gpu is there but is not a file; left alone"; fi
	[ -e "$F" ] || : > "$F" || die "could not make Android/gpu"
	sync
	[ -f "$F" ] || die "Android/gpu is not there after making it"
	echo "ANDROID_GPU_ON: eject the iPod (sh $(dirname "$0")/eject-ipod.sh, or Finder or the file manager). Android 4.0 to 5.0 use the GPU from their next start." ;;
off)
	if [ -e "$F" ]; then
		[ -f "$F" ] && [ ! -s "$F" ] || die "Android/gpu is not the empty file this script makes; left alone"
		rm -f "$F" || die "could not remove Android/gpu"
		sync
	fi
	[ ! -e "$F" ] || die "Android/gpu is still there"
	echo "ANDROID_GPU_OFF: eject the iPod (sh $(dirname "$0")/eject-ipod.sh, or Finder or the file manager). Android draws without the GPU from its next start." ;;
esac
