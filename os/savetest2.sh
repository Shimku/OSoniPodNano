# SPDX-License-Identifier: MIT
# The saving test's second step (save-test-2; /etc/savetest2.sh in the
# kernel iOS/savetest.bin made with TILE_ARGS="nano7.savetest=2", run by
# the Linux shell's hello). The first time the Save Test tile is opened, the
# save driver changes one file on the iPod, iOS/savetest2.img, to the
# contents of iOS/savetest2-new.bin (both put there by the kit, the same
# size), reads it back through the driver and says so. After a restart,
# opening the tile again reads the file through the iPod's own map of its
# flash (the one the iOS app makes from the iPod's translation layer when
# the tile starts): if the iPod's software took on the new pages, the file
# now holds the new contents. On the Mac, copy-save-test-2.sh --verify then
# checks the same file in Disk Mode and every other file against how they
# were before.
#
# Nothing else is written: the driver only writes into the free blocks the
# iOS app granted, and only the blocks of the one file nanosave registered.
I=/mnt/ipod/iOS/savetest2.img
N=/mnt/ipod/iOS/savetest2-new.bin
say() { echo "Save test 2: $*"; echo "savetest2: $*" > /dev/kmsg; }
h16() { sha256sum | cut -c1-16; }
if [ ! -f "$I" ] || [ ! -f "$N" ]; then
    say "the kit's files are not on the iPod (copy-save-test-2.sh)"
elif [ "$(wc -c < "$I")" != "$(wc -c < "$N")" ]; then
    say "the two test files differ in size: nothing written"
elif [ "$(h16 < "$I")" = "$(h16 < "$N")" ]; then
    say "PASSED: after the restart the iPod's flash holds the new file"
    say "next: Disk Mode, then copy-save-test-2.sh --verify"
elif [ -f /tmp/savetest2.done ]; then
    say "written already in this start; restart (hold Home 2 s) first"
elif ! dmesg | grep -q 'write pool: [0-9]* free superblocks'; then
    why=$(dmesg | grep -o 'no write pool in the map\|write pool damaged\|saving off: [a-z0-9 ]*' | head -n 1)
    say "no write pool: nothing written${why:+ ($why)}"
else
    out=$(nanosave "$I" 2>&1)
    if ! echo "$out" | grep -q NANOSAVE_OK; then
        say "nanosave refused the file: nothing written"
        echo "$out" | head -n 3 | while read -r l; do say "  $l"; done
    elif ! dd if="$N" of=/dev/nandsave bs=65536 conv=fsync,notrunc 2>/tmp/savetest2.err; then
        say "FAILED: the write failed: $(head -n 1 /tmp/savetest2.err)"
    else
        sync
        echo 3 > /proc/sys/vm/drop_caches
        n=$(wc -c < "$N")
        if [ "$(dd if=/dev/nandsave bs=65536 2>/dev/null | head -c "$n" | h16)" = "$(h16 < "$N")" ]; then
            touch /tmp/savetest2.done
            say "written and read back ($n bytes)"
            say "$(cat /sys/block/nandsave/save_stats 2>/dev/null | cut -d' ' -f1-12)"
            say "next: hold Home 2 s, then open Save Test again"
        else
            say "FAILED: what was written reads back differently"
        fi
    fi
fi
