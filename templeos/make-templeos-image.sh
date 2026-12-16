#!/bin/sh
# SPDX-License-Identifier: MIT
# TempleOS's image for the iPod (TempleOS/templeos.sqfs), read-only, read
# by templeos.sh: QEMU for the iPod and its firmware (templeos/build-qemu.sh),
# the machine's options (machine.txt), TempleOS 5.03's CD, unchanged, and the
# machine saved at TempleOS's command line (templeos/mkstate.sh).
#   sh templeos/make-templeos-image.sh QEMU_OUT STATE TEMPLEOS_ISO OUT.sqfs
# TempleOS is in the public domain; QEMU (GPL-2.0) and SeaBIOS (LGPL-3.0)
# are as their sources say (the kit's LICENSES and SOURCES).
set -eu
[ $# = 4 ] || { sed -n '3,9p' "$0"; exit 2; }
H=$(cd "$(dirname "$0")" && pwd)
Q=$1; STATE=$2; ISO=$3; OUT=$4
ISO_SHA=5d0fc944e5d89c155c0fc17c148646715bc1db6fa5750c0b913772cfec19ba26
[ "$(shasum -a 256 "$ISO" | cut -d' ' -f1)" = $ISO_SHA ] || { echo "STOPPED: $ISO is not TempleOS 5.03's CD (templeos.org/Downloads/TempleOS.ISO)"; exit 1; }
T=$(mktemp -d "${TMPDIR:-/tmp}/tosimg.XXXXXX")
trap 'rm -rf "$T"' EXIT
mkdir "$T/r"
cp "$Q/qemu-system-x86_64" "$T/r/" && chmod 755 "$T/r/qemu-system-x86_64"
for f in bios-256k.bin vgabios-stdvga.bin kvmvapic.bin; do cp "$Q/$f" "$T/r/"; done
cp "$H/machine.txt" "$STATE" "$T/r/"
[ "$(basename "$STATE")" = state.bin ] || mv "$T/r/$(basename "$STATE")" "$T/r/state.bin"
cp "$ISO" "$T/r/TempleOS.ISO"
{
	echo "TempleOS 5.03 (CD $(echo $ISO_SHA | cut -c1-16)), QEMU 9.2.4"
	echo "qemu $(shasum -a 256 "$T/r/qemu-system-x86_64" | cut -c1-16), state $(shasum -a 256 "$T/r/state.bin" | cut -c1-16)"
} > "$T/r/version.txt"
rm -f "$OUT"
mksquashfs "$T/r" "$OUT" -comp lz4 -Xhc -b 65536 -noappend -no-xattrs -all-root \
	-all-time 1262304000 -mkfs-time 1262304000 -no-progress -quiet
echo "make-templeos-image: $OUT ($(wc -c < "$OUT" | tr -d ' ') bytes)"
cat "$T/r/version.txt"
