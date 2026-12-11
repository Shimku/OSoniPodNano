Saving test kit (save-test-1)
=============================

The first step towards saving on the iPod: the save driver writes to the
iPod's flash once, as a test, and takes it all back. Nothing is saved
yet, and no file on the iPod changes.

What it puts on the iPod (four new files; nothing of yours is replaced):
- Apps/SaveTest.nanoapp: a "Save Test" Home tile. It is the Linux tile
  with two differences: it starts iOS/savetest.bin instead of linux.bin,
  and it hands Linux a "write pool", the list of free flash blocks the
  iPod's own software is not using (the same list the iOS app makes when
  "Save Changes to iPod" is on).
- iOS/savetest.bin: the Linux tile's kernel with the save driver, set to
  run only its self-test.

What opening the tile does, once each time:
1. The kernel checks the pool against its map of where your files live
   on the flash. If any granted block holds data of your files, it stops
   there ("saving off") and writes nothing.
2. It erases the first granted block (if the pool says it needs it),
   writes a test pattern into one 64 KB stripe, reads it back and
   compares it, then erases the block again. The iPod's own software
   never sees the test pattern.
3. The Linux shell comes up as usual, with the result in its hello:
     Save test: write pool: N free superblocks
     Save test: self-test PASSED: band B
   (FAILED, "saving off: ..." or "no write pool in the map" are the
   other answers.)

Copy (iPod in Disk Mode, after ./start nabase backup in nano7kit):
  sh copy-save-test.sh --check
  sh copy-save-test.sh
Take it off again (Disk Mode):
  sh copy-save-test.sh --undo

Licences: LICENSES/ (the kernel is GPL-2.0, the tile and the scripts
MIT). Source: github.com/Shimku/OSoniPodNano (branch saving) and
github.com/Shimku/NanoApps (branch claude/save-test).
