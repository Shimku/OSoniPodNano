OSoniPodNano: the tiles (os-tiles-22)
=====================================

Five NanoApps apps for the iPod's Home Screen (Android, Firefox OS,
Sailfish, Chat and Linux) and iOS/linux.bin, the Linux they start. Chat's model, TinyTalk 2,
is in iPod/Apps/Data/TinyTalk/ with its licence (CC BY-NC-SA 4.0).

Copy this folder first, with all five tiles or only the ones you want,
then the Android, Firefox OS, Sailfish and webOS images (their own
folders, their own READMEs) if you picked those tiles. Everything here works the same from a
Mac or a Linux computer.

os-tiles-22 since os-tiles-21: Firefox OS has its own tile (a flame), and
the Android tile lists only Android. Firefox OS's image stays where the
Firefox OS kit put it, Android/android-firefoxos.sqfs: it is Gonk, Android
4.0's lower half, with Mozilla's system on it, so it starts the way
Android does. iOS/linux.bin, Sailfish, Chat and Linux are the same files
as before.


INSTALL (iPod in Disk Mode)

  If you use nano7kit, back up first: in your nano7kit folder,
  ./start nabase backup (it ends with NABASE_BACKUP_OK).

    sh ~/nano7-tests/os-tiles-22/copy-os-tiles.sh --check
    sh ~/nano7-tests/os-tiles-22/copy-os-tiles.sh      (ends with OSTILES22_COPY_OK)
    sh ~/nano7-tests/os-tiles-22/eject-ipod.sh        (or Finder, or your file manager)

That copies all five tiles. To pick, name the ones you want:

    sh ~/nano7-tests/os-tiles-22/copy-os-tiles.sh --only android,chat

The tiles are android, firefoxos, sailfish, chat and linux. iOS/linux.bin always
comes along, as every tile starts it, and Chat's model (19 MB) comes only
with chat. Run it again later with others to add them; what it copied
before stays as it is.

--check only looks (--check --only chat looks at Chat's files only).
The copy checks every file against SHA256SUMS.txt, saves each file it
replaces in ~/nano7-tests/ipod-originals/os-tiles-22/ and reads every
copy back. Your iOS app, if you have one, is left as it is.

It also writes iOS/timezone, one line with your computer's time zone (for
example Europe/London), if the iPod has none yet: Android, Sailfish and
webOS show the time in it (the iPod's own clock is UTC). To change it,
edit that file; to pick one when copying, IPOD_TIMEZONE=Asia/Tokyo sh
copy-os-tiles.sh. Without the file they show UTC.

To take it off again:

    sh ~/nano7-tests/os-tiles-22/copy-os-tiles.sh --undo   (ends with OSTILES22_UNDO_OK)

That puts back exactly the files that were there before, after one copy
or several.


USING IT

  Android    lists the Android images in the iPod's Android folder; tap one.
  Firefox OS starts Android/android-firefoxos.sqfs (the Firefox OS kit's).
  Sailfish   starts Sailfish/sailfish.sqfs. Home (a short press) shows the
             home screen; Power turns the screen off and on again to the
             lock screen (swipe it up to unlock); the screen also goes
             off after a minute without a touch (Settings, Display).
             With Jolla's ambience in the Sailfish folder (the Sailfish
             kit makes it on your computer), its wallpaper and colours.
  Chat       type on the keyboard and press enter. "new chat" starts over,
             "tiny model" switches to the small built-in model, "talk
             model" switches back.
  Linux      a BusyBox shell. The iPod's files are in /mnt/ipod
             (read-only); llm starts Chat. mbxtest draws one frame with
             the iPod's GPU (an orange triangle on dark blue, 4 seconds);
             mbxtest fps draws 60 and says how many it drew a second.
             With the webOS kit on the iPod, webos starts webOS.
  webOS      (from the webOS kit, which adds this tile) webOS 1.4.5; this
             kit's linux.bin starts it straight from the tile.

Hold Home for 2 seconds to go back to the iPod. In Chat and Linux the red
back key does the same. Nothing is written to the iPod while any of them
runs, except Android's own data file once you turn saving on (the saving
kit, android-save).


APPS YOU LEAVE

The iPod has 57 MB of memory, so apps you have left are closed rather
than kept in the background, each system its own way:

  Sailfish      one app at a time: opening an app closes the one opened
                before it (its card goes from the home screen). An app you
                leave keeps its card until you open another. A line
                export NANO_APPS=2 in Sailfish/sfreal.conf keeps the one
                before too.
  Android 4.4   an app closes as soon as you leave it, after Android has
                had it save its state, which it gets back when it opens again.
  Android 4.0, 4.2, 1.6-2.3  the app you just left stays (until you open
                another), older ones close once Android has saved their
                state. (4.x: Settings, Developer options, Background
                process limit changes this until the next start.)
  webOS         as on the Pixi: cards stay open until memory runs low,
                then webOS says "Too many cards".

Apps keep what they save (a game's progress, a note) while that system
runs. Every start begins afresh, as nothing is written to the iPod, unless
you turn saving on for Android (the saving kit, android-save): then
Android 1.6 to 4.4 keep their settings and apps' data from one start to
the next.


IF IT FREEZES

Wait 30 seconds. If yellow and white lines starting with "STOPPED:" appear
at the bottom, the kernel hit a problem: take a photo, and the iPod
restarts by itself 10 seconds later. If nothing appears and holding Home
does nothing, hold Sleep/Wake and Home until the screen goes off.


USB LOG (Chat and Linux only)

An empty file named usblog in the iPod's iOS folder turns on a log over
the dock cable. Start the tile, then plug the cable in. On the computer:

    sh ~/nano7-tests/os-tiles-22/mac/nano-usb-log.sh    (saves to ~/nano7-tests/usb-logs/)
    sh ~/nano7-tests/os-tiles-22/mac/nano-shot.sh       (a screenshot, as a PNG)

Android froze with the USB log on, so Android and Sailfish ignore the
file. Delete it when you're done. (On Linux the port is /dev/ttyACM0;
you may need to be in the dialout group.)
