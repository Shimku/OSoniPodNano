OSoniPodNano: the tiles (os-tiles-13)
=====================================

Four NanoApps apps for the iPod's Home Screen (Android, Sailfish, Chat and
Linux) and iOS/linux.bin, the Linux they start. Chat's model, TinyTalk 2,
is in iPod/Apps/Data/TinyTalk/ with its licence (CC BY-NC-SA 4.0).

Copy this folder first, with all four tiles or only the ones you want,
then the Android and Sailfish images (their own folders, their own
READMEs) if you picked those tiles.


INSTALL (iPod in Disk Mode)

  If you use nano7kit, back up first: in your nano7kit folder,
  ./start nabase backup (it ends with NABASE_BACKUP_OK).

    sh ~/nano7-tests/os-tiles-13/copy-os-tiles.sh --check
    sh ~/nano7-tests/os-tiles-13/copy-os-tiles.sh      (ends with OSTILES13_COPY_OK)
    diskutil eject /Volumes/IPOD

That copies all four tiles. To pick, name the ones you want:

    sh ~/nano7-tests/os-tiles-13/copy-os-tiles.sh --only android,chat

The tiles are android, sailfish, chat and linux. iOS/linux.bin always
comes along, as every tile starts it, and Chat's model (19 MB) comes only
with chat. Run it again later with others to add them; what it copied
before stays as it is.

--check only looks (--check --only chat looks at Chat's files only).
The copy checks every file against SHA256SUMS.txt, saves each file it
replaces in ~/nano7-tests/ipod-originals/os-tiles-13/ and reads every
copy back. Your iOS app, if you have one, is left as it is.

To take it off again:

    sh ~/nano7-tests/os-tiles-13/copy-os-tiles.sh --undo   (ends with OSTILES13_UNDO_OK)

That puts back exactly the files that were there before, after one copy
or several.


USING IT

  Android    lists the images in the iPod's Android folder; tap one.
  Sailfish   starts Sailfish/sailfish.sqfs.
  Chat       type on the keyboard and press enter. "new chat" starts over,
             "tiny model" switches to the small built-in model, "talk
             model" switches back.
  Linux      a BusyBox shell. The iPod's files are in /mnt/ipod
             (read-only); llm starts Chat.

Hold Home for 2 seconds to go back to the iPod. In Chat and Linux the red
back key does the same. Nothing is written to the iPod while any of them
runs.


IF IT FREEZES

Wait 30 seconds. If yellow and white lines starting with "STOPPED:" appear
at the bottom, the kernel hit a problem: take a photo, and the iPod
restarts by itself 10 seconds later. If nothing appears and holding Home
does nothing, hold Sleep/Wake and Home until the screen goes off.


USB LOG (Chat and Linux only)

An empty file named usblog in the iPod's iOS folder turns on a log over
the dock cable. Start the tile, then plug the cable in. On the Mac:

    sh ~/nano7-tests/os-tiles-13/mac/nano-usb-log.sh    (saves to ~/nano7-tests/usb-logs/)
    sh ~/nano7-tests/os-tiles-13/mac/nano-shot.sh       (a screenshot, as a PNG)

Android froze with the USB log on, so Android and Sailfish ignore the
file. Delete it when you're done.
