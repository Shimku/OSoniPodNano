#!/bin/sh
# Tests copy-sfos-real.sh against a plain folder standing in for the iPod (no iPod involved).
#   sh sfos_real_copy_test.sh KIT_DIR OS_TILES_LINUX_BIN
# (KIT_DIR made by kit/make-sfos-real-extra.sh; the linux.bin is the one
# in the kit's tiles-SHA256SUMS.txt, the kit in tiles-NAME.txt)
set -u
KIT=$1; LB=$2
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
pass=0; fail=0
ok() { echo "PASS $1"; pass=$((pass + 1)); }
bad() { echo "FAIL $1"; fail=$((fail + 1)); }
sha() { if command -v shasum >/dev/null 2>&1; then shasum -a 256 "$1" | cut -d' ' -f1; else sha256sum "$1" | cut -d' ' -f1; fi; }
V="$T/ipod"; O="$T/orig"; B="$T/backups"
mkdir -p "$V/iOS" "$V/Apps" "$V/Sailfish" "$O/sfos-extra"
cp "$LB" "$V/iOS/linux.bin"
echo "nemo image" > "$V/Sailfish/sailfish.sqfs"; NEMO=$(sha "$V/Sailfish/sailfish.sqfs")
K="$T/kit"; cp -r "$KIT" "$K"; rm -rf "$K/images"
export IPOD_ORIGINALS="$O" NABASE_BACKUPS="$B" IPOD_TEST_DIR=1
run() { sh "$K/copy-sfos-real.sh" "$@" > "$T/out" 2>&1; }
# 1 no nano7kit backup (NanoApps alone, since 6 Dec): it says so and goes
# on; with no image built yet it then stops, and the iPod is as it was
IPOD_VOLUME="$V" sh "$K/copy-sfos-real.sh" > "$T/out" 2>&1
grep -q "No nano7kit backup found: going on" "$T/out" && grep -q "no image made yet" "$T/out" &&
	[ "$(sha "$V/Sailfish/sailfish.sqfs")" = "$NEMO" ] && ok "no nano7kit: says so, goes on, stops with no image yet" || bad "no-nano7kit path"
mkdir -p "$B/b1"; printf '{\n  "volume": "%s",\n}\n' "$V" > "$B/b1/backup.json"
# 2 an earlier sfos-extra copy is only used to name its Nemo image
printf 'ipod %s\nhash %s Sailfish/sailfish.sqfs\n' "$V" "$NEMO" > "$O/sfos-extra/last-copy.txt"
TN=$(cat "$K/tiles-NAME.txt"); run --check; grep -q "$TN's (starts the Sailfish tile)" "$T/out" && grep -q "sfos-extra's Nemo image" "$T/out" && ok "--check: $TN's linux.bin, the Nemo image named" || { bad "--check before"; cat "$T/out"; }
# 3 wrong linux.bin
cp "$V/iOS/linux.bin" "$T/lb"; echo x >> "$V/iOS/linux.bin"
run; grep -q "not $TN's" "$T/out" && ok "refuses another linux.bin" || bad "linux.bin gate"
cp "$T/lb" "$V/iOS/linux.bin"
# 4 no image
run; grep -q "no image made yet" "$T/out" && ok "refuses with no image built" || bad "no-image gate"
mkdir -p "$K/images/iPod/Sailfish"; head -c 300000 /dev/urandom > "$K/images/iPod/Sailfish/sailfish.sqfs"
REAL=$(sha "$K/images/iPod/Sailfish/sailfish.sqfs")
echo "$REAL  iPod/Sailfish/sailfish.sqfs" > "$K/images/BUILT-SHA256SUMS.txt"
# 5 changed image (bad save)
echo y >> "$K/images/iPod/Sailfish/sailfish.sqfs"
run; grep -q "sailfish.sqfs changed or is missing since" "$T/out" && [ "$(sha "$V/Sailfish/sailfish.sqfs")" = "$NEMO" ] && ok "refuses a changed image, iPod untouched" || bad "changed-image gate"
head -c 300000 /dev/urandom > /dev/null
head -c 300000 "$K/images/iPod/Sailfish/sailfish.sqfs" > "$T/img" && mv "$T/img" "$K/images/iPod/Sailfish/sailfish.sqfs"
[ "$(sha "$K/images/iPod/Sailfish/sailfish.sqfs")" = "$REAL" ] || { bad "test setup"; exit 1; }
# 6 no room
(IPOD_FREE_KB=100; export IPOD_FREE_KB; run); grep -q "not enough room" "$T/out" && [ "$(sha "$V/Sailfish/sailfish.sqfs")" = "$NEMO" ] && ok "refuses when there is no room" || bad "room gate"
# 7 copy
run; grep -q SFOS_REAL_COPY_OK "$T/out" && [ "$(sha "$V/Sailfish/sailfish.sqfs")" = "$REAL" ] && ok "copies and reads back" || { bad "copy"; cat "$T/out"; }
S=$(ls -d "$O"/sfos-real-extra/2*/ | head -1)
[ "$(sha "$S/Sailfish/sailfish.sqfs")" = "$NEMO" ] && ok "kept the Nemo image on the Mac" || bad "saved copy"
[ ! -e "$V/Sailfish/sailfish.sqfs.part" ] && ok "no temporary file left" || bad "part file"
# 8 check, copy again
run --check; grep -q "real Sailfish OS image built on this computer" "$T/out" && ok "--check sees the image" || bad "--check"
run; grep -q "same     Sailfish/sailfish.sqfs" "$T/out" && ok "second copy changes nothing" || bad "second copy"
# 9 undo
run --undo; grep -q SFOS_REAL_UNDO_OK "$T/out" && [ "$(sha "$V/Sailfish/sailfish.sqfs")" = "$NEMO" ] && ok "--undo puts the earlier image back" || bad "undo"
run --undo; grep -q "nothing to undo" "$T/out" && ok "second --undo does nothing" || bad "second undo"
# 10 undo leaves a file it did not copy
run >/dev/null; echo other > "$V/Sailfish/sailfish.sqfs"; run --undo; grep -q "left     Sailfish/sailfish.sqfs" "$T/out" && ok "--undo leaves a file it did not copy" || bad "undo foreign file"
# 11 no image there before: copy, then --undo takes it away
run --undo >/dev/null 2>&1; rm -f "$V/Sailfish/sailfish.sqfs"; rm -rf "$O/sfos-real-extra"
run; grep -q SFOS_REAL_COPY_OK "$T/out" && [ "$(sha "$V/Sailfish/sailfish.sqfs")" = "$REAL" ] && ok "copies onto an iPod with no Sailfish image" || { bad "copy onto empty"; cat "$T/out"; }
run --undo; grep -q "removed  Sailfish/sailfish.sqfs" "$T/out" && [ ! -e "$V/Sailfish/sailfish.sqfs" ] && ok "--undo takes it away again" || { bad "undo onto empty"; cat "$T/out"; }
# 12 the ambience (kit-23): --ambience with none made stops; made, it copies
# only the ambience (the image stays), --check names it, a full copy says
# "same" for it, --undo takes it away again
rm -f "$V/Sailfish/sailfish.sqfs"; rm -rf "$O/sfos-real-extra"
run --ambience; grep -q "no ambience made yet" "$T/out" && [ ! -e "$V/Sailfish/ambience.png" ] && ok "--ambience with none made stops" || { bad "no-ambience gate"; cat "$T/out"; }
head -c 5000 /dev/urandom > "$K/images/iPod/Sailfish/ambience.png"; printf 'name=redtrain\nhighlight=#FF96BD\n' > "$K/images/iPod/Sailfish/ambience.txt"
for f in ambience.png ambience.txt; do echo "$(sha "$K/images/iPod/Sailfish/$f")  iPod/Sailfish/$f" >> "$K/images/BUILT-SHA256SUMS.txt"; done
AP=$(sha "$K/images/iPod/Sailfish/ambience.png")
run --ambience; grep -q SFOS_REAL_COPY_OK "$T/out" && [ "$(sha "$V/Sailfish/ambience.png")" = "$AP" ] && [ -f "$V/Sailfish/ambience.txt" ] &&
	[ ! -e "$V/Sailfish/sailfish.sqfs" ] && ok "--ambience copies only the ambience" || { bad "--ambience copy"; cat "$T/out"; }
run --check; grep -q "Sailfish/ambience.png *Jolla's ambience made on this computer" "$T/out" && ok "--check names the ambience" || { bad "--check ambience"; cat "$T/out"; }
run; grep -q "same     Sailfish/ambience.png" "$T/out" && grep -q "copied   Sailfish/sailfish.sqfs" "$T/out" && ok "full copy: the image, the ambience the same" || { bad "full copy with ambience"; cat "$T/out"; }
run --undo; grep -q "removed  Sailfish/ambience.png" "$T/out" && grep -q "removed  Sailfish/sailfish.sqfs" "$T/out" && [ ! -e "$V/Sailfish/ambience.txt" ] && ok "--undo takes the ambience away too" || { bad "undo ambience"; cat "$T/out"; }
# 13 an ambience file already on the iPod is kept and put back
echo "own wallpaper" > "$V/Sailfish/ambience.png"; OWN=$(sha "$V/Sailfish/ambience.png")
run --ambience >/dev/null; run --undo; [ "$(sha "$V/Sailfish/ambience.png")" = "$OWN" ] && grep -q "put back Sailfish/ambience.png" "$T/out" && ok "--undo puts an earlier ambience file back" || { bad "undo earlier ambience"; cat "$T/out"; }
# 13b one wallpaper, then another picked (kit-24): the second copy keeps
# nothing (the first was this script's own), and --undo takes the
# wallpaper away, as the iPod had none (not back to the first pick)
rm -f "$V/Sailfish/ambience.png" "$V/Sailfish/ambience.txt"; sleep 1
run --ambience >/dev/null
head -c 4000 /dev/urandom > "$K/images/iPod/Sailfish/ambience.png"; printf 'name=salamander\nhighlight=#FFFF8380\n' > "$K/images/iPod/Sailfish/ambience.txt"
for f in ambience.png ambience.txt; do echo "$(sha "$K/images/iPod/Sailfish/$f")  iPod/Sailfish/$f" >> "$K/images/BUILT-SHA256SUMS.txt"; done
run --ambience; grep -q "copied   Sailfish/ambience.png" "$T/out" && ! grep -q "^kept" "$T/out" &&
	[ "$(sha "$V/Sailfish/ambience.png")" = "$(sha "$K/images/iPod/Sailfish/ambience.png")" ] && ok "another wallpaper: copied, the first not kept as the iPod's" || { bad "second wallpaper"; cat "$T/out"; }
run --undo; [ ! -e "$V/Sailfish/ambience.png" ] && [ ! -e "$V/Sailfish/ambience.txt" ] && grep -q "removed  Sailfish/ambience.png" "$T/out" &&
	ok "--undo after two wallpapers: none, as before the first" || { bad "undo after two wallpapers"; cat "$T/out"; }
# 14 no macOS-only commands in the kit's scripts (they run on Linux too)
if grep -n -E '(^|[^a-z])(sips|diskutil|hdiutil|xattr|pbcopy|osascript|ditto)( |$)|sed -i|date -j|stat -f|open -a' "$K/copy-sfos-real.sh" "$K/mac/make-sfos-real-image.sh" > "$T/mac"; then
	bad "macOS-only commands:"; cat "$T/mac"; else ok "no macOS-only commands in the kit's scripts"; fi
echo "passed $pass, failed $fail"
[ $fail = 0 ]
