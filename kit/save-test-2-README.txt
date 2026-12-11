Saving test, second step (save-test-2)
======================================

The first step (save-test-1) showed the save driver can write to the
iPod's flash and read it back. This step changes one real file on the
iPod, a test file of its own, and checks that the iPod's own software
still has the change after a restart. Nothing else is written.

What it puts on the iPod (six files):
- Apps/SaveTest.nanoapp: the "Save Test" Home tile (the same as in
  save-test-1): the Linux tile with its own kernel and a "write pool",
  the list of flash blocks the iPod's own software is not using.
- iOS/savetest.bin: the Linux tile's kernel with the save driver, set to
  run this step.
- iOS/savetest2.img and iOS/savetest2-new.bin: two test files of 1 MB.

What to do:
1. Disk Mode, then (after ./start nabase backup in nano7kit)
     sh copy-save-test-2.sh --check
     sh copy-save-test-2.sh            (ends with SAVETEST2_COPY_OK)
   It also records every file on the iPod, for step 4.
2. Eject, open the Save Test tile. The hello's last lines say
     Save test 2: written and read back (1048576 bytes)
   The save driver has changed iOS/savetest2.img to the contents of
   iOS/savetest2-new.bin. (Or: "no write pool", "nanosave refused the
   file": then nothing was written.)
3. Hold Home 2 s (the iPod restarts), then open Save Test again:
     Save test 2: PASSED: after the restart the iPod's flash holds the new file
4. Disk Mode, then
     sh copy-save-test-2.sh --verify   (SAVETEST2_VERIFY_PASSED)
   It reads the test file as the iPod's own software shows it, and every
   other file, against the list from step 1.
5. Take it off again:
     sh copy-save-test-2.sh --undo

The save driver writes only into the blocks of the write pool, and only
blocks of the one file nanosave registered (iOS/savetest2.img): it
refuses a pool block that holds data of your files, and a file whose
blocks it cannot pin down.

Licences: LICENSES/ (the kernel is GPL-2.0, the tile and the scripts
MIT). Source: github.com/Shimku/OSoniPodNano (branch saving) and
github.com/Shimku/NanoApps (branch claude/save-test).
