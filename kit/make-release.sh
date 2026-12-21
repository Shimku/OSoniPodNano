#!/bin/sh
# SPDX-License-Identifier: MIT
# The public download: the kit folders made by make-os-tiles-kit.sh,
# make-android-images-kit.sh, make-sfos-real-extra.sh, make-webos-kit.sh and
# make-android-save-kit.sh, make-pmos-kit.sh, make-templeos-kit.sh,
# make-firefoxos-kit.sh and make-macosx-kit.sh, complete (Chat's model included), plus
# START-HERE.txt (kit/RELEASE-START-HERE.txt).
#   sh kit/make-release.sh KITS_DIR NAME TILES ANDROID SFOS WEBOS SAVE PMOS TEMPLE FIREFOX MACOSX
set -eu
[ $# = 11 ] || { sed -n '3,8p' "$0"; exit 2; }
K=$(cd "$1" && pwd); NAME=$2; TILES=$3; AND=$4; SFOS=$5; WEBOS=$6; SAVE=$7; PMOS=$8; TEMPLE=$9; FIREFOX=${10}; MACOSX=${11}
ALL="$TILES $AND $SFOS $WEBOS $SAVE $PMOS $TEMPLE $FIREFOX $MACOSX"
HERE=$(cd "$(dirname "$0")" && pwd)
sha256() { if command -v sha256sum >/dev/null 2>&1; then sha256sum "$@"; else shasum -a 256 "$@"; fi; }
for d in $ALL; do
	[ -f "$K/$d/SHA256SUMS.txt" ] || { echo "no $K/$d/SHA256SUMS.txt"; exit 1; }
	(cd "$K/$d" && sha256 -c SHA256SUMS.txt >/dev/null) || { echo "$d: its files do not match its SHA256SUMS.txt"; exit 1; }
done
[ -f "$K/$TILES/iPod/Apps/Data/TinyTalk/TINYTALK2.BIN" ] || { echo "Chat's model is not in $TILES"; exit 1; }
[ ! -e "$K/$NAME.tar" ] || { echo "$K/$NAME.tar exists"; exit 1; }
sed -e "s/@NAME@/$NAME/g" -e "s/@TILES@/$TILES/g" -e "s/@ANDROID@/$AND/g" -e "s/@SFOS@/$SFOS/g" \
	-e "s/@WEBOS@/$WEBOS/g" -e "s/@SAVE@/$SAVE/g" -e "s/@PMOS@/$PMOS/g" -e "s/@TEMPLE@/$TEMPLE/g" \
	-e "s/@FIREFOX@/$FIREFOX/g" -e "s/@MACOSX@/$MACOSX/g" -e "s/@FOLDERS@/$ALL/g" "$HERE/RELEASE-START-HERE.txt" > "$K/START-HERE.txt"
if grep -n '@[A-Z]*@' "$K/START-HERE.txt" $(for d in $ALL; do echo "$K/$d/README.txt"; done); then
	echo "a placeholder left unfilled (above)"; exit 1
fi
# (/home/nemo and /home/user are Sailfish's and postmarketOS's own users
# inside their images, /Users/fbob Mac OS X's inside the Internet Archive's
# disk, not paths on a Mac)
if grep -rnE '/Users/|/workspace/|(^|[^A-Za-z0-9_])/home/|/private/tmp' "$K/START-HERE.txt" $(for d in $ALL; do echo "$K/$d"; done) \
	--include='*.txt' --include='*.sh' --include='*.py' | grep -v -e LICENSE -e '/home/nemo' -e '/home/user' -e '"/home/" +' -e '/Users/fbob'; then
	echo "a personal path in the kit"; exit 1
fi
# owner root in the tar, not the login name of the Mac that made it, and
# no extended attributes (a Mac tags files with its own, some from
# security software, which have no place in a public download)
if tar --version 2>/dev/null | grep -q bsdtar; then own="--uid 0 --gid 0 --uname root --gname root --no-xattrs --no-acls --no-fflags --no-mac-metadata"
else own="--owner=0 --group=0 --numeric-owner --no-xattrs --no-acls"; fi
(cd "$K" && COPYFILE_DISABLE=1 tar $own -cf "$NAME.tar" START-HERE.txt $ALL)
rm -f "$K/START-HERE.txt"
(cd "$K" && sha256 "$NAME.tar" > "$NAME.tar.sha256" && ls -l "$NAME.tar" && cat "$NAME.tar.sha256")
