# TempleOS on the iPod nano 7G (experiment)

TempleOS 5.03, its CD unchanged, in QEMU 9.2.4's x86-64 PC on the iPod's
Linux, with the iPod's own display: TempleOS's screen at four zoom levels,
touch as its PS/2 mouse (a trackpad by default: TempleOS's targets are 8
pixels tall), and a PC keyboard on the screen that hides and comes back.
The TempleOS kit's README (kit/templeos-README.txt) says how to use it.

QEMU 9.2 is the last QEMU that runs 64-bit guests on 32-bit hosts, and
TempleOS is 64-bit only. TempleOS starts in 48 MB (not in 40) but runs out
there in ordinary use (its personal menu), so its PC has 96: the iPod has
57, the rest is compressed swap (templeos.sh).

## What is here

- `build-qemu.sh OUT_DIR`: QEMU for the iPod (static, musl, clang for ARM
  Linux) and the same QEMU for this computer, with `qemu/`: the iPod's
  display (`nano-display.c`, copied in as ui/nano.c), its screen, touch and
  keyboard (`nano-ui.c`, `nano-ui.h`, no QEMU in them, so they are tested
  on their own), the devices TempleOS needs (`nano.mak`) and the patch
  (`qemu-9.2.4-nano.patch`) that adds `-display nano` and has QEMU's VGA
  count TempleOS's frames (it chooses plane 1 once a frame), so a tap's
  click is held for two of them however slowly they come. The patch also
  includes `nano-pv.c` in the VGA (ports 0x5F0-0x5FF) and has three
  changes for TempleOS's speed under TCG on a 32-bit ARM, each found with a
  profile of the iPod's CPU in NanoEmu: picture writes that leave the
  translated code alone (`nano_ram_write_nocode`), a store next to code
  checked against the page's own code first (`tb-maint.c`), a TB run whole
  when the instruction count is due in it (`cpu-exec.c`), and the clock
  caught up tick by tick after the iPod's 10 ms wake-ups
  (`icount-common.c`). Every source is checked by SHA-256 (libffi, a git
  branch, is pinned to a commit).
- `machine.txt`: the PC, the same for saving and for the iPod: no ACPI and
  1 MB of VGA memory (so the saved memory blocks are the same size with the
  Mac's 16 KB pages and the iPod's 4 KB ones), and `-icount shift=auto`
  (TempleOS keeps time; mkstate.sh says why).
- `mkstate.sh`: TempleOS started from its CD in this computer's QEMU, its
  two questions answered, `nano-patch.hc` typed at its command line, saved
  there (`state.bin`). The iPod's QEMU loads it (`-incoming`) instead of
  TempleOS compiling itself as it starts.
- `nano-patch.hc`: what is typed. AutoComplete off; TempleOS's frame
  (`GrUpdateScrn`) with its text layer, graphics-layer merge and VGA copy
  done by QEMU's native code (`qemu/nano-pv.c`); the background's task
  list printed only when some of it shows; one terminal, the whole screen;
  flood fill with a list of rays that grows as needed (it took 29 MB each
  time, and sprites, the personal menu and most games stopped when there
  was none); 14 games compiled ahead in a task of their own, each started
  by its name (`FlapBat;`) or a tap in the start screen's list; a new
  terminal when the last one ends.
  The pixels are TempleOS's own (`NANO_PV=0` in QEMU's environment turns
  the native part off, for comparing).
- `make-templeos-image.sh`: the image, `TempleOS/templeos.sqfs` (QEMU, its
  firmware, the CD, the state, machine.txt).
- `templeos.sh`: the start script on the iPod (`TempleOS/templeos.sh`):
  zram, the CPU at 684 MHz, the image mounted, QEMU with `-display nano`,
  QEMU's sound to `/dev/dsp`, every step in the kernel log.

The TempleOS tile's start is in `android/tile/init` (the target
`templeos`), the Linux shell's `templeos` in `os/nano-shrc`, `/dev/dsp` in
`android/kernel/android.config`, and the Home tile in NanoApps
(`nanoapps/tiles.patch`: apps/templeos).

## Building

    make os-tiles                                   # linux.bin, build/sysroot, build/font8x8.h
    sh templeos/build-qemu.sh OUT                   # OUT/qemu-system-x86_64, firmware, OUT/host/
    sh templeos/mkstate.sh OUT TempleOS.ISO OUT/state.bin
    sh templeos/make-templeos-image.sh OUT OUT/state.bin TempleOS.ISO templeos.sqfs
    (NanoApps, with tiles.patch) ./start package templeos
    sh kit/make-templeos-kit.sh build/os/linux-os.bin NanoApps/build/packages/templeos.zip \
        templeos.sqfs OS_TILES_KIT_DIR KIT_DIR

TempleOS.ISO: https://templeos.org/Downloads/TempleOS.ISO (SHA-256
5d0fc944e5d89c155c0fc17c148646715bc1db6fa5750c0b913772cfec19ba26).

## Tests

- `tests/nano_ui_host_test.sh`: the screen, keyboard and mouse logic on
  this computer, with TempleOS's own pointer arithmetic (NANO_UI_HOST_OK).
- `tests/templeos_emu.py LINUX_BIN QEMU OUT templeos.sqfs templeos.sh`: the
  TempleOS tile in NanoEmu, used as a person would: it starts, "Dir;" typed
  six times on the keyboard, the view follows the typing, Beep plays for its 0.5 s,
  the zoom levels, the keyboard hidden and back, a tap on Help & Index.
