#!/bin/sh
# SPDX-License-Identifier: MIT
# Put the OS tiles kit (os-tiles-22) together from what was built:
#   iOS/linux.bin   make os-tiles (build/os/linux-os.bin: Android,
#                   Sailfish, Chat and the Linux shell only, the 62 MB level)
#   Apps/*.nanoapp  NanoApps claude/os-tiles: ./start package ios, android,
#                   firefoxos, sailfish, chat, linux (build/packages/*.zip;
#                   Firefox OS's "Firefox OS.nanoapp" goes in as
#                   FirefoxOS.nanoapp: the copy scripts take no spaces, and
#                   the Home Screen's label is the app's own)
#   Apps/Data/TinyTalk/TINYTALK2.BIN  Chat's TinyTalk 2 model
#                   (tools/tinytalk2.py fetch + convert; CC BY-NC-SA 4.0,
#                   so its README.txt with the credit goes next to it)
# plus copy-os-tiles.sh, README.txt (kit/os-tiles-README.txt), NOTICES.txt
# and LICENSES/ (what it is built from, licence texts) and SHA256SUMS.txt. No Android or Sailfish image is in the kit.
#
#   sh kit/make-os-tiles-kit.sh LINUX_BIN NANOAPPS_PACKAGES_DIR TINYTALK2_BIN OUT_DIR
set -eu
[ $# = 4 ] || { sed -n '3,14p' "$0"; exit 2; }
BIN=$1
PKG=$2
TT=$3
OUT=$4
KITSRC=$(cd "$(dirname "$0")" && pwd)
[ -f "$BIN" ] || { echo "no $BIN"; exit 1; }
[ -f "$TT" ] || { echo "no $TT (tools/tinytalk2.py fetch, then convert)"; exit 1; }
head -c 4 "$TT" | grep -q TTK2 || { echo "$TT is not a TTK2 file"; exit 1; }
for a in android firefoxos sailfish chat linux; do
	[ -f "$PKG/$a.zip" ] || { echo "no $PKG/$a.zip (./start package $a in NanoApps)"; exit 1; }
done
# ios.zip is optional and left out of the public download: the tiles do not
# need the iOS app, and a person's own (nfzerox's, newer than this branch)
# must stay as it is. With ios.zip the kit carries it for an iPod whose iOS
# app still has the old Linux row of the first kits.
APPS="android firefoxos sailfish chat linux"; NAMES="Android FirefoxOS Sailfish Chat Linux"
[ -f "$PKG/ios.zip" ] && { APPS="ios $APPS"; NAMES="iOS $NAMES"; }
[ ! -e "$OUT" ] || { echo "$OUT exists; pick a new folder"; exit 1; }
mkdir -p "$OUT/iPod/iOS" "$OUT/iPod/Apps/Data/TinyTalk"
cp "$BIN" "$OUT/iPod/iOS/linux.bin"
cp "$TT" "$OUT/iPod/Apps/Data/TinyTalk/TINYTALK2.BIN"
cp "$KITSRC/tinytalk2-README.txt" "$OUT/iPod/Apps/Data/TinyTalk/README.txt"
for a in $APPS; do
	unzip -q "$PKG/$a.zip" -d "$OUT/iPod/Apps"
done
mv "$OUT/iPod/Apps/Firefox OS.nanoapp" "$OUT/iPod/Apps/FirefoxOS.nanoapp"
for n in $NAMES; do
	[ -f "$OUT/iPod/Apps/$n.nanoapp/app.hbapp" ] || { echo "the packages have no $n.nanoapp/app.hbapp"; exit 1; }
done
cp "$KITSRC/copy-os-tiles.sh" "$KITSRC/eject-ipod.sh" "$OUT/"
mkdir -p "$OUT/mac" && cp "$KITSRC/../tools/nano-usb-log.sh" "$KITSRC/../tools/nano-shot.sh" "$OUT/mac/"
cp "$KITSRC/os-tiles-README.txt" "$OUT/README.txt"
# what linux.bin and the apps are built from, and the licence texts
cp "$KITSRC/os-tiles-NOTICES.txt" "$OUT/NOTICES.txt"
mkdir -p "$OUT/LICENSES" && cp "$KITSRC/os-tiles-LICENSES/"* "$OUT/LICENSES/"
( cd "$OUT" && find iPod -type f ! -name '.*' | LC_ALL=C sort | while read -r f; do
	echo "$(shasum -a 256 "$f" | cut -d' ' -f1)  $f"; done ) > "$OUT/SHA256SUMS.txt"
( cd "$OUT" && shasum -a 256 copy-os-tiles.sh eject-ipod.sh README.txt NOTICES.txt LICENSES/* mac/nano-usb-log.sh mac/nano-shot.sh >> SHA256SUMS.txt )
echo "kit: $OUT"
cat "$OUT/SHA256SUMS.txt"
