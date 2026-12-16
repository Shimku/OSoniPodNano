#!/bin/sh
# Tests copy-webos.sh against a plain folder standing in for the iPod (no iPod involved).
#   sh webos_copy_test.sh KIT_DIR OS_TILES_LINUX_BIN
# SH=dash runs copy-webos.sh with dash (Ubuntu's sh) instead of sh.
# (KIT_DIR made by kit/make-webos-kit.sh; the linux.bin is the one in the
# kit's tiles-SHA256SUMS.txt, the kit in tiles-NAME.txt)
set -u
KIT=$1; LB=$2
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
pass=0; fail=0
ok() { echo "PASS $1"; pass=$((pass + 1)); }
bad() { echo "FAIL $1"; fail=$((fail + 1)); }
sha() { python3 -I -c 'import hashlib, sys; print(hashlib.sha256(open(sys.argv[1], "rb").read()).hexdigest())' "$1"; }
V="$T/ipod"; O="$T/orig"; B="$T/backups"
mkdir -p "$V/iOS" "$V/Apps" "$O"
cp "$LB" "$V/iOS/linux.bin"
K="$T/kit"; cp -r "$KIT" "$K"; rm -rf "$K/images"
# the kit's own record name (copy-webos.sh's NAME=, webos-5 on)
KN=$(sed -n 's/^NAME=//p' "$K/copy-webos.sh")
export IPOD_ORIGINALS="$O" NABASE_BACKUPS="$B" IPOD_TEST_DIR=1
SH=${SH:-sh}
run() { $SH "$K/copy-webos.sh" "$@" > "$T/out" 2>&1; }
# 1 no nano7kit backup: says so, goes on, stops with no image made yet
IPOD_VOLUME="$V" $SH "$K/copy-webos.sh" > "$T/out" 2>&1
grep -q "No nano7kit backup found: going on" "$T/out" && grep -q "no image made yet" "$T/out" && [ ! -d "$V/webOS" ] &&
	ok "no nano7kit: says so, goes on, stops with no image yet" || { bad "no-nano7kit path"; cat "$T/out"; }
mkdir -p "$B/b0"; printf '{\n  "volume": "%s",\n}\n' "$V" > "$B/b0/backup.json"; touch -t 202001010000 "$B/b0/backup.json"
run; grep -q "no backup from the last 2 hours" "$T/out" && [ ! -d "$V/webOS" ] && ok "refuses with only an old backup" || { bad "old backup gate"; cat "$T/out"; }
mkdir -p "$B/b1"; printf '{\n  "volume": "%s",\n}\n' "$V" > "$B/b1/backup.json"
TN=$(cat "$K/tiles-NAME.txt")
run --check; grep -q "$TN's (has what webOS needs)" "$T/out" && grep -q "webOS/webos.sqfs *not on the iPod" "$T/out" && grep -q WEBOS_CHECK_DONE "$T/out" &&
	ok "--check: $TN's linux.bin, nothing there yet" || { bad "--check before"; cat "$T/out"; }
# 2 wrong linux.bin
cp "$V/iOS/linux.bin" "$T/lb"; echo x >> "$V/iOS/linux.bin"
run; grep -q "not $TN's" "$T/out" && [ ! -d "$V/webOS" ] && ok "refuses another linux.bin" || bad "linux.bin gate"
cp "$T/lb" "$V/iOS/linux.bin"
# 3 an image
mkdir -p "$K/images/iPod/webOS"; head -c 300000 /dev/urandom > "$K/images/iPod/webOS/webos.sqfs"
IMG=$(sha "$K/images/iPod/webOS/webos.sqfs")
echo "$IMG  iPod/webOS/webos.sqfs" > "$K/images/BUILT-SHA256SUMS.txt"
# 3b an image from the older kit (no wallpaper made with it): refused
run; grep -q "made by an older webOS kit" "$T/out" && [ ! -d "$V/webOS" ] && ok "refuses an image made without the wallpaper" || { bad "old image gate"; cat "$T/out"; }
head -c 5000 /dev/urandom > "$K/images/iPod/webOS/wallpaper.png"
WP=$(sha "$K/images/iPod/webOS/wallpaper.png")
echo "$WP  iPod/webOS/wallpaper.png" >> "$K/images/BUILT-SHA256SUMS.txt"
# 4 a changed kit file
cp "$K/iPod/webOS/webos.sh" "$T/ws"; echo "# x" >> "$K/iPod/webOS/webos.sh"
run; grep -q "changed or is missing" "$T/out" && [ ! -d "$V/webOS" ] && ok "refuses a changed kit file, iPod untouched" || { bad "changed-file gate"; cat "$T/out"; }
cp "$T/ws" "$K/iPod/webOS/webos.sh"
# 5 no room
(IPOD_FREE_KB=100; export IPOD_FREE_KB; run); grep -q "not enough room" "$T/out" && [ ! -d "$V/webOS" ] && ok "refuses when there is no room" || bad "room gate"
# 6 copy
run; n=0
for f in webOS/webos.sh webOS/touchhid webOS/fbshim.so webOS/fbscale Apps/webOS.nanoapp/manifest.napp Apps/webOS.nanoapp/app.hbapp Apps/webOS.nanoapp/icon.bin; do
	[ "$(sha "$V/$f")" = "$(sha "$K/iPod/$f")" ] && n=$((n + 1))
done
grep -q WEBOS_COPY_OK "$T/out" && [ $n = 7 ] && [ "$(sha "$V/webOS/webos.sqfs")" = "$IMG" ] && [ "$(sha "$V/webOS/wallpaper.png")" = "$WP" ] &&
	ok "copies all nine (webOS folder and Home tile) and reads them back" || { bad "copy"; cat "$T/out"; }
ls "$V/webOS" "$V/Apps/webOS.nanoapp" | grep -q '\.part$' && bad "part file left" || ok "no temporary file left"
# 7 check, copy again
run --check; [ "$(grep -c "this kit's" "$T/out")" = 9 ] && ok "--check: all nine this kit's" || { bad "--check after"; cat "$T/out"; }
run; [ "$(grep -c "^same " "$T/out")" = 9 ] && grep -q WEBOS_COPY_OK "$T/out" && ok "second copy changes nothing" || bad "second copy"
# 8 undo: none were there before, so all go, and the folders too
run --undo; grep -q WEBOS_UNDO_OK "$T/out" && [ ! -d "$V/webOS" ] && [ ! -d "$V/Apps/webOS.nanoapp" ] && [ -d "$V/Apps" ] &&
	ok "--undo takes all nine and their folders away (Apps stays)" || { bad "undo"; cat "$T/out"; }
run --undo; grep -q "nothing to undo" "$T/out" && ok "second --undo does nothing" || bad "second undo"
# 9 an older start script there: kept on this computer, put back by --undo
mkdir -p "$V/webOS"; echo "old script" > "$V/webOS/webos.sh"; OLDS=$(sha "$V/webOS/webos.sh"); rm -rf "$O/$KN"
run; S=$(ls -d "$O/$KN"/2*/ | head -1)
[ "$(sha "$S/webOS/webos.sh")" = "$OLDS" ] && grep -q "kept     webOS/webos.sh" "$T/out" && ok "keeps the iPod's older file on this computer" || { bad "kept copy"; cat "$T/out"; }
# 10 undo leaves a file it did not copy
echo other > "$V/webOS/fbscale"; run --undo
grep -q "left     webOS/fbscale" "$T/out" && [ "$(sha "$V/webOS/webos.sh")" = "$OLDS" ] && [ ! -e "$V/webOS/webos.sqfs" ] &&
	ok "--undo puts the old script back, leaves a file it did not copy" || { bad "undo mixed"; cat "$T/out"; }
# 11 an earlier webOS kit's copy (webos-3: its record in orig/webos, its
# files on the iPod, the image the same): this kit keeps webos-3's files
# and its --undo puts exactly them back; webos-3's record is left alone
rm -rf "$V/webOS" "$V/Apps/webOS.nanoapp" "$O"; mkdir -p "$V/webOS" "$O/webos/20261208-1200"
for f in webos.sh touchhid fbshim.so fbscale; do echo "webos-3 $f" > "$V/webOS/$f"; done
cp "$K/images/iPod/webOS/webos.sqfs" "$V/webOS/webos.sqfs"
printf 'made 20261208-1200\nipod %s\nsaved-in %s\n' "$V" "$O/webos/20261208-1200" > "$O/webos/last-copy.txt"
before=$(cd "$V" && find . -type f | LC_ALL=C sort | while read -r f; do echo "$(sha "$f") $f"; done)
run; grep -q WEBOS_COPY_OK "$T/out" && grep -q "kept     webOS/fbscale" "$T/out" && grep -q "^same     webOS/webos.sqfs" "$T/out" &&
	ok "over webos-3: its files kept on the Mac, the same image left" || { bad "over webos-3"; cat "$T/out"; }
run --undo; after=$(cd "$V" && find . -type f | LC_ALL=C sort | while read -r f; do echo "$(sha "$f") $f"; done)
[ "$before" = "$after" ] && [ -f "$O/webos/last-copy.txt" ] && ok "--undo after it: exactly webos-3's files again, its record untouched" || { bad "undo over webos-3"; echo "$after"; cat "$T/out"; }
# 12 over webos-4 (kit-22: its record in orig/webos-4, its files on the
# iPod): this kit keeps them in its own record (webos-5), and its --undo
# puts exactly webos-4's files back; webos-4's record is left alone
rm -rf "$V/webOS" "$V/Apps/webOS.nanoapp" "$O"; mkdir -p "$V/webOS" "$V/Apps/webOS.nanoapp" "$O/webos-4/20261210-1130"
for f in webos.sh touchhid fbshim.so fbscale wallpaper.png; do echo "webos-4 $f" > "$V/webOS/$f"; done
for f in manifest.napp app.hbapp icon.bin; do cp "$K/iPod/Apps/webOS.nanoapp/$f" "$V/Apps/webOS.nanoapp/$f"; done
cp "$K/images/iPod/webOS/webos.sqfs" "$V/webOS/webos.sqfs"
printf 'made 20261210-1130\nipod %s\nsaved-in %s\n' "$V" "$O/webos-4/20261210-1130" > "$O/webos-4/last-copy.txt"
before=$(cd "$V" && find . -type f | LC_ALL=C sort | while read -r f; do echo "$(sha "$f") $f"; done)
run; grep -q WEBOS_COPY_OK "$T/out" && grep -q "kept     webOS/fbshim.so" "$T/out" && grep -q "^same     Apps/webOS.nanoapp/icon.bin" "$T/out" && [ -f "$O/$KN/last-copy.txt" ] &&
	ok "over webos-4: its files kept in $KN's own record, the same tile left" || { bad "over webos-4"; cat "$T/out"; }
run --undo; after=$(cd "$V" && find . -type f | LC_ALL=C sort | while read -r f; do echo "$(sha "$f") $f"; done)
[ "$before" = "$after" ] && [ -f "$O/webos-4/last-copy.txt" ] && ok "--undo after it: exactly webos-4's files again, its record untouched" || { bad "undo over webos-4"; echo "$after"; cat "$T/out"; }
# 13 nothing of one system in the scripts a person runs (a Mac or Linux)
if grep -n -E '(^|[^a-z_])(sips|diskutil|hdiutil|shasum|sha256sum|stat -f|date -j|sed -i|cp -X|du -h|du -sh|mktemp|unzip|xattr|open -a)([^a-z_]|$)' "$K/copy-webos.sh" "$K/mac/make-webos-image.sh" > "$T/sys"; then
	bad "a command of one system in the kit's scripts"; cat "$T/sys"
elif grep -v -E '^[[:space:]]*#' "$K/copy-webos.sh" "$K/mac/make-webos-image.sh" |
	grep -n -E '(^|[;&|(`]|\$\(|then|do|else)[[:space:]]*python3[[:space:]]+([^-]|-[^I])' > "$T/sys"; then
	bad "python3 without -I"; cat "$T/sys"
else ok "only POSIX sh and python3 -I in the kit's scripts"; fi
echo "passed $pass, failed $fail"
[ $fail = 0 ]
