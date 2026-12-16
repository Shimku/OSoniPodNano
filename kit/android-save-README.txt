OSoniPodNano: saving for Android (android-save-4)
=================================================

android-save-4 since android-save-3: the same files; it goes with
os-tiles-22's linux.bin and Android tile (the copy checks for them; the
Android tile changed in os-tiles-22: it no longer lists Firefox OS).

Optional. Android keeps what it saves from one start to the next: its
settings, the apps' data (a game's progress, an alarm), and its own
first-start work, so every start after the first is quicker. Android 1.6
to 4.4 (5.0 always starts afresh). Off unless you copy this.

What it puts on the iPod:
  iOS/save-tiles            "on": the switch
  Android/data-REL.img      one 64 MB file for each Android release on the
                            iPod (1.6 to 4.4): Android's /data lives there

The Linux that saves and the Android tile that lets it come with the tiles
kit (os-tiles-22, named in tiles-NAME.txt): copy that first. Without
iOS/save-tiles, or without a data file, Android starts as before, with its
data in memory only.

How it writes: the same way the iPod's own software saves, into flash space
the Android tile finds free when it starts (the "write pool"), and only into
the blocks of the data files. Nothing else on the iPod changes.


INSTALL (iPod in Disk Mode)

  If you use nano7kit, back up first: in your nano7kit folder,
  ./start nabase backup (it ends with NABASE_BACKUP_OK).

    sh ~/nano7-tests/android-save-4/copy-android-save.sh --check
    sh ~/nano7-tests/android-save-4/copy-android-save.sh       (ends with ANDROIDSAVE_COPY_OK)
    sh ~/nano7-tests/android-save-4/eject-ipod.sh              (or Finder, or your file manager)

That makes a data file for every Android image on the iPod (1.6 to 4.4).
To pick:

    sh ~/nano7-tests/android-save-4/copy-android-save.sh --only 2.3,4.4

A data file already on the iPod is never replaced. An empty file
Android/data-reset starts Android's data afresh at the next start (each
new data-reset file once).

To take it off again:

    sh ~/nano7-tests/android-save-4/copy-android-save.sh --undo  (ends with ANDROIDSAVE_UNDO_OK)

That takes off iOS/save-tiles and the data files, after copying the data
files to your computer (in ~/nano7-tests/ipod-originals/android-save/).


USING IT

Start Android from its tile as before. The first start fills the data file
from the image (slower, once); after that Android starts where it left off.
Hold Home 2 s to leave Android as before: what changed is written to the
iPod first (at most 3 seconds more).

Android's time zone still comes from iOS/timezone at every start, so a
zone picked in Settings goes back to that file's at the next start.
