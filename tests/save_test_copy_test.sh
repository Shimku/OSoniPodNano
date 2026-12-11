#!/bin/sh
# Tests copy-save-test.sh against a plain folder standing in for the iPod (no iPod involved).
#   sh save_test_copy_test.sh KIT_DIR    (KIT_DIR made by kit/make-save-test-kit.sh)
set -u
KIT=$1
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
pass=0; fail=0
ok() { echo "PASS $1"; pass=$((pass + 1)); }
bad() { echo "FAIL $1"; fail=$((fail + 1)); }
sha() { if command -v shasum >/dev/null 2>&1; then shasum -a 256 "$1" | cut -d' ' -f1; else sha256sum "$1" | cut -d' ' -f1; fi; }
V="$T/ipod"; O="$T/orig"; B="$T/backups"
mkdir -p "$V/iOS" "$V/Apps/Linux.nanoapp" "$O"
echo "the tiles kit's linux.bin" > "$V/iOS/linux.bin"; LB=$(sha "$V/iOS/linux.bin")
echo "linux tile" > "$V/Apps/Linux.nanoapp/app.hbapp"; LT=$(sha "$V/Apps/Linux.nanoapp/app.hbapp")
K="$T/kit"; cp -r "$KIT" "$K"
export IPOD_ORIGINALS="$O" NABASE_BACKUPS="$B" IPOD_TEST_DIR=1
run() { sh "$K/copy-save-test.sh" "$@" > "$T/out" 2>&1; }
F="iOS/savetest.bin Apps/SaveTest.nanoapp/app.hbapp Apps/SaveTest.nanoapp/icon.bin Apps/SaveTest.nanoapp/manifest.napp"
# 1 the kit itself
(cd "$K" && shasum -a 256 -c SHA256SUMS.txt >/dev/null 2>&1) && ok "kit sums" || bad "kit sums"
# 2 nano7kit backups folder with no recent backup: stops
mkdir -p "$B/old"; printf '{\n  "volume": "%s",\n}\n' "$V" > "$B/old/backup.json"; touch -t 202001010000 "$B/old/backup.json"
IPOD_VOLUME="$V" sh "$K/copy-save-test.sh" > "$T/out" 2>&1
grep -q "no backup from the last 2 hours" "$T/out" && [ ! -e "$V/iOS/savetest.bin" ] && ok "stops without a recent backup" || { bad "backup gate"; cat "$T/out"; }
mkdir -p "$B/b1"; printf '{\n  "volume": "%s",\n}\n' "$V" > "$B/b1/backup.json"
# 3 check
run --check; [ "$(grep -c "not on the iPod" "$T/out")" = 4 ] && grep -q SAVETEST_CHECK_DONE "$T/out" && ok "--check: four, none there yet" || { bad "--check before"; cat "$T/out"; }
# 4 a changed kit file
cp "$K/iPod/iOS/savetest.bin" "$T/sb"; echo x >> "$K/iPod/iOS/savetest.bin"
run; grep -q "changed or is missing" "$T/out" && [ ! -e "$V/iOS/savetest.bin" ] && ok "refuses a changed kit file, iPod untouched" || { bad "changed-file gate"; cat "$T/out"; }
cp "$T/sb" "$K/iPod/iOS/savetest.bin"
# 5 no room
(IPOD_FREE_KB=100; export IPOD_FREE_KB; run); grep -q "not enough room" "$T/out" && [ ! -e "$V/iOS/savetest.bin" ] && ok "refuses when there is no room" || bad "room gate"
# 6 copy
run; n=0
for f in $F; do [ "$(sha "$V/$f")" = "$(sha "$K/iPod/$f")" ] && n=$((n + 1)); done
grep -q SAVETEST_COPY_OK "$T/out" && [ $n = 4 ] && ok "copies all four and reads them back" || { bad "copy"; cat "$T/out"; }
[ "$(sha "$V/iOS/linux.bin")" = "$LB" ] && [ "$(sha "$V/Apps/Linux.nanoapp/app.hbapp")" = "$LT" ] && [ ! -e "$V/iOS/save-tiles" ] &&
	ok "linux.bin, the Linux tile and save-tiles untouched" || bad "other files changed"
find "$V" -name '*.part' | grep -q . && bad "part file left" || ok "no temporary file left"
# 7 check, copy again
run --check; [ "$(grep -c "this kit's" "$T/out")" = 4 ] && ok "--check: all four this kit's" || { bad "--check after"; cat "$T/out"; }
run; [ "$(grep -c "^same " "$T/out")" = 4 ] && grep -q SAVETEST_COPY_OK "$T/out" && ok "second copy changes nothing" || bad "second copy"
# 8 undo
run --undo; grep -q SAVETEST_UNDO_OK "$T/out" && [ ! -e "$V/iOS/savetest.bin" ] && [ ! -d "$V/Apps/SaveTest.nanoapp" ] &&
	[ "$(sha "$V/iOS/linux.bin")" = "$LB" ] && ok "--undo takes all four and the folder away, linux.bin stays" || { bad "undo"; cat "$T/out"; }
run --undo; grep -q "nothing to undo" "$T/out" && ok "second --undo does nothing" || bad "second undo"
# 9 an older savetest.bin there: kept on the Mac, put back by --undo
echo "old" > "$V/iOS/savetest.bin"; OLDS=$(sha "$V/iOS/savetest.bin"); rm -rf "$O/save-test"
run; S=$(ls -d "$O"/save-test/2*/ | head -1)
[ "$(sha "$S/iOS/savetest.bin")" = "$OLDS" ] && grep -q "kept     iOS/savetest.bin" "$T/out" && ok "keeps the iPod's older file on the Mac" || { bad "kept copy"; cat "$T/out"; }
echo other > "$V/Apps/SaveTest.nanoapp/icon.bin"; run --undo
grep -q "left     Apps/SaveTest.nanoapp/icon.bin" "$T/out" && [ "$(sha "$V/iOS/savetest.bin")" = "$OLDS" ] && [ ! -e "$V/Apps/SaveTest.nanoapp/app.hbapp" ] &&
	ok "--undo puts the old file back, leaves a file it did not copy" || { bad "undo mixed"; cat "$T/out"; }
echo "passed $pass, failed $fail"
[ $fail = 0 ]
