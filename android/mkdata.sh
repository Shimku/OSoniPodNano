#!/bin/sh
# SPDX-License-Identifier: MIT
# Android's data file for saving (stage 1 mounts it as /data when the tile
# granted a write pool; see android/rootfs/init): an empty ext4 file system
# with a journal, SIZE MB (default 64), made on the Mac with e2fsprogs'
# mke2fs. The same bytes every time: fixed UUID, hash seed and time. Every
# release gets its own copy on the iPod (Android/data-REL.img); the first
# start fills it from the image.
#   sh android/mkdata.sh OUT.img [SIZE_MB]
set -eu
OUT=$1; MB=${2:-64}
M=$(command -v mke2fs || ls /opt/homebrew/opt/e2fsprogs/sbin/mke2fs /usr/local/opt/e2fsprogs/sbin/mke2fs 2>/dev/null | head -n 1)
[ -x "$M" ] || { echo "mkdata: no mke2fs (e2fsprogs)"; exit 1; }
rm -f "$OUT"
# a 4 MB journal (1024 blocks), 4 KB blocks (the save driver's unit),
# root owned by Android's system user (1000) like a phone's /data
E2FSPROGS_FAKE_TIME=1262304000 "$M" -q -F -t ext4 -b 4096 -L nano7data -J size=4 \
    -U 6e616e6f-3764-6174-6100-000000000001 -E hash_seed=6e616e6f-3764-6174-6100-000000000002,root_owner=1000:1000 \
    "$OUT" "${MB}M"
echo "mkdata: $OUT, $MB MB ext4, sha256 $(shasum -a 256 "$OUT" | cut -c1-16)"
