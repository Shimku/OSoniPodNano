# Firefox OS (experiment)

Firefox OS 1.0 as Mozilla built it in February 2013: Gecko 18 (`b2g`) and
Gaia's apps on Gonk, the Android layer under Firefox OS. Gonk here is our
Android 4.0 image's, and its own Home tile (Firefox OS, in
`nanoapps/tiles.patch`) starts the image as the Android tile starts
Android: b2g runs in place of Android's zygote and SurfaceFlinger, with no
Java.

    sh firefoxos/fxbuild.sh ANDROID_4.0_SQFS ENGINE_TAR_GZ GAIA OUT.sqfs

- ENGINE_TAR_GZ: `b2g-18.0.en-US.eabi-arm.tar.gz` (Mozilla's 2013-02-21
  mozilla-b2g18_v1_0_0 nightly; ARMv7 without NEON, as the nano is);
- GAIA: Gaia 1.0's profile from the same day's desktop build,
  `b2g-18.0.multi.linux-x86_64.tar.bz2`;
- OUT.sqfs goes where the Android 4.0 image goes (`Android/android-4.0.sqfs`).

What fxbuild.sh changes for the nano (64 MB, a 240 x 432 screen, no phone):

- the apps kept: home screen, Settings, Browser, Gallery, Music, Clock,
  Calendar (and the system app, keyboard, wallpapers); the home screen's
  first layout with only those;
- every app in b2g's own process, and an app closed once another one or
  the home screen takes its place;
- Gaia laid out at 320 x 576 (`layout.css.devPixelsPerPx` 0.75), as on the
  phones of 2013;
- the screen's sleep and wake files b2g reads, Android's permission service
  (`nano-permission.c`) and volume daemon (`nano-vold.c`), which nothing else
  provides here, and the phone radio's socket (`nano-ril.c`: Gecko tried it
  every second without one);
- Wi-Fi and GPS switched off in the first settings (no such hardware);
  Settings lists none of the radio, SIM or network pages, and the status
  bar, notification shade and lock screen show no signal, data or Wi-Fi;
- English only: every Gaia page carried its 17 languages inline (Settings
  668 KB, parsed at each start; all pages 3.3 MB, now 0.4 MB);
- named Firefox OS (the engine's `os_name` in omni.ja, Gaia's
  `brandShortName`), as Mozilla's builds for phones were; the model is the
  iPod;
- Power: Gecko 18 drops the iPod's Power key while the key layout calls it
  Back (Android's mapping, from stage 1), so `b2g.sh` makes it POWER: a
  press locks (the screen stays on), a hold opens the power menu (Silent
  mode, Restart; no Power off: this kernel cannot turn the iPod off);
- Play: Gecko 18 knows no play key and drops it whatever the key layout
  says, so `nano-keys.c` passes it on from a uinput device as Menu, which
  Gecko sends to the system app as `menu-button-press` (Gaia 1.0 has no
  other use for it). The system app's `js/nano_play.js` then has Music play
  or pause (through the setting `nano.play-button`, which Music's own
  `js/nano_play.js` watches), or opens Music when it is not open;
- no Everything.me page and no update checks (both need the network);
- the GPU, with the iPod's `Android/gpu` switch (`gpu/README.md`).

The memory card (`/sdcard`, where Gallery and Music look) is the iPod's
`Firefox OS` folder when there is one, read only; else an empty folder.

`FX_DEBUG=1` adds Marionette and `fxquery.sh` (runs JavaScript in b2g's shell
from the iPod's console) and logs where b2g crashed.

NanoEmu (12 Dec): lock screen, home screen, the seven apps; Gallery shows a
picture from the Firefox OS folder, Music plays a song from it.
NanoEmu (15 Dec): Play opens Music, then pauses and resumes its song, also
with the lock screen up.
