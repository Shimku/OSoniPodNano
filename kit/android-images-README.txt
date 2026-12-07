OSoniPodNano: Android images (android-images-10)
===============================================

Builds Android 1.6, 2.2, 2.3, 4.0, 4.2.2 and 4.4 on your Mac and copies them to
the iPod's Android folder, where the Android tile lists them. Copy
os-tiles-13 first.

No Google file is in this folder. make-android-images.sh downloads each
system image from dl.google.com, checks it against the SHA-1 Google
publishes, and turns it into one read-only image per version. Zips you
already have are used if their SHA-1 matches: it looks in ~/nano7-tests,
~/Downloads and ~/Desktop, or set ANDROID_DL_FROM=/folder/with/zips.


1. TOOLS (once)

    cd ~/nano7-tests/android-images-10
    sh mac/make-android-images.sh --tools          (ends with ANDROID_TOOLS_OK)

If it says something is missing: sh mac/make-android-images.sh
--build-tools builds mksquashfs and debugfs here, or with Homebrew,
brew install squashfs e2fsprogs. The two mksquashfs versions pack the same
files differently; both builds were tested.


2. IMAGES

    sh mac/make-android-images.sh 1.6 2.2 2.3 4.0 4.2 4.4

Name fewer versions to build fewer; with none it builds 1.6, 2.2, 2.3 and
4.0. It ends with ANDROID_IMAGES_OK and says for each image whether it is
the same file as the tested build. It also downloads six apps from
F-Droid, each checked against F-Droid's SHA-256: Frozen Bubble, OpenSudoku
and Blockinger (2.2 and up) for the iPod, and Notepad, Arity and Replica
Island into more-apps/ in case you want them.


3. COPY (iPod in Disk Mode)

  If you use nano7kit, back up first (./start nabase backup).

    sh copy-android-images.sh --check
    sh copy-android-images.sh                      (ends with ANDROID_IMAGES_COPY_OK)
    diskutil eject /Volumes/IPOD

Each image it replaces is saved on the Mac first, in
~/nano7-tests/ipod-originals/android-images-10/. Images it didn't build and
your own apps are left alone. To take it off again:

    sh copy-android-images.sh --undo


USING ANDROID

Play is Menu, Sleep/Wake is Back and Home is Home. Hold Home for 2 seconds
to go back to the iPod.


YOUR OWN APPS

Every .apk in the iPod's Android/apps folder is installed at each start,
in every version it runs on. Delete the file and it's gone at the next
start. Old Android versions need old builds of apps (F-Droid's archive
keeps them). Each app adds a little to the start time.

Nothing an app saves lasts: Android runs in memory and writes nothing to
the iPod, so a game starts from the beginning every time.

To hide a built-in app, put its name in a text file Android/hide.txt, one
name a line: Browser, Calculator, Clock, Keyboard and so on. Apps Android
needs to start (launcher, Settings, the providers) stay.


WHAT'S CHANGED FROM GOOGLE'S IMAGES

- Fewer built-in apps, so they fit in 62 MB: Browser, Calculator, Clock,
  Settings, Music, Dev Tools, Spare Parts (not 4.x), Gestures Builder
  (1.6) and the keyboard (not 4.2 or 4.4).
- The home screen has the image's own apps (and on 4.x a full dock), not
  Google's layout, which pointed at apps that aren't here.
- Home always works and there is no lock screen.
- The screen stays upright unless an app asks for landscape (the nano has
  no motion sensor).
- No "isn't responding" boxes: Android no longer stops or restarts apps
  for being slow, which on the iPod is all of them.
- Faster starts: on the iPod every start is a first start (nothing is
  saved), so Android re-checked every built-in app's signature each time.
  The image now brings Android's package list ready-made, made on your
  Mac from the image's own apps. Apps that only started to sit in the
  background (the alarm setup, Music's media button receiver, widgets)
  stay off until you open them.
- Smoother in use: the images read flash in smaller pieces (4 KB
  read-ahead, 8 KB blocks) and 4.x keeps at most two background apps, so
  less program code has to be read again while you use them.
- 4.x: no window animations (at the nano's frame rate they only stutter);
  Settings, Developer options puts them back until the next start.
- 4.4 leaves out location, telephony and apps the nano cannot use.
- 4.0, 4.2 and 4.4 don't flash red borders (they are developer builds).
- 4.4's image has no stagefright, so a small stand-in plays the "ready"
  click.
- 4.4: Play (Menu) opens no menus yet; KitKat's own apps have on-screen
  menu buttons.
