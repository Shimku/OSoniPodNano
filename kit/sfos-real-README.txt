OSoniPodNano: Sailfish OS (sfos-real-extra-13)
==============================================

Builds Jolla's Sailfish OS 1.1.6.27 (2015) on your Mac and copies it to
the iPod, where the Sailfish tile starts it: Jolla's home screen and apps
such as Calculator, Clock, Notes and Settings. Copy os-tiles-13 first.

It is slow and short of memory. On the iPod the home screen comes up and
Calculator and Settings open, but every swipe takes a while to draw, so it
can be hard to tell what a gesture did.

Why 1.1.6.27: later releases were built for NEON, which the nano's CPU
doesn't have, and stop at the first program. 1.1.6.27 and older were
built without it. Two open libraries, zlib and libpng, are rebuilt here
without NEON (src/).

Jolla's software is not in this folder. Much of it is closed (Silica, the
home screen, Settings), so make-sfos-real-image.sh downloads the packages
from Jolla's public repository on your Mac, checks each one against
mac/rpms.lock, and builds the image there, for your own iPod. This folder
only holds our scripts and small open parts, with their source in src/.


1. TOOLS (once)

    cd ~/nano7-tests/sfos-real-extra-13
    sh mac/make-sfos-real-image.sh --tools         (ends with SFOS_REAL_TOOLS_OK)

It uses the mksquashfs that android-images-10's --tools found or built, or
run sh mac/make-sfos-real-image.sh --build-tools, or with Homebrew,
brew install squashfs.


2. IMAGE

    sh mac/make-sfos-real-image.sh

About 114 MB of downloads the first time; the image is about 180 MB. It
ends with SFOS_REAL_IMAGE_OK and says whether the image is the same file
as the tested build.


3. COPY (iPod in Disk Mode)

  If you use nano7kit, back up first (./start nabase backup).

    sh copy-sfos-real.sh --check
    sh copy-sfos-real.sh                           (ends with SFOS_REAL_COPY_OK)
    diskutil eject /Volumes/IPOD

A Sailfish image already on the iPod is saved on the Mac first. To take
it off again:

    sh copy-sfos-real.sh --undo


USING IT

Jolla's phones had no Home key: swipe in from the side edge to leave an
app, and its card stays on the home screen. A glow along the top or bottom
of a page means it has a menu there: pull the page down (or up) to open
it. Hold Home for 2 seconds to go back to the iPod. Open one app at a time.


KNOWN PROBLEMS

- Slow, with long waits while it swaps.
- App cards on the home screen have a black background.
- No Jolla wallpaper (the ambience packages aren't in this release's
  repository), so it uses a plain one.
- No network, phone or notifications.


SETTINGS FOR TESTS

Optional files in the iPod's Sailfish folder:
- llvmpipe (empty): draw with llvmpipe instead of softpipe. The home
  screen starts sooner, but on the iPod apps then never opened.
- zram.txt: the compressed swap, for example "zstd 80" (the default) or
  "lz4 56".
- sfreal.conf: shell lines read first by Sailfish's start, for example
  export QSG_RENDER_LOOP=basic. faster-home-sfreal.conf in this folder is
  one to try: copied to the iPod as Sailfish/sfreal.conf it draws the home
  screen with llvmpipe and the apps with softpipe (smoother home screen,
  more memory; in older kits apps did not open with it on the iPod).
