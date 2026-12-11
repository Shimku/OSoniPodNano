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

    make os-tiles SAVE=1   # build/os/linux-os.bin, the kit's iOS/linux.bin (with saving)
    make                   # build/linux-nano7.bin, the older full bundle with its own Linux home

The Home Screen tiles (Android, Sailfish, webOS, Chat and Linux) are apps for nfzerox's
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

`QEMU` is NanoEmu's `qemu-system-arm`. With `QEMU_EXTRA="-icount shift=2"` NanoEmu runs at
roughly the iPod's speed. Android images come from `python3 android/mkandroid.py 2.3 IMAGES`.

The copy scripts have host tests that need no iPod (the last three run on a built kit):

    sh tests/os_tiles_copy_test.sh
    sh tests/android_images_copy_test.sh
    sh tests/android_save_copy_test.sh ANDROID_SAVE_KIT OS_TILES_KIT
    sh sailfish-real/tests/sfos_real_copy_test.sh SFOS_KIT OS_TILES_KIT/iPod/iOS/linux.bin
    sh webos/tests/webos_copy_test.sh WEBOS_KIT OS_TILES_KIT/iPod/iOS/linux.bin

## Kits

    sh kit/make-os-tiles-kit.sh build/os/linux-os.bin NANOAPPS_PACKAGES TINYTALK2.BIN OUT/os-tiles-19
    sh kit/make-android-images-kit.sh IMAGES OUT/os-tiles-19 OUT/android-images-16 [IMAGES_4.6.1]
    sh kit/make-sfos-real-extra.sh OUT/sfos-real-extra-18 BUILT IMAGE_SHA256 OUT/os-tiles-19
    sh kit/make-webos-kit.sh OUT/webos-5 BUILT WEBOS_TILE_ZIP IMAGE_SHA256 OUT/os-tiles-19
    sh kit/make-android-save-kit.sh OUT/os-tiles-19 OUT/android-save-2
    sh kit/make-release.sh OUT OSoniPodNano-1.1 os-tiles-19 android-images-16 sfos-real-extra-18 webos-5 android-save-2

Each script prints its full usage when run without arguments.

## More

[docs/NOTES.md](docs/NOTES.md) goes into each driver, the start-up code, Chat, the tests and the
extras of the full bundle.
