Firefox OS 1.0 on the iPod nano 7G (experimental)

Mozilla's Firefox OS as it was in February 2013: its engine (b2g, Gecko
18) and its apps (Gaia), on Gonk, the Android layer Firefox OS ran on,
here your Android 4.0 image's. Its own tile starts it (Firefox OS, a
flame, from the OS tiles kit, os-tiles-22 on). What you get: Firefox
OS's lock screen and home screen, and Browser, Gallery, Settings,
Calendar, Clock and Music.

firefoxos-3 since firefoxos-2: the same image (step 1 makes the same
file, and the copy finds it already there: "same"). Only this README and
the copy step's words changed: Firefox OS has its own tile now (os-tiles-22),
and the Android tile no longer lists it.

firefoxos-2 since firefoxos-1 (the first iPod test, 14 Dec):
- Settings opens faster and lists only what works on the iPod. Every
  app carried Mozilla's 17 languages in its pages (Settings: 668 KB,
  read each time it opens); now English only (3.3 MB of pages down to
  0.4 MB). The radio, SIM and network pages are not listed.
- Power locks (the screen stays on); hold Power for Firefox OS's power
  menu: Silent mode, or Restart (back to the iPod).
- Play plays or pauses the song in Music, locked or not. With Music not
  open, Play opens it.
- Named Firefox OS, as Mozilla's builds for phones were (the nightly
  called itself Boot2Gecko and "B2G OS"). Settings, Device information:
  Firefox OS 1.0.0.0-prerelease on an iPod nano (7th generation), with no
  phone number or software update rows.
- No Everything.me page left of the home screen (it searched the web).
- No signal, data or Wi-Fi icons in the status bar and notification
  shade, and no "Searching..." on the lock screen.
- Wi-Fi and GPS start switched off (the iPod has neither).
- Firefox OS no longer tries to reach a phone radio every second (the
  "I/Gonk: Cannot open socket for RIL!" lines): it reaches a stand-in
  once and waits there. Nothing changes on the screen.
- With os-tiles-21's linux.bin the status lines say "Firefox OS", not
  "Android 4.0.4".
- Step 1 takes the android-images kit with the highest number (it took
  android-images-8 over -16), reuses firefoxos-1's Mozilla downloads, and
  compares the files inside the image with the tested build's, not only
  the whole file.
In the emulator, with this kit's linux.bin (the OS tiles kit's): the lock
screen about 25 s after the tile, then the home screen, the apps open,
Gallery shows a picture from the iPod's "Firefox OS" folder and Music
plays a song from it.

Everything here runs the same on a Mac and on Linux (POSIX sh and
python3; the commands below with "sh").


WHAT IS IN THIS KIT

- mac/make-firefoxos-image.sh, mac/fxbuild.sh: make the image on this
  computer (step 1). No Mozilla or Android file is in this kit:
  Mozilla's engine and apps are downloaded from Mozilla's archive (about
  100 MB; taken from firefoxos-1's folder instead if it is next to this
  one) and checked by their SHA-256; Gonk is your Android 4.0 image from
  the android-images kit.
- mac/prebuilt/: our five small programs for the iPod, built from src/
  (the GPU library for Gecko, stand-ins for Android's permission
  service, memory card daemon and phone radio, and the Play button's
  relay).
- copy-firefoxos.sh: copies the image to the iPod. Plain file copies;
  everything it replaces is saved first.
- SOURCES.txt, LICENSES/, src/: where everything comes from, the licence
  texts, our sources.

This kit needs two others:
- the OS tiles kit named in tiles-NAME.txt, copied to the iPod first
  (its linux.bin starts Firefox OS; this kit has no linux.bin);
- the android-images kit's folder next to this one (android-images-18;
  with several, the highest number), with its images made (its step 2):
  step 1 takes its images/iPod/Android/android-4.0.sqfs. Android 4.0 itself does not
  need to be on the iPod.


STEP 1: MAKE THE IMAGE (iPod not needed)

    sh mac/make-firefoxos-image.sh --build-tools   (once; ends with FXOS_TOOLS_OK)
    sh mac/make-firefoxos-image.sh                 (ends with FXOS_IMAGE_OK)

--build-tools makes unsquashfs and mksquashfs 4.6.1 in tools/ (the same
sources as the android-images kit's, taken from it if it has them). The
last lines say whether the image has the same files as the tested build
("packed differently ... fine" means the same files in another order).


STEP 2: COPY (iPod in Disk Mode)

If you use nano7kit, back up first (./start nabase backup).

    sh copy-firefoxos.sh --check
    sh copy-firefoxos.sh               (ends with FXOS_COPY_OK)

then eject the iPod: sh eject-ipod.sh, or Finder, or your file manager.

To take it off again:

    sh copy-firefoxos.sh --undo

Pictures and songs (optional): a folder named "Firefox OS" at the top of
the iPod's disk is Firefox OS's memory card, read only. Gallery shows the
.jpg pictures in it and Music plays its songs (tested: .m4a, .wav).


USING IT

Tap the Firefox OS tile on the iPod's Home Screen (with an older OS tiles
kit than os-tiles-22: the Android tile, then Firefox OS in its list). The
status lines say how far it is.

- The lock screen: drag the bar at the bottom up, then tap the open
  padlock on the right.
- The home screen: the dock has Browser, Gallery, Settings and Calendar;
  swipe left for Clock and Music.
- Home: back to the home screen. Hold Home 2 seconds: back to the iPod
  (it restarts).
- Volume + and -: the sound.
- Power: locks (drag up to unlock). Hold Power: the power menu, with
  Silent mode and Restart (back to the iPod).
- Play: plays or pauses the song in Music (also while locked). With
  Music not open, Play opens it; tap an album to start.
- Firefox OS has no Back or Menu button: the apps have their own on the
  screen.
- One app at a time: an app you leave is closed (64 MB), so it starts
  again when you open it.
- The screen does not go to sleep.
- Hold Home 1 second: Firefox OS's app switcher, empty (apps close when
  left).
- Settings: sound, display, notifications, date and time, language,
  keyboard, the lock code, app permissions, device information, battery
  and storage. No radio pages (the iPod has no Wi-Fi, mobile data,
  Bluetooth or GPS).

GPU (optional): with the android-images kit's GPU switch on
(sh android-gpu.sh on, in that kit), Firefox OS puts its screen together
on the iPod's GPU; the status lines say "GPU: Firefox OS draws with the
GPU". Off, it draws on the CPU.

Nothing is written to the iPod: what you do lives in memory and is gone
when the iPod restarts. No network (the iPod has none): Browser opens
but loads nothing.


IF IT STOPS

The lines at the bottom of the screen say how far it got. With the OS
tiles kit's USB log (an empty file usblog in the iPod's iOS folder; start
Firefox OS, then plug the dock cable in):

    sh ~/nano7-tests/os-tiles-22/mac/nano-usb-log.sh

Its lines start "android-stage1:" (the start), "nano7 status:" (memory,
and "top: b2g" for Firefox OS's share of the CPU) and Gecko's own
messages (I/Gecko, E/GeckoConsole). Delete iOS/usblog when you're done.


KNOWN PROBLEMS

- No phone, messages, camera, FM radio or marketplace: the iPod has none
  of them, and the apps are left out to fit in 64 MB.
- Firefox OS 1.0 was made for 320 x 480 phones: it is drawn at 0.75
  scale on the iPod's 240 x 432 screen, so text is small.
