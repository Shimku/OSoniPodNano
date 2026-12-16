#!/bin/sh
# SPDX-License-Identifier: MIT
# Ejects the iPod (in Disk Mode) so it can be unplugged, on a Mac or on
# Linux. It writes nothing to the iPod; it only finishes pending writes
# and unmounts it.
#
#   sh eject-ipod.sh           the iPod with NanoApps (or IPOD_VOLUME=FOLDER)
#
# macOS: diskutil eject. Linux: udisksctl (unmount, then power-off, which
# makes the iPod leave Disk Mode), or the eject command, or umount (may ask
# for sudo).
set -u
die() { echo "STOPPED: $*"; exit 1; }

VOL=${IPOD_VOLUME:-/Volumes/IPOD}
if [ -z "${IPOD_VOLUME:-}" ] && [ ! -d "$VOL/Apps" ]; then
	found=; n=0
	for v in /Volumes/* /media/*/* /run/media/*/* /media/* /mnt/*; do
		[ -d "$v/Apps" ] && { [ -d "$v/NanoApps" ] || [ -d "$v/iOS" ]; } && { found=$v; n=$((n + 1)); }
	done
	[ $n -gt 1 ] && die "more than one iPod-like disk; say which: IPOD_VOLUME=FOLDER (where the iPod is mounted) sh $0"
	[ -n "$found" ] && VOL=$found
fi
[ -d "$VOL/Apps" ] || die "no iPod with NanoApps at $VOL (no Apps folder): nothing to eject"
mp=$(df -P "$VOL" | awk 'NR == 2 { for (i = 1; i <= 5; i++) $i = ""; sub(/^ +/, ""); print }')
# macOS paths ignore case: /Volumes/IPOD also finds an iPod named "iPod"
# (Mac-formatted, HFS+); go on with the name it is mounted as
[ "$mp" != "$VOL" ] && [ "$mp" -ef "$VOL" ] && VOL=$mp
[ "$mp" = "$VOL" ] || die "$VOL is not a mounted disk"
dev=$(df -P "$VOL" | awk 'NR == 2 { print $1 }')
echo "iPod:    $VOL ($dev)"
sync

if [ "$(uname -s)" = Darwin ]; then
	# Spotlight, Finder or a disk scanner can hold a disk that was just
	# written for a few seconds: a few tries before giving up
	for i in 1 2 3 4 5; do
		diskutil eject "$VOL" && { echo "IPOD_EJECTED: unplug it."; exit 0; }
		[ $i = 5 ] || { echo "  (something still has it open; trying again in 5 s)"; sleep 5; }
	done
	die "diskutil could not eject it (close any window or Terminal using it, then run this again)"
fi

# Linux: the whole disk the partition is on (sdb for sdb1), for power-off
disk=
if command -v lsblk >/dev/null 2>&1; then
	p=$(lsblk -no PKNAME "$dev" 2>/dev/null | head -n 1)
	[ -n "$p" ] && disk=/dev/$p
fi
if command -v udisksctl >/dev/null 2>&1 && udisksctl unmount -b "$dev" >/dev/null 2>&1; then
	if [ -n "$disk" ] && udisksctl power-off -b "$disk" >/dev/null 2>&1; then
		echo "IPOD_EJECTED: unplug it."
	else
		echo "IPOD_EJECTED: unmounted; unplug it (or hold Sleep/Wake and Home to leave Disk Mode)."
	fi
	exit 0
fi
umount "$VOL" 2>/dev/null || sudo umount "$VOL" || die "could not unmount $VOL (close any window or terminal using it, then run this again)"
if [ -n "$disk" ] && command -v eject >/dev/null 2>&1; then
	eject "$disk" 2>/dev/null || sudo eject "$disk" 2>/dev/null || true
fi
echo "IPOD_EJECTED: unplug it."
