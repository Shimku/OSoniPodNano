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
