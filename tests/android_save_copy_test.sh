#!/bin/sh
# Tests copy-android-save.sh against a plain folder standing in for the iPod (no iPod involved).
#   sh android_save_copy_test.sh KIT_DIR TILES_KIT_DIR
# (KIT_DIR made by kit/make-android-save-kit.sh from TILES_KIT_DIR)
set -u
KIT=$1; TK=$2
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
pass=0; fail=0
ok() { echo "PASS $1"; pass=$((pass + 1)); }
bad() { echo "FAIL $1"; fail=$((fail + 1)); }
sha() { if command -v shasum >/dev/null 2>&1; then shasum -a 256 "$1" | cut -d' ' -f1; else sha256sum "$1" | cut -d' ' -f1; fi; }
V="$T/ipod"; O="$T/orig"; B="$T/backups"
mkdir -p "$V/iOS" "$V/Apps/Android.nanoapp" "$V/Android" "$V/Music" "$O"
echo "an older tiles kit's linux.bin" > "$V/iOS/linux.bin"; OLB=$(sha "$V/iOS/linux.bin")
echo "old android tile" > "$V/Apps/Android.nanoapp/app.hbapp"
for r in 2.3 4.4; do echo "image $r" > "$V/Android/android-$r.sqfs"; done
echo "a song" > "$V/Music/a song.m4a"
K="$T/kit"; cp -r "$KIT" "$K"
TN=$(cat "$K/tiles-NAME.txt")
export IPOD_ORIGINALS="$O" NABASE_BACKUPS="$B" IPOD_TEST_DIR=1
run() { sh "$K/copy-android-save.sh" "$@" > "$T/out" 2>&1; }
(cd "$K" && sha256sum -c SHA256SUMS.txt >/dev/null 2>&1 || shasum -a 256 -c SHA256SUMS.txt >/dev/null 2>&1) && ok "kit sums" || bad "kit sums"
D=$(sed -n 's/^data-empty-img //p' "$K/data/DATA.txt")
[ "$(gunzip -c "$K/data/data-empty.img.gz" > "$T/d.img" && sha "$T/d.img")" = "$D" ] && [ "$(wc -c < "$T/d.img" | tr -d ' ')" = 67108864 ] &&
	ok "the data file unpacks to 64 MB with its check number" || bad "data file"
[ "$(cat "$K/iPod/iOS/save-tiles")" = on ] && [ ! -e "$K/iPod/iOS/linux.bin" ] && [ ! -e "$K/iPod/Apps" ] &&
	ok "the kit carries save-tiles (on), no linux.bin or tile of its own" || bad "kit contents"
mkdir -p "$B"; run; grep -q "no backup from the last 2 hours" "$T/out" && [ ! -e "$V/iOS/save-tiles" ] && ok "no backup: stops, nothing changed" || { bad "backup gate"; cat "$T/out"; }
mkdir -p "$B/b1"; printf '{\n  "volume": "%s",\n}\n' "$V" > "$B/b1/backup.json"
run --check; grep -q ANDROIDSAVE_CHECK_DONE "$T/out" && grep -q "iOS/linux.bin *not $TN's: copy $TN first" "$T/out" &&
	grep -q "Android/data-2.3.img *not yet" "$T/out" && grep -q "Android/data-1.6.img *-" "$T/out" &&
	ok "--check: an older linux.bin named, data files not yet" || { bad "--check"; cat "$T/out"; }
run; grep -q "STOPPED: the iPod's iOS/linux.bin is not $TN's. Copy $TN first" "$T/out" && [ ! -e "$V/iOS/save-tiles" ] && [ ! -e "$V/Android/data-2.3.img" ] &&
	ok "copy over an older tiles kit: stops, nothing changed" || { bad "older tiles"; cat "$T/out"; }
# the tiles kit copied: its linux.bin and Android tile
cp "$TK/iPod/iOS/linux.bin" "$V/iOS/linux.bin"; cp "$TK/iPod/Apps/Android.nanoapp/app.hbapp" "$V/Apps/Android.nanoapp/app.hbapp"
LB=$(sha "$V/iOS/linux.bin"); AT=$(sha "$V/Apps/Android.nanoapp/app.hbapp")
run --check; grep -q "iOS/linux.bin *$TN's (it can save)" "$T/out" && grep -q "Apps/Android.nanoapp/app.hbapp *$TN's (it can save)" "$T/out" &&
	ok "--check with the tiles kit there: says it can save" || { bad "--check tiles"; cat "$T/out"; }
run --only 3.1; grep -q "is not one of" "$T/out" && ok "--only with a wrong release: stops" || { bad "--only wrong"; cat "$T/out"; }
(IPOD_FREE_KB=100000; export IPOD_FREE_KB; run); grep -q "not enough room" "$T/out" && [ ! -e "$V/Android/data-2.3.img" ] && ok "not enough room: stops before copying" || { bad "room"; cat "$T/out"; }
run; grep -q ANDROIDSAVE_COPY_OK "$T/out" && [ "$(sha "$V/Android/data-2.3.img")" = "$D" ] && [ "$(sha "$V/Android/data-4.4.img")" = "$D" ] &&
	[ ! -e "$V/Android/data-4.2.img" ] && [ "$(cat "$V/iOS/save-tiles")" = on ] &&
	[ "$(sha "$V/iOS/linux.bin")" = "$LB" ] && [ "$(sha "$V/Apps/Android.nanoapp/app.hbapp")" = "$AT" ] &&
	ok "copy: save-tiles and data files for 2.3 and 4.4 only; linux.bin and tile untouched" || { bad "copy"; cat "$T/out"; }
# Android has used its data file: a second copy must not replace it
echo "android's saved data" > "$V/Android/data-2.3.img"; SD=$(sha "$V/Android/data-2.3.img")
run --only 2.3,4.2; grep -q ANDROIDSAVE_COPY_OK "$T/out" && [ "$(sha "$V/Android/data-2.3.img")" = "$SD" ] && [ "$(sha "$V/Android/data-4.2.img")" = "$D" ] &&
	grep -q "kept     Android/data-2.3.img (already there" "$T/out" && ok "again with --only 2.3,4.2: 2.3's saved data kept, 4.2's made" || { bad "keep data"; cat "$T/out"; }
run --undo; grep -q ANDROIDSAVE_UNDO_OK "$T/out" && [ "$(sha "$V/iOS/linux.bin")" = "$LB" ] && [ "$(sha "$V/Apps/Android.nanoapp/app.hbapp")" = "$AT" ] &&
	[ ! -e "$V/iOS/save-tiles" ] && [ ! -e "$V/Android/data-2.3.img" ] && [ ! -e "$V/Android/data-4.4.img" ] && [ ! -e "$V/Android/data-4.2.img" ] &&
	[ -f "$V/Android/android-2.3.sqfs" ] && [ -f "$V/Music/a song.m4a" ] &&
	ok "--undo: save-tiles and the data files off; the tiles kit's linux.bin and tile and the rest untouched" || { bad "undo"; cat "$T/out"; }
SV=$(ls -d "$O"/android-save/2*/saved-data 2>/dev/null | head -n 1)
[ -n "$SV" ] && [ "$(sha "$SV/data-2.3.img")" = "$SD" ] && [ -f "$SV/data-4.4.img" ] && ok "--undo: Android's saved data copied to the computer first" || { bad "saved data"; ls -R "$O"; }
run --undo; grep -q "nothing to undo" "$T/out" && ok "--undo twice: says there is nothing to undo" || { bad "undo twice"; cat "$T/out"; }
[ "$OLB" != "$LB" ] || bad "test setup: the older linux.bin equals the kit's"
echo "passed $pass, failed $fail"
[ $fail = 0 ]
