#!/bin/sh
# Tests copy-save-test-2.sh against a plain folder standing in for the iPod (no iPod involved).
#   sh save_test_2_copy_test.sh KIT_DIR    (KIT_DIR made by kit/make-save-test-2-kit.sh)
set -u
KIT=$1
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
pass=0; fail=0
ok() { echo "PASS $1"; pass=$((pass + 1)); }
bad() { echo "FAIL $1"; fail=$((fail + 1)); }
sha() { if command -v shasum >/dev/null 2>&1; then shasum -a 256 "$1" | cut -d' ' -f1; else sha256sum "$1" | cut -d' ' -f1; fi; }
V="$T/ipod"; O="$T/orig"; B="$T/backups"
mkdir -p "$V/iOS" "$V/Apps/Linux.nanoapp" "$V/iPod_Control/iTunes" "$V/Music" "$O"
echo "the tiles kit's linux.bin" > "$V/iOS/linux.bin"; LB=$(sha "$V/iOS/linux.bin")
echo "linux tile" > "$V/Apps/Linux.nanoapp/app.hbapp"
echo "play counts" > "$V/iPod_Control/iTunes/Play Counts"; echo "a song" > "$V/Music/a song.m4a"
K="$T/kit"; cp -r "$KIT" "$K"
export IPOD_ORIGINALS="$O" NABASE_BACKUPS="$B" IPOD_TEST_DIR=1
run() { sh "$K/copy-save-test-2.sh" "$@" > "$T/out" 2>&1; }
F="iOS/savetest.bin Apps/SaveTest.nanoapp/app.hbapp Apps/SaveTest.nanoapp/icon.bin Apps/SaveTest.nanoapp/manifest.napp iOS/savetest2.img iOS/savetest2-new.bin"
(cd "$K" && shasum -a 256 -c SHA256SUMS.txt >/dev/null 2>&1) && ok "kit sums" || bad "kit sums"
[ "$(wc -c < "$K/iPod/iOS/savetest2.img" | tr -d ' ')" = 1048576 ] && [ "$(sha "$K/iPod/iOS/savetest2.img")" != "$(sha "$K/iPod/iOS/savetest2-new.bin")" ] &&
	ok "two different 1 MB test files" || bad "test files"
mkdir -p "$B/b1"; printf '{\n  "volume": "%s",\n}\n' "$V" > "$B/b1/backup.json"
run --verify; grep -q "no record of a copy" "$T/out" && ok "--verify before a copy: says so" || { bad "verify before"; cat "$T/out"; }
run --check; [ "$(grep -c "not on the iPod" "$T/out")" = 6 ] && grep -q SAVETEST2_CHECK_DONE "$T/out" && ok "--check: six, none there yet" || { bad "--check"; cat "$T/out"; }
run; n=0
for f in $F; do [ "$(sha "$V/$f")" = "$(sha "$K/iPod/$f")" ] && n=$((n + 1)); done
M=$(ls "$O"/save-test-2/2*/manifest-after-copy.txt 2>/dev/null | head -1)
grep -q SAVETEST2_COPY_OK "$T/out" && [ $n = 6 ] && [ -f "$M" ] && grep -q " iOS/linux.bin$" "$M" && grep -q " Music/a song.m4a$" "$M" &&
	ok "copies all six, then lists every file on the iPod" || { bad "copy"; cat "$T/out"; }
[ "$(sha "$V/iOS/linux.bin")" = "$LB" ] && [ ! -e "$V/iOS/save-tiles" ] && ok "linux.bin untouched, no save-tiles" || bad "other files changed"
# the test not run yet: not saved
run --verify; grep -q SAVETEST2_VERIFY_NOT_SAVED "$T/out" && ok "--verify, test not run: not saved, nothing else changed" || { bad "verify not run"; cat "$T/out"; }
# the test as the iPod would leave it: the file has the new contents; the
# iPod's own play counts changed (fine), and macOS's .fseventsd
cp "$V/iOS/savetest2-new.bin" "$V/iOS/savetest2.img"; echo "more plays" > "$V/iPod_Control/iTunes/Play Counts"
mkdir -p "$V/.fseventsd"; echo x > "$V/.fseventsd/0001"
run --verify; grep -q SAVETEST2_VERIFY_PASSED "$T/out" && grep -q "1 in iPod_Control" "$T/out" &&
	ok "--verify after the test: PASSED (iPod_Control and hidden files not counted)" || { bad "verify passed"; cat "$T/out"; }
# anything else changed: FAILED, and named
echo "changed" > "$V/Music/a song.m4a"
run --verify; grep -q SAVETEST2_VERIFY_FAILED "$T/out" && grep -q "Music/a song.m4a" "$T/out" &&
	ok "--verify with another file changed: FAILED, the file named" || { bad "verify failed"; cat "$T/out"; }
echo "a song" > "$V/Music/a song.m4a"
# a broken test file: FAILED
head -c 100 /dev/urandom > "$V/iOS/savetest2.img"
run --verify; grep -q SAVETEST2_VERIFY_FAILED "$T/out" && grep -q "neither the old nor the new" "$T/out" && ok "--verify with a wrong test file: FAILED" || { bad "verify wrong"; cat "$T/out"; }
cp "$V/iOS/savetest2-new.bin" "$V/iOS/savetest2.img"
# undo: all six go, the test file in its new form too
run --undo; grep -q SAVETEST2_UNDO_OK "$T/out" && [ ! -e "$V/iOS/savetest2.img" ] && [ ! -e "$V/iOS/savetest.bin" ] && [ ! -d "$V/Apps/SaveTest.nanoapp" ] &&
	[ "$(sha "$V/iOS/linux.bin")" = "$LB" ] && [ -f "$V/Music/a song.m4a" ] && ok "--undo takes all six away (the test file changed or not)" || { bad "undo"; cat "$T/out"; }
# save-test-1's tile and kernel there: kept on the Mac, put back by --undo
mkdir -p "$V/Apps/SaveTest.nanoapp"; echo "st1 kernel" > "$V/iOS/savetest.bin"; echo "st1 tile" > "$V/Apps/SaveTest.nanoapp/app.hbapp"
OLDK=$(sha "$V/iOS/savetest.bin"); rm -rf "$O/save-test-2"
run; grep -q "kept     iOS/savetest.bin" "$T/out" && grep -q SAVETEST2_COPY_OK "$T/out" && ok "over save-test-1: its kernel and tile kept on the Mac" || { bad "over st1"; cat "$T/out"; }
run --undo; [ "$(sha "$V/iOS/savetest.bin")" = "$OLDK" ] && [ "$(cat "$V/Apps/SaveTest.nanoapp/app.hbapp")" = "st1 tile" ] && [ ! -e "$V/iOS/savetest2.img" ] &&
	ok "--undo then puts save-test-1's back" || { bad "undo over st1"; cat "$T/out"; }
# the iPod gone or a file unreadable while every file is read (kit-22: it
# left Disk Mode halfway and the copy still said COPY_OK): STOPPED, no OK
rm -rf "$O/save-test-2"; run; chmod 000 "$V/Music/a song.m4a"
run --verify; grep -q "STOPPED: the iPod could not be read to the end" "$T/out" && ! grep -q SAVETEST2_VERIFY "$T/out" &&
	ok "--verify: a file it can't read stops it" || { bad "verify unreadable"; cat "$T/out"; }
rm -rf "$O/save-test-2"
run; grep -q "STOPPED: the iPod could not be read to the end" "$T/out" && grep -q "could not read Music/a song.m4a" "$T/out" &&
	! grep -q SAVETEST2_COPY_OK "$T/out" && [ "$(grep -c 'a song' "$T/out")" = 1 ] &&
	ok "copy: the same (one line, no COPY_OK)" || { bad "copy unreadable"; cat "$T/out"; }
chmod 644 "$V/Music/a song.m4a"
run; grep -q SAVETEST2_COPY_OK "$T/out" && ok "run again once it reads: COPY_OK" || { bad "copy again"; cat "$T/out"; }
echo "passed $pass, failed $fail"
[ $fail = 0 ]
