#!/bin/sh
# Host test of kit/copy-os-tiles.sh on a fake iPod folder (no iPod):
# copy, second copy refused, --check, --undo back to the exact files that
# were there (including the first tiles kit's iOS/.boot-once and its Linux
# tile, which this kit's Linux tile replaces), --only (some tiles, then
# the rest added later, undo after both), the backup
# gate, a damaged kit file, too little room. Runs the script with each
# shell it finds: sh, dash, bash --posix.
#
#   sh tests/os_tiles_copy_test.sh
set -u
HERE=$(cd "$(dirname "$0")/.." && pwd)
SCRIPT="$HERE/kit/copy-os-tiles.sh"
T=$(mktemp -d "${TMPDIR:-/tmp}/ostiles-test.XXXXXX")
trap 'rm -rf "$T"' EXIT
# the kit's own tag (TAG in the copy script: OSTILESNN)
TG=$(sed -n 's/^TAG=//p' "$(dirname "$0")/../kit/copy-os-tiles.sh")
pass=0
fail=0
ok() { if [ "$1" = 0 ]; then pass=$((pass + 1)); echo "ok   $2"; else fail=$((fail + 1)); echo "FAIL $2"; fi; }
sha() { if command -v shasum >/dev/null 2>&1; then shasum -a 256 "$1" | cut -d' ' -f1; else sha256sum "$1" | cut -d' ' -f1; fi; }

make_kit() { # DIR
	k=$1
	mkdir -p "$k/iPod/iOS"
	cp "$SCRIPT" "$k/"
	printf 'new linux.bin\n' > "$k/iPod/iOS/linux.bin"
	mkdir -p "$k/iPod/Apps/Data/TinyTalk"
	printf 'TTK2 model\n' > "$k/iPod/Apps/Data/TinyTalk/TINYTALK2.BIN"
	printf 'credit\n' > "$k/iPod/Apps/Data/TinyTalk/README.txt"
	for a in iOS Android Sailfish Chat Linux; do
		mkdir -p "$k/iPod/Apps/$a.nanoapp"
		for f in manifest.napp app.hbapp icon.bin; do printf 'new %s %s\n' "$a" "$f" > "$k/iPod/Apps/$a.nanoapp/$f"; done
	done
	( cd "$k" && find iPod -type f | sort | while read -r f; do echo "$(sha "$f")  $f"; done ) > "$k/SHA256SUMS.txt"
}

make_ipod() { # DIR: an iPod after the first tiles kit
	v=$1
	mkdir -p "$v/iOS" "$v/Apps/iOS.nanoapp" "$v/Apps/Android.nanoapp" "$v/Apps/Linux.nanoapp" "$v/Android" "$v/Sailfish"
	printf 'old linux.bin\n' > "$v/iOS/linux.bin"
	printf 'android\n' > "$v/iOS/.boot-once"
	for f in manifest.napp app.hbapp icon.bin; do
		printf 'old iOS %s\n' "$f" > "$v/Apps/iOS.nanoapp/$f"
		printf 'old Android %s\n' "$f" > "$v/Apps/Android.nanoapp/$f"
		printf 'old Linux %s\n' "$f" > "$v/Apps/Linux.nanoapp/$f"
	done
	printf 'img\n' > "$v/Android/android-1.6.sqfs"
	printf 'img\n' > "$v/Android/android-2.3.sqfs"
	printf 'music\n' > "$v/Apps/keep-me.txt"
}

snapshot() { ( cd "$1" && find . -type f | sort | while read -r f; do echo "$(sha "$f") $f"; done ); }

run_with() { # SHELL...
	sh_name=$*
	W="$T/$(echo "$sh_name" | tr ' /' '__')"
	mkdir -p "$W/backups/20261201-1200" "$W/orig"
	make_kit "$W/kit"
	make_ipod "$W/ipod"
	printf '{\n  "made": "x",\n  "volume": "%s",\n  "base": "nanoapps"\n}\n' "$W/ipod" > "$W/backups/20261201-1200/backup.json"
	before=$(snapshot "$W/ipod")
	export IPOD_TEST_DIR=1 IPOD_ORIGINALS="$W/orig" NABASE_BACKUPS="$W/backups" IPOD_VOLUME="$W/ipod"
	K="$W/kit/copy-os-tiles.sh"

	out=$($sh_name "$K" --check 2>&1); r=$?
	echo "$out" | grep -q ${TG}_CHECK_DONE; ok $(( r + $? )) "$sh_name: --check runs and changes nothing"
	[ "$(snapshot "$W/ipod")" = "$before" ]; ok $? "$sh_name: --check left the iPod as it was"

	out=$($sh_name "$K" 2>&1); r=$?
	echo "$out" | grep -q ${TG}_COPY_OK; ok $(( r + $? )) "$sh_name: copy ends with ${TG}_COPY_OK"
	good=0
	( cd "$W/kit" && sed 's/^\([0-9a-f]*\)  iPod\//\1  /' SHA256SUMS.txt ) > "$W/want.txt"
	while read -r h p; do [ "$(sha "$W/ipod/$p")" = "$h" ] || good=1; done < "$W/want.txt"
	ok $good "$sh_name: every kit file on the iPod, read back right"
	[ ! -e "$W/ipod/iOS/.boot-once" ]; ok $? "$sh_name: the first kit's iOS/.boot-once taken away"
	[ "$(cat "$W/ipod/Apps/Linux.nanoapp/app.hbapp")" = "new Linux app.hbapp" ]; ok $? "$sh_name: the first kit's Linux tile replaced by this kit's (the Linux shell)"
	[ -f "$W/ipod/Apps/keep-me.txt" ] && [ -f "$W/ipod/Android/android-2.3.sqfs" ]; ok $? "$sh_name: other files untouched"

	out=$($sh_name "$K" 2>&1); r=$?
	[ $r != 0 ] && echo "$out" | grep -q 'already copied'; ok $? "$sh_name: second copy refused"

	out=$($sh_name "$K" --undo 2>&1); r=$?
	echo "$out" | grep -q ${TG}_UNDO_OK; ok $(( r + $? )) "$sh_name: undo ends with ${TG}_UNDO_OK"
	[ "$(snapshot "$W/ipod")" = "$before" ]; ok $? "$sh_name: undo put back exactly what was there"
	[ ! -d "$W/ipod/Apps/Chat.nanoapp" ] && [ ! -d "$W/ipod/Apps/Sailfish.nanoapp" ]; ok $? "$sh_name: undo took away the new app folders"
	[ ! -d "$W/ipod/Apps/Data" ]; ok $? "$sh_name: undo took away the new model folder"
	[ -f "$W/ipod/Apps/Linux.nanoapp/app.hbapp" ]; ok $? "$sh_name: undo brought back the old Linux tile"

	# --only: linux.bin and the picked tiles, nothing else; later runs add
	# what was left out; undo puts back what was there before the first
	R17="$W/orig/$(sed -n 's/^NAME=//p' "$K")/last-copy.txt"
	out=$($sh_name "$K" --only android 2>&1); r=$?
	echo "$out" | grep -q ${TG}_COPY_OK; ok $(( r + $? )) "$sh_name: --only android copies"
	[ "$(cat "$W/ipod/iOS/linux.bin")" = "new linux.bin" ] && [ "$(cat "$W/ipod/Apps/Android.nanoapp/app.hbapp")" = "new Android app.hbapp" ]
	ok $? "$sh_name: --only android: linux.bin and the Android tile"
	[ ! -e "$W/ipod/Apps/Chat.nanoapp" ] && [ ! -e "$W/ipod/Apps/Sailfish.nanoapp" ] && [ ! -e "$W/ipod/Apps/Data" ] &&
		[ "$(cat "$W/ipod/Apps/Linux.nanoapp/app.hbapp")" = "old Linux app.hbapp" ] && [ "$(cat "$W/ipod/Apps/iOS.nanoapp/app.hbapp")" = "old iOS app.hbapp" ]
	ok $? "$sh_name: --only android: no other tile, no model; the iOS app and old Linux tile untouched"
	out=$($sh_name "$K" --check --only chat 2>&1); r=$?
	echo "$out" | grep -q 'Apps/Data/TinyTalk/TINYTALK2.BIN' && ! echo "$out" | grep -q 'Sailfish.nanoapp/'; ok $(( r + $? )) "$sh_name: --check --only chat lists Chat's files only"
	out=$($sh_name "$K" --only chat 2>&1); r=$?
	echo "$out" | grep -q 'Adding to the copy' && echo "$out" | grep -q ${TG}_COPY_OK; ok $(( r + $? )) "$sh_name: --only chat later adds to the copy"
	[ "$(cat "$W/ipod/Apps/Chat.nanoapp/app.hbapp")" = "new Chat app.hbapp" ] && [ -f "$W/ipod/Apps/Data/TinyTalk/TINYTALK2.BIN" ] && [ ! -e "$W/ipod/Apps/Sailfish.nanoapp" ]
	ok $? "$sh_name: --only chat: the Chat tile and its model, still no Sailfish"
	[ "$(grep -c ' iOS/linux.bin$' "$R17")" = 1 ]; ok $? "$sh_name: linux.bin in the record once (the original stays the saved one)"
	out=$($sh_name "$K" --only android,chat 2>&1); r=$?
	[ $r != 0 ] && echo "$out" | grep -q 'already copied'; ok $? "$sh_name: picking only what is already copied is refused"
	out=$($sh_name "$K" 2>&1); r=$?
	echo "$out" | grep -q ${TG}_COPY_OK; ok $(( r + $? )) "$sh_name: a full copy after --only adds the rest"
	good=0
	while read -r h p; do [ "$(sha "$W/ipod/$p")" = "$h" ] || good=1; done < "$W/want.txt"
	ok $good "$sh_name: after the three copies every kit file is on the iPod"
	out=$($sh_name "$K" --undo 2>&1); r=$?
	[ "$(snapshot "$W/ipod")" = "$before" ]; ok $(( r + $? )) "$sh_name: undo after three copies puts back exactly what was there"
	out=$($sh_name "$K" --only tetris 2>&1); r=$?
	[ $r = 2 ] && [ "$(snapshot "$W/ipod")" = "$before" ] && [ ! -f "$R17" ]; ok $? "$sh_name: --only with an unknown tile refused, nothing changed"
	out=$($sh_name "$K" --undo --only chat 2>&1); r=$?
	[ $r = 2 ]; ok $? "$sh_name: --undo takes no --only"

	# an earlier os-tiles-17 copy (its own record) does not block this kit
	mkdir -p "$W/orig/os-tiles-17"
	printf 'made 20261201-1300\n' > "$W/orig/os-tiles-17/last-copy.txt"
	out=$($sh_name "$K" 2>&1); r=$?
	echo "$out" | grep -q ${TG}_COPY_OK; ok $(( r + $? )) "$sh_name: copies over an earlier os-tiles-17"
	out=$($sh_name "$K" --undo 2>&1); r=$?
	[ "$(snapshot "$W/ipod")" = "$before" ]; ok $(( r + $? )) "$sh_name: and undo puts back what was there"
	[ -f "$W/orig/os-tiles-17/last-copy.txt" ]; ok $? "$sh_name: the os-tiles-17 record left alone"

	# backup older than 2 hours: refused, nothing changed
	touch -t 202001010000 "$W/backups/20261201-1200/backup.json"
	out=$($sh_name "$K" 2>&1); r=$?
	[ $r != 0 ] && echo "$out" | grep -q 'no backup from the last 2 hours'; ok $? "$sh_name: old backup refused"
	[ "$(snapshot "$W/ipod")" = "$before" ]; ok $? "$sh_name: nothing changed after the refusal"
	touch "$W/backups/20261201-1200/backup.json"

	# no nano7kit at all (NanoApps installed its own way): goes on, and undo
	# still puts back exactly what was there
	out=$(HOME="$W" NABASE_BACKUPS="$W/no-nano7kit" $sh_name "$K" 2>&1); r=$?
	echo "$out" | grep -q "No nano7kit backup found: going on" && echo "$out" | grep -q ${TG}_COPY_OK; ok $(( r + $? )) "$sh_name: no nano7kit: says so and copies"
	out=$(HOME="$W" NABASE_BACKUPS="$W/no-nano7kit" $sh_name "$K" --undo 2>&1); r=$?
	[ "$(snapshot "$W/ipod")" = "$before" ]; ok $(( r + $? )) "$sh_name: no nano7kit: undo puts back what was there"

	# an iPod with NanoApps only (no iOS port, no iOS folder, no iOS app) and
	# no nano7kit: the four tiles and linux.bin go on, no iOS tile is added
	N="$W/nanoapps-only"; mkdir -p "$N/Apps" "$N/NanoApps"; printf 'app\n' > "$N/Apps/keep-me.txt"
	nbefore=$(snapshot "$N")
	out=$(HOME="$W" NABASE_BACKUPS="$W/no-nano7kit" IPOD_VOLUME="$N" IPOD_ORIGINALS="$W/orig-n" $sh_name "$K" 2>&1); r=$?
	echo "$out" | grep -q ${TG}_COPY_OK && [ -f "$N/iOS/linux.bin" ] && [ -f "$N/Apps/Android.nanoapp/app.hbapp" ] && [ ! -e "$N/Apps/iOS.nanoapp" ]
	ok $(( r + $? )) "$sh_name: NanoApps-only iPod: tiles and linux.bin copied, no iOS app added"
	out=$(HOME="$W" NABASE_BACKUPS="$W/no-nano7kit" IPOD_VOLUME="$N" IPOD_ORIGINALS="$W/orig-n" $sh_name "$K" --undo 2>&1); r=$?
	[ "$(snapshot "$N")" = "$nbefore" ]; ok $(( r + $? )) "$sh_name: NanoApps-only iPod: undo puts back what was there"

	# a damaged kit file: refused before anything is saved or copied
	printf 'x' >> "$W/kit/iPod/Apps/Chat.nanoapp/app.hbapp"
	out=$($sh_name "$K" 2>&1); r=$?
	[ $r != 0 ] && echo "$out" | grep -q 'damaged'; ok $? "$sh_name: damaged kit file refused"
	[ "$(snapshot "$W/ipod")" = "$before" ]; ok $? "$sh_name: nothing changed after the refusal"
	make_kit "$W/kit"

	# too little room
	out=$(IPOD_FREE_KB=100 $sh_name "$K" 2>&1); r=$?
	[ $r != 0 ] && echo "$out" | grep -q 'not enough room'; ok $? "$sh_name: too little room refused"
	unset IPOD_TEST_DIR IPOD_ORIGINALS NABASE_BACKUPS IPOD_VOLUME
}

run_with sh
command -v dash >/dev/null 2>&1 && run_with dash
command -v bash >/dev/null 2>&1 && run_with bash --posix
echo "$pass passed, $fail failed"
[ $fail = 0 ]
