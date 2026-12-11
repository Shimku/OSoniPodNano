#!/bin/sh
# SPDX-License-Identifier: MIT
# The public download: the kit folders made by make-os-tiles-kit.sh,
# make-android-images-kit.sh, make-sfos-real-extra.sh, make-webos-kit.sh and
# make-android-save-kit.sh, complete (Chat's model included), plus
# START-HERE.txt (kit/RELEASE-START-HERE.txt).
#   sh kit/make-release.sh KITS_DIR NAME TILES ANDROID SFOS WEBOS SAVE
set -eu
[ $# = 7 ] || { sed -n '3,7p' "$0"; exit 2; }
K=$(cd "$1" && pwd); NAME=$2; TILES=$3; AND=$4; SFOS=$5; WEBOS=$6; SAVE=$7
HERE=$(cd "$(dirname "$0")" && pwd)
sha256() { if command -v sha256sum >/dev/null 2>&1; then sha256sum "$@"; else shasum -a 256 "$@"; fi; }
for d in "$TILES" "$AND" "$SFOS" "$WEBOS" "$SAVE"; do
	[ -f "$K/$d/SHA256SUMS.txt" ] || { echo "no $K/$d/SHA256SUMS.txt"; exit 1; }
	(cd "$K/$d" && sha256 -c SHA256SUMS.txt >/dev/null) || { echo "$d: its files do not match its SHA256SUMS.txt"; exit 1; }
done
[ -f "$K/$TILES/iPod/Apps/Data/TinyTalk/TINYTALK2.BIN" ] || { echo "Chat's model is not in $TILES"; exit 1; }
[ ! -e "$K/$NAME.tar" ] || { echo "$K/$NAME.tar exists"; exit 1; }
sed -e "s/@NAME@/$NAME/g" -e "s/@TILES@/$TILES/g" -e "s/@ANDROID@/$AND/g" -e "s/@SFOS@/$SFOS/g" \
	-e "s/@WEBOS@/$WEBOS/g" -e "s/@SAVE@/$SAVE/g" \
	-e "s/@FOLDERS@/$TILES $AND $SFOS $WEBOS $SAVE/g" "$HERE/RELEASE-START-HERE.txt" > "$K/START-HERE.txt"
if grep -n '@[A-Z]*@' "$K/START-HERE.txt" "$K/$TILES/README.txt" "$K/$AND/README.txt" "$K/$SFOS/README.txt" \
	"$K/$WEBOS/README.txt" "$K/$SAVE/README.txt"; then
	echo "a placeholder left unfilled (above)"; exit 1
fi
# (/home/nemo is Sailfish's own user inside its image, not a path on a Mac)
if grep -rnE '/Users/|/workspace/|(^|[^A-Za-z0-9_])/home/|/private/tmp' "$K/START-HERE.txt" "$K/$TILES" "$K/$AND" "$K/$SFOS" "$K/$WEBOS" "$K/$SAVE" \
	--include='*.txt' --include='*.sh' --include='*.py' | grep -v -e LICENSE -e '/home/nemo'; then
	echo "a personal path in the kit"; exit 1
fi
# owner root in the tar, not the login name of the Mac that made it, and
# no extended attributes (a Mac tags files with its own, some from
# security software, which have no place in a public download)
if tar --version 2>/dev/null | grep -q bsdtar; then own="--uid 0 --gid 0 --uname root --gname root --no-xattrs --no-acls --no-fflags --no-mac-metadata"
else own="--owner=0 --group=0 --numeric-owner --no-xattrs --no-acls"; fi
(cd "$K" && COPYFILE_DISABLE=1 tar $own -cf "$NAME.tar" START-HERE.txt "$TILES" "$AND" "$SFOS" "$WEBOS" "$SAVE")
rm -f "$K/START-HERE.txt"
(cd "$K" && sha256 "$NAME.tar" > "$NAME.tar.sha256" && ls -l "$NAME.tar" && cat "$NAME.tar.sha256")
