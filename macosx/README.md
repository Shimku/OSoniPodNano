# Mac OS X 10.1

Mac OS X 10.1 (Puma, build 5G64) in QEMU's PowerPC Mac (mac99, a G4), on the iPod's own CPU,
under nanokern (`../nanokern`): OSoniPodNano's own small kernel, with no Linux under it.

## How it runs on the iPod

The Mac OS X tile starts `iOS/macosx.bin`, nanokern packed as the Linux tiles' bundle is. nanokern
reads `MacOSX/run.txt` and runs one Linux program, QEMU (`MacOSX/qemu-system-ppc`, static, musl):
its threads, futexes, signals, files on the iPod's FAT32 disk (read-only), and its memory. The Mac's
128 MB of RAM is `MacOSX/ram.img`, mapped into QEMU (a memory-backend-file): a page is read from the
flash only when the Mac touches it, and pages not in use are compressed (LZ4) in the iPod's 64 MB.
QEMU restores the Mac saved running at its desktop (`dev.state`, `-incoming`), so it's there in
seconds. Its disk is `cheetah.qcow2` (the Internet Archive's download, unchanged) under `disk.qcow2`
(our changes to it), opened with `snapshot=on`: every start is the same fresh Mac.

QEMU has our changes for a slow host (`qemu/qemu-9.2.4-ppc.patch`; `build-qemu.sh` lists them) and
the iPod's display (`qemu/nano-*`): the screen as a trackpad, the zoom, the on-screen keyboard, a
"getting ready" warm-up that opens each menu once, and the load readout. The Mac's clock runs six
times slower than real time (`NANO_TB_DILATE=6`): at real time its own timers took the whole CPU.

The iPod's CPU is a Cortex-A5 r0p0, with erratum 741950 (some NEON instructions after floating
point can deadlock it, with no workaround), so nothing here uses NEON: `nanokern/hwcap.h` tells
programs the CPU has none.

## Making Mac OS X (on your computer)

None of Apple's files are in this repo. The kit's `mac/make-macosx-image.sh` (this folder's
`make-macosx-image.sh`) makes Mac OS X from the Internet Archive's copy of a Mac's disk with 10.1
installed (`mac-ospuma`, `MacOSPuma.img`; its SHA-1 and SHA-256 in `puma.txt`):

1. `build-qemu.sh --host`: QEMU for this computer, from QEMU 9.2.4's source with our patches, and
   `qemu-img` and `qemu-io`.
2. `make-macosx-image.py`, with `macdrive.py` driving the Mac through QMP as a person would:
   - on the disk, before the Mac first starts (`qemu-io`, each word checked first): the pointer's
     code (IOHIDSystem's `relativePointerEvent`) sends each move on at once instead of holding it
     for the next screen refresh, and HIToolbox's menu fade, item blink and zoom outlines return
     at once;
   - single-user mode (a root shell at boot, read through the console's own font): eleven
     start-up services moved aside, the kext cache moved aside (so the kernel loads the patched
     pointer code from its file), the computer named "Mac OS X on iPod nano", the dead "Desktop
     (Mac OS 9)" alias gone, the mouse's acceleration and the Dock's animation off;
   - the Mac at 1080 x 600, its RAM in a file: the disk renamed, Energy Saver and the screen saver
     off, System Preferences opened and hidden, each menu and a Finder window opened once, then
     saved running (QMP `migrate` with `x-ignore-shared`: the RAM stays in `ram.img`);
   - in the saved RAM, the AppleCuda object, for `NANO_CUDA_RING` (QEMU paces the mouse and keys
     by its ring of 8).

## Files

| | |
|---|---|
| `build-qemu.sh` | QEMU 9.2.4's mac99 for the iPod and for this computer |
| `qemu/` | our patches over QEMU 9.2.4, the display, the profiler, the hot-function order |
| `make-macosx-image.sh` | the kit's builder: QEMU for this computer, the download, the set-up, the files for the iPod |
| `make-macosx-image.py`, `macdrive.py` | the set-up and save |
| `run.txt.in` | how nanokern starts QEMU on the iPod |
| `make-test-kit.sh` | a complete kit from a saved Mac, for NanoEmu and your own iPod (it holds Apple's files) |
| `make-macosx-warm.sh` | that kit's warm-up saved in NanoEmu (`nanokern checkpoint`), so the iPod starts in seconds |
| `tests/nanoprof.py` | the profiler's samples, named |
