# NanoEmu fixes

The tests run in [NanoEmu](https://github.com/tenspav/NanoEmu), the iPod
nano 7G emulator. `nanoemu-ipod-fixes.patch` makes it behave like the
real iPod in two places that hid real bugs (both found on a real iPod,
3 Dec 2026):

- The screen's window 0 is drawn by its per-pixel alpha (alpha 0x00 shows
  black on the iPod; the emulator drew it as if opaque).
- The Cortex-A5 refuses LDRD when the offset register is one of the two
  loaded registers (UNDEF); QEMU ran it. Android 1.6's Dalvik uses one.

Made against the NanoEmu copy in iOSOniPodNano. To use it:

    git clone https://github.com/tenspav/NanoEmu third_party/NanoEmu
    cd third_party/NanoEmu && git apply ../../emu/nanoemu-ipod-fixes.patch
    cd emulator && ./build.sh

or point `make` at another copy with `NANOEMU=...`.

## The iPod's pace (`nanoemu-nand-read-time.patch`)

NanoEmu reads the flash instantly, and its CPU runs as fast as the Mac
allows. On the iPod, Android 5.0 of android-images-15 took 25 minutes to
its home screen and showed "Android is upgrading" three times, while
NanoEmu had it faster than android-images-14 (10 Dec 2026). The patch
gives each page read the Linux flash driver issues a time of its own:
with `NANO7_NAND_READ_US=N` in the environment the status register stays
0 for N microseconds of the guest's time after the read is issued, so the
driver polls that long, as on the iPod (the chip, the bus and the driver's
copy of the page out of uncached memory). Unset, nothing changes.

    cd third_party/NanoEmu && git apply ../../emu/nanoemu-nand-read-time.patch

`tests/android_tile_emu.py --ipod-speed` uses it with `-icount
shift=3,sleep=off` (125 million instructions a second, the guest's clock
its own) and 1000 us a page. Against the iPod that is a little slow:
Android 2.3's home screen at 92 s (the iPod: about 70 s from the tap),
android-images-14's 5.0 at 974 s (about 13 minutes), android-images-15's at
1730 s with one restart by the system server's watchdog (25 minutes, the
box three times). At `-icount shift=2` with no read time the same images
took 23 s, 276 s and 212 s, and 15 never restarted.
