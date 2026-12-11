# Sailfish OS 1.1.6.27 (Jolla's own userland) on the iPod nano 7G

Jolla's own Sailfish OS programs on the nano: lipstick with the Jolla home,
Silica and Jolla Settings. (`../sailfish/` is an earlier try with the open
Nemo stack.) It runs on the iPod; the numbers here were measured in NanoEmu.

## Why this release (measured)
The nano's CPU has VFPv3-D16 and no NEON. Scan of Jolla's armv7hl RPMs
(readelf build attributes, Tag_Advanced_SIMD_arch / Tag_FP_arch):

| Release | RPM optflags (meego-rpm-config) | glibc, Silica, lipstick | Result |
|---|---|---|---|
| 1.0.0.5 to 1.1.6.27 | -mfpu=vfpv3-d16 -mno-thumb | VFPv3-D16, no SIMD | usable |
| 1.1.7.28, 1.1.9.30 | -mfpu=neon | NEON | not usable |
| 2.0.0.10 to 4.x | -mfpu=neon -mthumb | NEON (closed parts too) | ld.so SIGILL (4.6, 5.0) |

In the 1.1.6.27 closure (347 packages + mce-tools), 104 of 1713 ARM ELF files
are NEON tagged: Qt5Gui (chooses NEON at run time from hwcaps), zlib
(zlib.spec adds -mfpu=neon: real SIGILL at libz+0x1db4 in jolla-settings),
libpng (--enable-arm-neon), libjpeg-turbo, pulseaudio, libav, theora.
zlib and libpng are rebuilt without NEON from Jolla's source RPMs
(BUILD-open-libs.txt); the rest are not used by the home screen or Settings.
Kernel NEON trap emulation was not needed for this route (not measured).

## What it takes to run (each found in NanoEmu)
- `rootfs/init`: system bus, Jolla's mce, session bus, mesa egl_gallium
  softpipe on fbdev with Qt eglfs, dconf keys, lipstick.
- D-Bus policy for root (`org.nemomobile.compositor`), else lipstick never draws.
- `/run/systemd/boot-status/init-done` before lipstick (Jolla home's spinner).
- udevd once (trigger, settle, exit): Qt 5.2 eglfs finds input via udev tags.
- `touchfix.c` (LD_PRELOAD): Jolla's Qt reads touch via mtdev, which needs
  multi-touch axes; the nano is single-touch. Also limits malloc to one arena.
- dconf `/desktop/jolla/components/screen_rotation_angle` 0: else Silica makes
  a 432x240 (landscape) home window.
- `QT_NO_JOURNALD_LOG=1`: Jolla's Qt logs to journald.
- The wallpaper: one of Jolla's ambiences when the iPod has it (origami,
  the Jolla Tablet's, by default; salamander, silent, sailing, flow,
  sailfish3 from Sailfish OS 3.4.0.24's packages; redtrain from 1.1.6.27's
  `jolla-preload-ambiences`). `mkambience.py` (stdlib only, its own
  baseline JPEG decoder with fixed cosines, `python3 -I`) makes it on the
  user's computer: the picture made as wide as the panel (the home screen
  moves its wallpaper by offsets meant for that, and Jolla's picture set
  directly left it black), 576 to 711 high (Silica's app background shows
  the lower three quarters; 240 x 711 is the phone's 540 x 1600; the
  tablet's 2048 x 2048 squares lose their sides), and its colours. The
  same file on any computer (PNG stored without compression). Stage 1 binds
  `Sailfish/ambience.png` and `ambience.txt` from the iPod; without them,
  our own plain wallpaper.
- dsme with only `state.so` (and `dbusproxy.so`, which it needs): mce asks
  it for the system state. Without it mce stayed in its start-up state:
  it turned the screen off but never on again, and never locked.
- The screen going off: the linux.bin's backlight device
  (`/sys/class/backlight/nano7-backlight`, buttons.c, the PMU registers
  the iOS port uses), turned on by Sailfish's init once mce is up. mce switches it off on Power
  and after a minute without a touch (once the home screen is up), and
  Settings' brightness slider drives it. Before, mce had nothing to switch
  off and the panel looked frozen, so it never blanked.
- `nano-homekey` (`homekey.c`): a short Home shows the home screen
  (`NanoHomeKey.qml`, the compositor's `goToHome` over D-Bus) or turns the
  screen on. Jolla's phones have no Home key.
- Settings for an iPod (the init, sed on Jolla's files in the RAM layer):
  hidden what the iPod has not got or what cannot work (network,
  location, sound, battery readout, clock service, SIM, USB modes,
  installing software, pages that restart); About shows Apple, iPod nano (7th generation), 1.1.6.27.
- The time zone: the iPod's `iOS/timezone` (one IANA name; the OS tiles
  kit's copy script writes it from the computer's zone), passed on by
  stage 1; a zone Sailfish's zoneinfo has becomes `TZ`, `/etc/localtime`
  and `/etc/timezone` before anything starts (timed is not run), anything
  else UTC. The image's own `/etc/localtime` is US Eastern.
- Since kit-23 stage 1 copies the init, nano-homekey, NanoHomeKey.qml and
  `nano-sections.json` from the linux.bin over the image's own, so an image
  made by an earlier kit gets them without being made again.
- `rootfs/usr/bin/invoker` + an app starter FIFO in init: the real invoker
  needs applauncherd; apps started directly from lipstick ended at once.
- Clients use `EGL_SOFTWARE=1` (mesa's wayland shm path): the fbdev compositor
  has no EGL_WL_bind_wayland_display.
- Compressed swap: zstd, 80 MB (stage 1 sets it for Sailfish).
- Theme pictures at 0.45 of their size (`mksfreal.py`): Silica scales its
  sizes by `theme_pixel_ratio`, but its picture loader only has the phone's
  z1.0 set, so icons drawn at their own size were twice too big and ran into
  each other in Settings and Calculator.
- Settings' section headings (`nano-sections.json`): Look and feel and
  Info, whose own files (sounds, battery) are hidden.
  (Before kit-23: Connectivity and Sync and backup, which came from
  packages this release doesn't have and showed as `!!connectivity`.)

## Build
`mksfreal.py CACHE OUT.sqfs` downloads the packages in `rpms.lock` from
releases.jolla.com (SHA-256 checked), and adds `sfreal-nano.tar.xz`
(made by `../kit/make-sfos-real-extra.sh` from `rootfs/`, touchfix and the
rebuilt libraries). Jolla's packages are never committed or put in a kit.
Same inputs give the same image (SHA-256 measured twice).

## Results
See `../kit/sfos-real-README.txt`.
