OSoniPodNano: Sailfish OS (sfos-real-extra-21)
==============================================

sfos-real-extra-21 since sfos-real-extra-18: the same image, wallpaper
and scripts; it goes with os-tiles-22's linux.bin (the copy checks for
it).

Builds Jolla's Sailfish OS 1.1.6.27 (2015) on your computer (a Mac or
Linux) and copies it to the iPod, where the Sailfish tile starts it:
Jolla's home screen and apps such as Calculator, Clock, Notes and
Settings, with one of Jolla's ambiences as its wallpaper and colours
(Origami, the Jolla Tablet's swan, unless you pick another: THE
WALLPAPER below). Copy the OS tiles kit named in tiles-NAME.txt first.

It is short of memory. With the GPU switched on (sfos-gpu.sh on, below)
it reaches the home screen in about a minute and a half on the iPod, and
Calculator, Clock and Settings open; without it, about 7 minutes and
every swipe takes a while to draw.

Why 1.1.6.27: later releases were built for NEON, which the nano's CPU
doesn't have, and stop at the first program. 1.1.6.27 and older were
built without it. Two open libraries, zlib and libpng, are rebuilt here
without NEON (src/).

Jolla's software is not in this folder. Much of it is closed (Silica, the
home screen, Settings, the ambience pictures), so make-sfos-real-image.sh
downloads the packages from Jolla's public repository on your computer,
checks each one against mac/rpms.lock (the ambience package against
mac/mkambience.py), and builds the image there, for your own iPod. This
folder only holds our scripts and small open parts, with their source in
src/. The scripts need only sh, python3 and curl (and mksquashfs for the
image).


1. TOOLS (once)

    cd ~/nano7-tests/sfos-real-extra-21
    sh mac/make-sfos-real-image.sh --tools         (ends with SFOS_REAL_TOOLS_OK)

It uses the mksquashfs that the android-images kit's --build-tools made
(android-images-18's, or an earlier one's next to this one), or run
sh mac/make-sfos-real-image.sh --build-tools, or install squashfs-tools 4.6
or later (Homebrew: brew install squashfs; Linux: your package manager).


2. IMAGE

    sh mac/make-sfos-real-image.sh

About 118 MB of downloads the first time (packages an earlier
sfos-real-extra folder next to this one downloaded are used again); the
image is about 180 MB. It also makes the wallpaper (ambience.png and
ambience.txt). It ends with SFOS_REAL_IMAGE_OK and says whether each file
is the same as the tested build.


3. COPY (iPod in Disk Mode)

  If you use nano7kit, back up first (./start nabase backup).

    sh copy-sfos-real.sh --check
    sh copy-sfos-real.sh                           (ends with SFOS_REAL_COPY_OK)
or, only the wallpaper (THE WALLPAPER below):
    sh copy-sfos-real.sh --ambience                (ends with SFOS_REAL_COPY_OK)
then eject: sh eject-ipod.sh (a Mac or Linux), or Finder, or your file
manager.

The scripts find the iPod where a Mac or Linux puts disks (/Volumes,
/media, /run/media); IPOD_VOLUME=/path/to/the/iPod names it by hand.
Whatever they replace on the iPod is saved on the computer first. To take
it off again:

    sh copy-sfos-real.sh --undo


USING IT

Leave an app with Home (a short press), or as on Jolla's phones with a
swipe in from the side edge: its card stays on the home screen. A glow
along the top or bottom of a page means it has a menu there: pull the page
down (or up) to open it. Hold Home for 2 seconds to go back to the iPod.
One app at a time: opening an app closes the one opened before it.

Sailfish starts at its lock screen: swipe it up to unlock. Power turns
the screen off and locks; Power (or Home) shows the lock screen again.
Once Sailfish is up the screen also goes off by itself: after a minute
without a touch (Settings, Display: 15 seconds to 10 minutes, and the
brightness), or 30 seconds at the lock screen. Sailfish has no sound on the iPod, so the volume keys and
Play do nothing.

The clock shows the time zone in the iPod's iOS/timezone file (one line,
for example Europe/London; the OS tiles kit's copy script writes it from
your computer's zone, and you can edit it); without it, UTC.

Settings shows what works on the iPod: Display, Shortcuts and About
device. The rest (network, location, sound, battery, clock, SIM, USB,
installing software, reset, language) is hidden.

The GPU (experimental): with an empty file named gpu in the iPod's
Sailfish folder, Sailfish draws on the iPod's GPU instead of the CPU
(sfgl, in the os-tiles linux.bin): the home screen, the app grid, the
cards and the apps' own windows. If the GPU does not work, Sailfish
starts again by itself without it. In Disk Mode:

    sh sfos-gpu.sh on       (ends with SFOS_GPU_ON)
    sh sfos-gpu.sh off      (ends with SFOS_GPU_OFF: back to the CPU)


THE WALLPAPER

One of Jolla's ambiences: a picture and the colours Sailfish's text and
highlights take from it. Sailfish 1.1 on the iPod has no Ambience page of
its own (it would need more memory than there is), so you pick it on your
computer and copy it in Disk Mode:

    sh mac/make-sfos-real-image.sh --ambience NAME   (ends with SFOS_REAL_AMBIENCE_OK)
    sh copy-sfos-real.sh --ambience                  (ends with SFOS_REAL_COPY_OK)
    sh eject-ipod.sh

NAME: origami (the default: the Jolla Tablet's paper swan), salamander
(the same swan in red), silent (a jetty at dusk), sailing (a sailing boat)
- the Jolla Tablet's - flow (a city at night) and sailfish3 (northern
lights) - Sailfish OS 3's - or redtrain (the Jolla phone's own default, a
toy train lying on its side). Each is a 1-4 MB download from Jolla's
repository the first time. The lock screen shows the top of the picture,
home its middle, the app grid its bottom.


KNOWN PROBLEMS

- Slow, with long waits while it swaps.
- App cards on the home screen have a black background.
- Without the wallpaper files on the iPod: a plain blue wallpaper.
- No network, phone, sound or notifications.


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
