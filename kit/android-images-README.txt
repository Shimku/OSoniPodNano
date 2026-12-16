OSoniPodNano: Android images (android-images-18)
===============================================

Builds Android 1.6, 2.2, 2.3, 4.0, 4.2.2, 4.4 and 5.0 on your computer (a
Mac or Linux) and copies them to the iPod's Android folder, where the
Android tile lists them. Copy os-tiles-22 first.

android-images-18 since android-images-16: the same scripts and images,
for os-tiles-22 (16 named os-tiles-19 and said so). With an earlier
android-images kit's images already made next to this folder, nothing
needs making again: the copy step and android-gpu.sh use those.

No Google file is in this folder. make-android-images.sh downloads each
system image from dl.google.com, checks it against the SHA-1 Google
publishes, and turns it into one read-only image per version. Zips you
already have are used if their SHA-1 matches: it looks in ~/nano7-tests,
~/Downloads and ~/Desktop, or set ANDROID_DL_FROM=/folder/with/zips.


1. TOOLS (once)

    cd ~/nano7-tests/android-images-18
    sh mac/make-android-images.sh --tools          (ends with ANDROID_TOOLS_OK)

If it says something is missing or too old: sh mac/make-android-images.sh
--build-tools builds mksquashfs and debugfs here (it needs a C compiler,
make and zlib's headers; the scripts in mac/ run on Linux too). Or install
them: on a Mac with Homebrew, brew install squashfs e2fsprogs; on Linux,
your package manager's squashfs-tools (4.6 or later) and e2fsprogs. The
images come out the same file as the tested build with --build-tools (or
Homebrew's); another mksquashfs may pack them differently, which is fine
(it says so).


2. IMAGES

    sh mac/make-android-images.sh 1.6 2.2 2.3 4.0 4.2 4.4 5.0

Name fewer versions to build fewer; with none it builds 1.6, 2.2, 2.3 and
4.0. Android 5.0 is the slowest by far (about 9 minutes to its home
screen on the iPod, a minute or so to open an app) and short of memory;
its Browser does not open (it needs Android's WebView, left out for
memory). New in android-images-16: 5.0 no longer restarts itself while
it starts (no "Android is upgrading" box), gives apps time to start, and
has its own wallpaper (the Nexus phones' default from Android's open
source); 1.6 to 4.4 are the same files as android-images-15's, so only
5.0 needs building again. It ends with ANDROID_IMAGES_OK and says for
each image whether it is the same file as the tested build. It also downloads seven apps from
F-Droid, each checked against F-Droid's SHA-256: Frozen Bubble, OpenSudoku,
Blockinger (2.2 and up) and Hacker's Keyboard for the iPod, and Notepad,
Arity and Replica Island into more-apps/ in case you want them. Hacker's
Keyboard (no dictionary, so it costs little memory) is the keyboard of 4.2
and 4.4, which have none of their own; 2.2, 2.3 and 4.0 keep Android's,
and 5.0 leaves it out (memory).


3. COPY (iPod in Disk Mode)

  If you use nano7kit, back up first (./start nabase backup).

    sh copy-android-images.sh --check
    sh copy-android-images.sh                      (ends with ANDROID_IMAGES_COPY_OK)
    sh eject-ipod.sh                               (or Finder, or your file manager)

Each image it replaces is saved on your computer first, in
~/nano7-tests/ipod-originals/android-images-18/. Images it didn't build and
your own apps are left alone. To take it off again:

    sh copy-android-images.sh --undo


USING ANDROID

Play is Menu, Sleep/Wake is Back and Home is Home. Hold Home for 2 seconds
to go back to the iPod.

The GPU (experimental, Android 4.0 to 5.0): with an empty file named gpu
in the iPod's Android folder, Android puts its screen together on the
iPod's GPU instead of the CPU, which leaves the CPU more time for the
apps. Apps still draw themselves on the CPU, and the GPU's copies of the
windows take about 2 MB of memory, which 5.0 is short of: if 5.0 is
slower with it, switch it off. If the GPU fails, Android starts again by
itself once and draws without it until the iPod restarts. In Disk Mode:

    sh android-gpu.sh on       (ends with ANDROID_GPU_ON)
    sh android-gpu.sh off      (ends with ANDROID_GPU_OFF: back to the CPU)


YOUR OWN APPS

Every .apk in the iPod's Android/apps folder is installed at each start,
in every version it runs on. Delete the file and it's gone at the next
start. Old Android versions need old builds of apps (F-Droid's archive
keeps them). Each app adds a little to the start time.

Nothing an app saves lasts: Android runs in memory and writes nothing to
the iPod, so a game starts from the beginning every time, unless you turn
saving on (the saving kit, android-save: Android 1.6 to 4.4).

Android shows the time in the zone in iOS/timezone (the tiles kit's copy
writes your computer's).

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
  computer from the image's own apps. Apps that only started to sit in the
  background (the alarm setup, Music's media button receiver, widgets)
  stay off until you open them.
- Smoother in use: the images read flash in smaller pieces (4 KB
  read-ahead, 8 KB blocks) and fewer apps stay in the background (4.4:
  none; the others: the one you just left; with os-tiles-19's linux.bin and later),
  so less program code has to be read again while you use them.
- 4.x: no window animations (at the nano's frame rate they only stutter);
  Settings, Developer options puts them back until the next start.
- 4.4 leaves out location, telephony and apps the nano cannot use.
- 4.0, 4.2 and 4.4 don't flash red borders (they are developer builds).
- 4.4's image has no stagefright, so a small stand-in plays the "ready"
  click.
- 4.4: Play (Menu) opens no menus yet; KitKat's own apps have on-screen
  menu buttons.
