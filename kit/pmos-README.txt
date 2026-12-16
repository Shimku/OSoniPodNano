postmarketOS 26.12 on the iPod nano 7G (experimental)

postmarketOS, the Linux distribution for old phones (since 26.12 it calls
itself Nura), from its own packages and Alpine's, on the OS tiles kit's
Linux. It has its own Home tile (postmarketOS). What you get: its console
with buffyboard, postmarketOS's touch keyboard, and its base: OpenRC,
eudev, busybox, sudo, apk's records of every package; and fastfetch,
nano, htop.

pmos-2 since pmos-1 (the first iPod test, 14 Dec: it worked, but the
keyboard's letters were wider than its keys and hard to hit): the console
and the keyboard sideways (Home on the right), the keys twice as wide and
taller, their letters inside them (buffyboard rebuilt with a 16-pixel
font: postmarketOS's has only a 32-pixel one), postmarketOS's dark theme;
the console in an 8 x 9 font, so fastfetch's whole first screen fits
above the keys; Play is Enter, Volume + and - page up and down. In the
emulator: OpenRC about 20 s after the tile (40 s on the iPod in the
first test), 41 MB free, "uname" typed on the keys answers Linux.

pmos-3 since pmos-2: the same tile, and the same image but for Alpine's
release file (alpine-release 3.25.1; the servers have only that one now),
and step 1 compares the files inside the image with the tested build's,
not only the whole file.

pmos-4 since pmos-3: the same tile and packages; buffyboard was built
again so that it no longer carries the build computer's folder names in
its messages (the image's one changed file). It needs os-tiles-22's
linux.bin (the copy checks for it).

Everything here runs the same on a Mac and on Linux (POSIX sh and
python3; the commands below with "sh").


WHAT IS IN THIS KIT

- mac/make-pmos-image.sh, mac/mkpmos.py: make the image on this
  computer (step 1). No postmarketOS package is in this kit: they are
  downloaded from postmarketOS's and Alpine's servers (about 16 MB) and
  checked there, the package lists by their signatures (mac/keys/, the
  keys postmarketOS itself installs), every package against the list.
  mac/pmos.lock names the 141 packages of the tested build; the servers
  keep only each package's newest build, so a package updated since then
  comes in its newer version (step 1 says so).
- mac/rootfs/: the iPod's own files in the image (its start, the console
  turned, tty1 logged in, buffyboard's settings, the buttons), and
  usr/bin/buffyboard: postmarketOS's buffyboard 3.6.0 built again from
  its source with a 16-pixel font and a setting for the keyboard's
  height (src/buffyboard/; GPL-3.0, LICENSES/GPL-3.0.txt), in place of
  the package's.
- iPod/Apps/postmarketOS.nanoapp: the Home tile (NanoApps, MIT).
- copy-pmos.sh: copies these to the iPod. Plain file copies; everything
  it replaces is saved first.
- SOURCES.txt, LICENSES/, src/: where everything comes from, the licence
  texts, our changes.

The Linux that starts postmarketOS is the OS tiles kit's, named in
tiles-NAME.txt: copy that kit first. This kit has no linux.bin.


STEP 1: MAKE THE IMAGE (iPod not needed)

    sh mac/make-pmos-image.sh          (ends with PMOS_IMAGE_OK)

It needs mksquashfs 4.6 or later with lz4: android-images'
"sh mac/make-android-images.sh --build-tools" made one next to this kit,
and it is used if it is there. Its last lines say whether the image has
the same files as the tested build ("packed differently ... fine" means
the same files in another order; a package updated on the servers since
makes some files differ, and it is named above them).


STEP 2: COPY (iPod in Disk Mode)

If you use nano7kit, back up first (./start nabase backup).

    sh copy-pmos.sh --check
    sh copy-pmos.sh                    (ends with PMOS_COPY_OK)

then eject the iPod: sh eject-ipod.sh, or Finder, or your file manager.

To take it off again:

    sh copy-pmos.sh --undo


USING IT

Tap the postmarketOS tile on the iPod's Home Screen and hold the iPod on
its side, Home on the right. The status lines say how far it is; when the
console is up: fastfetch's lines, a prompt (ipod-nano:~$), and
buffyboard's keyboard along the bottom.

- Type on buffyboard's keys; the check mark is Enter, the arrow at the
  left is Shift, 123 the numbers and signs. The top row has Ctrl, Alt and
  the arrow keys.
- About 15 s after the console is up the status lines leave and the
  keyboard is drawn again, whole.
- Play/Pause: Enter. Volume + and -: page up and down (in less, htop,
  nano and man; the console itself keeps no lines above the screen, so
  for a long output: command | less).
- You are "user", logged in; sudo needs no password (sudo -i: root).
- Things to try: fastfetch, htop (q leaves), apk info | less, rc-status,
  cat /etc/os-release, nano.
- Hold Home 2 seconds: back to the iPod (it restarts).

Nothing is written to the iPod: what you do lives in memory and is gone
when the iPod restarts. No network (the iPod has none), no sound.


IF IT STOPS

The lines at the bottom of the screen say how far it got. With the OS
tiles kit's USB log (an empty file usblog in the iPod's iOS folder; start
the tile, then plug the dock cable in):

    sh ~/nano7-tests/os-tiles-22/mac/nano-usb-log.sh

Its lines start "pmos:" (the start, "look: console", "OpenRC default
runlevel reached at N s", the keyboard drawn again) and "nano7 status:".
Delete iOS/usblog when you're done.


KNOWN PROBLEMS

- The keys are small (under 3 mm tall): tap the middle of a key.
- apk audit lists /usr/bin/buffyboard as changed (it is our build).
- It is the console only. postmarketOS's phone interfaces (Sxmo, Phosh)
  are not in this kit.
- The welcome text says Nura: postmarketOS's new name since 26.12.
