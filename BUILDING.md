# Building OSoniPodNano

You don't need to build anything to use OSoniPodNano, as the download in Releases has
everything. This is for changing it.

## What you need

- The Arm GNU toolchain (`arm-none-eabi-`, 14.2 tested), `make`, `curl`, `xz`, `bc`, `cpio` and
  `python3`.
- On a Mac (Apple silicon tested): `brew install make gnu-sed coreutils squashfs mtools`, with
  GNU make, sed and install first on your PATH
  (`/opt/homebrew/opt/{make,gnu-sed,coreutils}/libexec/gnubin`).
- For the tests: [NanoEmu](https://github.com/tenspav/NanoEmu) with the two fixes in `emu/`
  (see [emu/README.md](emu/README.md)). Build NanoEmu with the Mac's own sed, not GNU sed.

The Makefile downloads Linux 6.18.65, musl 1.2.5 and BusyBox 1.37.0 at fixed versions and checks
each against its SHA-256. `LINUX_DL=/folder` reuses tarballs you already have.

## Build

    make os-tiles SAVE=1 SFOS_SYSROOT=WORK/sysroot   # build/os/linux-os.bin, the kit's iOS/linux.bin
    make                   # build/linux-nano7.bin, the older full bundle with its own Linux home

`SAVE=1` adds Android's saving (ext4, `nand_save.c`). `SFOS_SYSROOT` is Jolla's glibc sysroot
from `python3 sailfish-real/openlibs.py WORK`: without it the build leaves out sfgl, Sailfish's
GPU library, and the result differs from the kit's linux.bin.

The Home Screen tiles (Android, Firefox OS, Sailfish, webOS, postmarketOS, TempleOS, Chat and
Linux) are apps for nfzerox's
[NanoApps](https://github.com/nfzerox/NanoApps). Everything they add to it is one patch in
[nanoapps/](nanoapps/).

## What's where

| Folder | |
|---|---|
| `kernel/arch/arm/mach-nano7/` | the drivers: screen, touch, buttons, sound, flash (read-only), USB, CPU clock, Bluetooth UART |
| `android/tile/init` | the first program Linux runs: reads which tile was tapped and starts that system |
| `android/rootfs/init` | starts Android or Sailfish from its image: read-only, a RAM overlay, compressed swap, the apps folder |
| `android/mkandroid.py`, `dexpatch.py` | build the Android images from Google's and patch a few framework methods |
| `sailfish-real/` | builds the Sailfish image from Jolla's packages, and Sailfish's own start script |
| `webos/` | builds the webOS image from Palm's webOS Doctor, and webOS's start script and screen helpers |
| `firefoxos/` | builds the Firefox OS image from Mozilla's 2013 builds on Android 4.0's lower half (Gonk), with its stand-in services and GPU library |
| `pmos/` | builds the postmarketOS image from postmarketOS's and Alpine's packages (`mkpmos.py`), with the iPod's files and the rebuilt buffyboard |
| `templeos/` | builds QEMU for the iPod (its screen, touch and keyboard in `templeos/qemu/`) and the TempleOS image, a PC saved at TempleOS's command line |
| `nanokern/` | a small kernel of our own (no Linux) that runs one Linux program, QEMU for Mac OS X: its RAM paged from the flash on demand and compressed, threads, signals, a checkpoint and resume (`nanokern/tests/` runs it in NanoEmu) |
| `macosx/` | builds QEMU's PowerPC Mac for the iPod and for your computer (`macosx/qemu/`: our patches and the Mac's way of using the iPod's screen), and makes Mac OS X 10.1 on your computer from the Internet Archive's copy (`make-macosx-image.py`, `macdrive.py`) |
| `nanoapps/` | the Home Screen tiles, as one patch for nfzerox's NanoApps |
| `sound/` | the sound card client Android's sound bridge plays through; the older bundle's music player |
| `bt/`, `sailfish/` | Bluetooth headphones and an earlier open-parts Sailfish, for the older full bundle only |
| `initramfs/` | Chat (`llm.c`), the on-screen keyboard terminal (`term.c`) and the older Linux home |
| `shim.S`, `pack_linux.py` | the start code and the bundle format the iPod's loader expects |
| `vendor/iOSOniPodNano/` | the touch transport and bundle tools from iOSOniPodNano, unchanged |
| `tests/` | NanoEmu tests and host tests |
| `kit/` | the kit builders and copy scripts |

## Tests

Most tests boot a bundle in NanoEmu and drive it with taps and key presses:

    python3 tests/linux_tile_emu.py build/os/linux-os.bin QEMU OUT
    python3 tests/chat_tile_emu.py build/os/linux-os.bin QEMU OUT TINYTALK2.BIN
    python3 tests/android_tile_emu.py 2.3 OUT QEMU --bundle build/os/linux-os.bin --imgs IMAGES
    python3 sailfish-real/tests/sfreal_tile_emu.py sailfish.sqfs build/os/linux-os.bin QEMU OUT
    python3 pmos/tests/pmos_emu.py build/os/linux-os.bin QEMU OUT pmos.sqfs
    python3 templeos/tests/templeos_emu.py build/os/linux-os.bin QEMU OUT templeos.sqfs templeos/templeos.sh
    python3 nanokern/tests/nk_emu.py MACOSX_BIN QEMU OUT 60 --add FILE=PATH ...
    python3 nanokern/tests/nk_osx.py MACOSX_BIN QEMU OUT "TAPS"

`QEMU` is NanoEmu's `qemu-system-arm`. With `QEMU_EXTRA="-icount shift=2"` NanoEmu runs at
roughly the iPod's speed. Android images come from `python3 android/mkandroid.py 2.3 IMAGES`.

The copy scripts have host tests that need no iPod (the last three run on a built kit):

    sh tests/os_tiles_copy_test.sh
    sh tests/android_images_copy_test.sh
    sh tests/android_save_copy_test.sh ANDROID_SAVE_KIT OS_TILES_KIT
    sh sailfish-real/tests/sfos_real_copy_test.sh SFOS_KIT OS_TILES_KIT/iPod/iOS/linux.bin
    sh webos/tests/webos_copy_test.sh WEBOS_KIT OS_TILES_KIT/iPod/iOS/linux.bin

Mac OS X, for a kit of your own with the Mac in it (it holds Apple's files, so it is for your own
iPod only): `sh macosx/build-qemu.sh OUT/qemu` (after `sh templeos/build-qemu.sh`, which builds the
iPod's libraries), `python3 macosx/make-macosx-image.py OUT/qemu/host/qemu-system-ppc OUT/qemu
MacOSPuma.img OUT/state`, `sh macosx/make-test-kit.sh OUT/macosx-test OUT/qemu OUT/state
MacOSPuma.img MACOSX_TILE`, then `NANOEMU=QEMU sh macosx/make-macosx-warm.sh OUT/macosx-test`
saves its warm-up in NanoEmu, so the iPod starts it in seconds.

## Kits

    sh kit/make-os-tiles-kit.sh build/os/linux-os.bin NANOAPPS_PACKAGES TINYTALK2.BIN OUT/os-tiles-22
    sh kit/make-android-images-kit.sh IMAGES OUT/os-tiles-22 OUT/android-images-18 [IMAGES_4.6.1]
    sh kit/make-sfos-real-extra.sh OUT/sfos-real-extra-21 BUILT IMAGE_SHA256 OUT/os-tiles-22
    sh kit/make-webos-kit.sh OUT/webos-7 BUILT WEBOS_TILE_ZIP IMAGE_SHA256 OUT/os-tiles-22
    sh kit/make-android-save-kit.sh OUT/os-tiles-22 OUT/android-save-4
    sh kit/make-pmos-kit.sh PMOS_TILE_ZIP OUT/os-tiles-22 OUT/pmos-4
    sh kit/make-templeos-kit.sh TEMPLEOS_TILE_ZIP templeos.sqfs OUT/os-tiles-22 OUT/templeos-5
    sh kit/make-firefoxos-kit.sh FIREFOXOS_PREBUILT OUT/os-tiles-22 OUT/firefoxos-3
    sh kit/make-macosx-kit.sh OUT/qemu MACOSX_TILE OUT/macosx-1
    sh kit/make-release.sh OUT OSoniPodNano-1.3 os-tiles-22 android-images-18 sfos-real-extra-21 webos-7 android-save-4 pmos-4 templeos-5 firefoxos-3 macosx-1

Each script prints its full usage when run without arguments.

## More

[docs/NOTES.md](docs/NOTES.md) goes into each driver, the start-up code, Chat, the tests and the
extras of the full bundle.
