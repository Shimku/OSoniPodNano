webOS 1.4.5 on the iPod nano 7G (experimental)

Palm's own webOS, as it shipped on the Pixi Plus in 2010: LunaSysMgr (the
card view, launcher, lock screen and status bar), its apps and services.
It is not a look-alike: these are Palm's programs, running on the iPod
under the Linux tile's kernel. It has its own Home tile (webOS), and the
Linux tile's shell starts it too ("webos").

On a real iPod: kit-20 (webos-3) about 5 minutes to the first screen,
drawn with faults (trails, cut menus, late digits, flicker); kit-22
(webos-4) 6 min 20 s, the trails gone, but the launcher showed no apps and
things were drawn line by line. webos-5 fixes that (half-drawn frames were
shown: see the end) and starts webOS with the CPU at 684 MHz, as Android
and Sailfish (it ran at 342 MHz). In the emulator (NanoEmu, 64 MB like the
iPod): the dock, the launcher with its apps, Memos, the card view, Phone
and the lock screen work.

webos-7 since webos-5: the same files; it goes with os-tiles-22's
linux.bin (the copy checks for it).

Everything here runs the same on a Mac and on Linux (POSIX sh and
python3; the commands below with "sh").


WHAT IS IN THIS KIT

- mac/make-webos-image.sh, mac/mkwebos.py: make the image on this
  computer (a Mac or Linux; the folder is called mac for the earlier kits)
  from Palm's webOS Doctor for the Pixi Plus, downloaded from the Internet
  Archive (about 216 MB) and checked by its SHA-256. Palm's software is not
  in this kit; it is only downloaded on this computer, for your own iPod.
- mac/make-webos-image.sh also makes Palm's wallpaper 320 x 576 (it is
  320 x 480, the Pre's screen, and ended above the dock with a black band
  below it): images/iPod/webOS/wallpaper.png, used in its place in RAM.
- iPod/webOS/: our start script (webos.sh) and three small helpers: the
  touch screen and buttons for webOS (touchhid), and its screen drawn at
  3/4 size (fbshim.so, fbscale). Their source is in src/ (MIT).
- iPod/Apps/webOS.nanoapp: webOS's Home tile (NanoApps, MIT).
- copy-webos.sh: copies the image, the wallpaper, those files and the tile
  to the iPod (its webOS and Apps folders). Plain file copies; everything
  it replaces is saved first.

It needs the OS tiles kit named in tiles-NAME.txt on the iPod (its
linux.bin has the System V IPC that webOS uses).


1. MAKE THE IMAGE (iPod not needed)

    sh mac/make-webos-image.sh              (ends with WEBOS_IMAGE_OK)

It uses the mksquashfs that android-images' --tools made (in the
android-images folder next to this one), Homebrew's, or Linux's
(squashfs-tools 4.6 or later, Ubuntu 24.04 and later). One line it prints,
"Empty tar filename after skipping leading /, ./, or ../, ignoring", is
expected (the archive's top folder). It ends with a line saying whether the
image is "the same file as the tested build".


2. COPY (iPod in Disk Mode)

If you use nano7kit, back up first (./start nabase backup).

    sh copy-webos.sh --check
    sh copy-webos.sh                        (ends with WEBOS_COPY_OK)

then eject the iPod: sh eject-ipod.sh (a Mac or Linux), or Finder, or
your file manager. copy-webos.sh finds the
iPod where nano7kit's backup found it, else under /Volumes, /media,
/run/media or /mnt; IPOD_VOLUME=/path/to/it sh copy-webos.sh names it.

To take it off again:

    sh copy-webos.sh --undo


USING IT

Tap the webOS tile on the iPod's Home Screen. "Starting webOS" shows at
the bottom until webOS draws (the Palm logo first, then the dock). Or open
the Linux tile and type

    webos

(the Linux shell stops drawing and webOS takes the screen). Nothing is written to the iPod: webOS's own changes
stay in RAM and are gone when the iPod restarts.

The buttons:
- Home (short): the card view (the Pixi's centre of the gesture area)
- Play/Pause: Back
- Power: screen off and on; on the lock screen drag the lock up
- Volume: volume
- Hold Home 2 seconds: back to the iPod (it restarts)

The screen stays on 10 minutes without a touch.

The time: webOS shows the iPod's clock in the time zone named in the
iPod's iOS/timezone (one line, for example Europe/London; the OS tiles
kit writes it from this computer's zone, and you can edit it). With no
such file, or a zone webOS does not know, it shows UTC. (Up to webos-4 it
showed US Pacific time.)

The dock: Phone (it works, offline), Clock, Calculator, Help; the arrow at
its right end opens the launcher: Screen & Lock, Date & Time, Sounds &
Ringtones, Device Info, Regional Settings. Palm's other apps (Contacts,
Email, Calendar, Messaging, Memos, Tasks, Photos, the browser and more)
are hidden: they need webOS's Java services (they do not fit in the
iPod's memory), a network, a camera or a phone line, and on the iPod they
loaded for ever.


KNOWN PROBLEMS

- Slow: the first screen takes minutes, apps tens of seconds.
- No phone, network, sound or accounts; the Phone app says it is offline.
- Date & Time lets you pick another zone, but webOS forgets it when the
  iPod restarts: change iOS/timezone instead.
- No keyboard: webOS 1.4 had the Pixi's own keys, and has no keyboard on
  the screen (Phone's dial pad works).
- One app at a time ("Sorry, Too Many Cards" when memory runs out: close a
  card in the card view by flicking it up).
- The Pixi's swipe gestures (except Back) have no button; the launcher is
  the arrow at the right end of the dock.


HOW ITS FRAMES REACH THE SCREEN (webos-4, webos-5)

webOS draws each frame into the one of its two screens not shown, shows
it (a "pan"), and has the Pixi's data mover (a DMA engine, /dev/msm_adm)
copy the changed part onto the other, so both hold the frame and only
what changes is drawn the next time. The iPod has no such engine: up to
webos-3 the copies never happened (trails, missed frames); webos-4's
fbshim.so does them. But LunaSysMgr opens the screen a second time, and
up to webos-4 that closed webOS's own handle on it, so its pans failed
and the iPod kept showing one of the two screens, every other frame the
one webOS was still drawing: on the iPod, where drawing is slow, the
launcher looked empty with grey lines and things were drawn line by
line. In webos-5 every opening is the same screen: each frame is shown
whole, when it is finished, and fbscale is woken by it (it no longer
compares the whole screen 40 times a second).

WHY IT CRAWLED AFTER THE FIRST APP (webos-5)

The Pixi has a light under its gesture area, driven by an LED chip. As
soon as an app got the focus, webOS asked that chip whether its light
show was finished, again and again until it was. The iPod has no such
chip, so the answer never came and the asking took nearly all of the
CPU. fbshim.so now answers "finished" for it.
