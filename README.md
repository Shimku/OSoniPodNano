# OSoniPodNano

**Android, Sailfish OS, webOS, Linux and a chatbot on the iPod nano 7th generation.**

![Android on iPod nano 7](docs/banners/android-on-ipod-nano.png)

World's smallest Android device? It weighs 31 grams and has 64 MB of RAM
and a 240 x 432 screen. OSoniPodNano turns it into a tiny computer: seven versions of Android,
from 1.6 Donut to 5.0 Lollipop, Jolla's Sailfish OS, Palm's webOS, and a Linux shell. How elegant! Hold Home for 2 seconds and
you're back to your music on the usual iPod OS.

Contributions are welcome! See [Contributing](#contributing) and join the
[iOS and NanoApps Discord](https://discord.gg/Er3KJwaCMg). For games and apps that run on the
iPod's own system (Super Mario 64, Plants vs. Zombies, PebbleOS), see
[nano7kit](https://github.com/Shimku/nano7kit).

## What you can put on it

Pick what you want. You don't have to install all of it.

- **Android** 1.6, 2.2, 2.3, 4.0, 4.2, 4.4 and 5.0, each with its own home screen, Browser,
  Calculator, Clock and Settings, plus three games. Install one version or all seven: the
  Android tile asks which one to start. Optionally, Android keeps its settings and your apps'
  data between starts.
- **Sailfish OS** 1.1.6, built from Jolla's own packages, with its home screen, swipe
  gestures, lock screen, Settings and Calculator, in Jolla's own ambience.
- **webOS** 1.4.5, Palm's system from the Pixi, built from Palm's own webOS Doctor: cards,
  the launcher, Phone, Clock and Calculator.
- **Chat**: TinyTalk 2, a small language model that answers on the iPod with no network.
- **Linux**: a shell with an on-screen keyboard.

Each tile is its own choice: just Android, just Chat, or all five. For Android you also pick
which versions. All of it lives next to your music, and next to
[iOSOniPodNano](https://github.com/nfzerox/iOSOniPodNano) if you want iOS too.

## Android

![Android 1.6, 2.3, 4.0 and 4.4 on the iPod nano](docs/banners/android-versions.png)

<p>
  <img src="docs/screens/android-1.6-home.png" width="130" alt="Android 1.6 home">
  <img src="docs/screens/android-2.2-home.png" width="130" alt="Android 2.2 home">
  <img src="docs/screens/android-2.3-home.png" width="130" alt="Android 2.3 home">
  <img src="docs/screens/android-4.0-home.png" width="130" alt="Android 4.0 home">
  <img src="docs/screens/android-4.2-home.png" width="130" alt="Android 4.2 home">
  <img src="docs/screens/android-4.4-home.png" width="130" alt="Android 4.4 home">
</p>

## How it runs

Timed on my iPod nano 7G (CPU at 684 MHz), from the tap on the tile:

| | Home screen after | In use |
|---|---|---|
| Android 1.6 | about 1 min 20 s | snappy |
| Android 2.2 | about 1 min 35 s | snappy |
| Android 2.3 | about 1 min 20 s | snappy, games play fine |
| Android 4.0 | about 2 min 20 s | smooth enough, keyboard works |
| Android 4.2 | about 2 min 50 s | usable, with the odd stutter |
| Android 4.4 | about 2 min 40 s | usable, with the odd stutter |
| Android 5.0 | about 10 min | slow: a minute or so to open an app |
| Sailfish OS | about 1 min 30 s | responsive, apps open quickly |
| webOS | about 5 min 30 s | fairly snappy, apps open in seconds |
| Chat | a few seconds | 2 to 3 tokens a second |

The nano's GPU (a PowerVR MBX Lite) now has a Linux driver of our own, switched on with one
command: it puts Android 4.x's and 5.0's and Sailfish's screens together and draws OpenGL ES
games, while apps still draw themselves on the CPU. Most of the speed comes from memory, though: each Android image leaves out what the
nano can't use, starts no apps in the background that you didn't open, closes the ones you
leave, and reads its code from flash in small pieces.

## Buttons

- **Android:** Play is Menu, Sleep/Wake is Back, Home is Home, and the volume buttons set the
  volume. Hold Home briefly for your recent apps.
- **Sailfish OS:** swipe in from the edges, as on a Jolla phone. Power turns the screen off and
  locks it; a short press on Home shows the home screen.
- **webOS:** a short press on Home shows the card view, Play/Pause is Back, and Power turns the
  screen off; drag the lock up to unlock.
- **Everywhere:** hold Home for 2 seconds to go back to the iPod.

## Your own apps

<p>
  <img src="docs/screens/android-2.3-your-apps.png" width="200" alt="Android 2.3 app list with apps from the Android folder">
  <img src="docs/screens/android-4.0-frozen-bubble.png" width="200" alt="Frozen Bubble on Android 4.0">
  <img src="docs/screens/android-2.3-blockinger.png" width="200" alt="Blockinger on Android 2.3">
</p>

Copy any `.apk` into the iPod's `Android/apps` folder in Disk Mode. It shows up the next time
Android starts, in every version it runs on. Old versions need old builds, and F-Droid's archive
keeps those. The kit comes with Frozen Bubble, OpenSudoku and Blockinger.

## Saving

By default Android starts fresh every time: it runs in memory and writes nothing to the iPod.
Turn saving on (one extra copy step) and Android 1.6 to 4.4 keep their settings and your apps'
data from one start to the next, in one 64 MB file per version on the iPod. It writes the way
the iPod's own software does, only into those files, and the copy script's `--undo` takes it off
again, copying Android's data to your computer first.

## The time

The iPod's clock is right, and each system shows it in your time zone: the install writes your
computer's zone into `iOS/timezone` on the iPod (for example `Europe/London`). Edit that file
to change it.

## Sailfish OS

<p>
  <img src="docs/screens/sailfish-lock.png" width="130" alt="Sailfish OS lock screen with the Origami ambience">
  <img src="docs/screens/sailfish-home.png" width="130" alt="Sailfish OS home with the app grid">
  <img src="docs/screens/sailfish-system-settings.png" width="130" alt="Sailfish OS System settings">
  <img src="docs/screens/sailfish-calculator.png" width="130" alt="Sailfish OS Calculator">
  <img src="docs/screens/sailfish-clock.png" width="130" alt="Sailfish OS Clock">
</p>

Sailfish OS 1.1.6 is the system Jolla's first phone ran, built on your computer from Jolla's own
packages. You get its home screen with the app grid and the running apps' covers, the swipe
gestures, the lock screen, Settings and Calculator. One app runs at a time: opening an app closes
the one before, which keeps it quick in 64 MB. The wallpaper is one of Jolla's own ambiences:
Origami, the Jolla Tablet's paper swan, or one you pick (Salamander, Silent, Sailing, Flow,
Sailfish 3, or the Jolla phone's red train); the Sailfish kit's README says how.

## webOS

<p>
  <img src="docs/screens/webos-launcher.png" width="130" alt="webOS launcher with its settings apps">
  <img src="docs/screens/webos-phone.png" width="130" alt="webOS Phone">
  <img src="docs/screens/webos-cards.png" width="130" alt="webOS Screen and Lock card">
</p>

webOS 1.4.5 is Palm's system from the Pixi Plus, built on your computer from Palm's own webOS
Doctor (downloaded from the Internet Archive). You get its cards, the launcher, Phone, Clock,
Calculator and Help. Apps that need a network or webOS's Java services, which don't fit next to
everything else in 64 MB, are left out.

## Chat and Linux

<p>
  <img src="docs/banners/chat.png" width="400" alt="Chat: TinyTalk 2 answering on the iPod">
  <img src="docs/banners/linux.png" width="400" alt="The Linux tile: a BusyBox shell">
</p>

**Chat** runs TinyTalk 2 by TheREZOR, a 20 MB language model, on the iPod's own CPU at 2 to 3
tokens a second. You type on the on-screen keyboard and nothing leaves the iPod. Without the
model file it falls back to Tiny 2.1, a much smaller model built into Linux.

**Linux** is a BusyBox shell on mainline Linux 6.18, with an on-screen keyboard. The iPod's
disk is at `/mnt/ipod`, read-only.

## PebbleOS

![PebbleOS on the iPod nano: splash, TicToc, timeline, launcher and watch faces](docs/banners/pebbleos.png)

The real PebbleOS (Core Devices' open-source code) also boots on the nano. It runs as a
NanoApps app instead of its own system, so it lives in nano7kit. On the iPod it boots to the
TicToc watch face and the touch keys work. Pebble apps and watch faces from Rebble's archive
run in the emulator so far. See
[nano7kit's PebbleOS notes](https://github.com/Shimku/nano7kit/blob/cursor/pebbleos/docs/PEBBLEOS.md).

## Before you start

- **iPod:** a nano 7G with NanoApps, installed with
  [NanoApps' own steps](https://github.com/nfzerox/NanoApps#download-and-install-nanoapps) or
  with [nano7kit](https://github.com/Shimku/nano7kit). I tested on one Mid-2015 model that also
  has iOSOniPodNano.
- **A Mac or Linux:** the kit builds the Android, Sailfish and webOS images on your computer
  from Google's, Jolla's and Palm's downloads, checked against known SHA-256 sums. Neither this
  repo nor the kit contains their files. On Linux you need `python3`, `curl` and, to build the
  image tools, a C compiler, `make` and zlib's headers; the scripts find the iPod where Linux
  mounts it. The whole install was run on Ubuntu 22.04 and 24.04 (x64 and arm64) with a FAT32
  disk standing in for the iPod, and the images came out the same, byte for byte, as on a Mac;
  nobody has tried it with a real iPod on Linux yet. NanoApps installs from Linux with its own
  `./start`.
- **Risk:** the kit only copies files to the iPod in Disk Mode. It saves every file it replaces
  and can undo the copy. While a tile's system runs, the iPod's disk is read-only and changes
  stay in RAM until the next start. This is a hobby project tested on one iPod. Earlier
  iOSOniPodNano releases left a few 2012 nanos stuck on the Apple logo; that is fixed in its
  current release, and its `./start unbrick` recovers such an iPod.

## Install

Download `OSoniPodNano-1.1.tar` from [Releases](https://github.com/Shimku/OSoniPodNano/releases)
and follow `START-HERE.txt` inside. It's all Terminal commands. Each part has its own copy script with `--check` and `--undo`, so you can install only
the parts you want and take any of them off again. To pick tiles, name them:
`copy-os-tiles.sh --only android,chat`.

## Known limits

- Android 5.0 is slow: about 10 minutes to its home screen and a minute or so to open an app. Its
  Browser doesn't open.
- Android 4.4: Play (Menu) opens no menus, and Frozen Bubble draws a box around each bubble,
  because Android 4.4 drops the transparency of GIF pictures.
- webOS has no on-screen keyboard (webOS 1.4 used the Pixi's keys), and Sailfish has no sound.
- No Wi-Fi or mobile data; the nano has neither. Bluetooth is in the kernel but untested.
- Sound comes through the headphone socket (the nano has no speaker), kept at a quiet level.
- The USB log (an empty `iOS/usblog` file) only works with Chat and Linux. Android froze with it
  on and I haven't found out why yet, so Android and Sailfish ignore it.
- The screen stays on while Android runs.
- Saving is for Android 1.6 to 4.4 only. Sailfish, webOS and Android 5.0 start fresh each time.

## Contributing

All contributions are welcome, and you don't need an iPod to start: NanoEmu runs every tile on
a Mac (see [BUILDING.md](BUILDING.md)). Good places to start:

- Android 5.0's speed: it spends most of its start waiting for flash
- Apps drawing themselves on the GPU (Android's hwui), not just the screen and games
- Saving for Sailfish, webOS and Android 5.0
- An on-screen keyboard for webOS, and menus on Android 4.4
- Bluetooth headphones and keyboards
- Building the images on Windows

Open an issue or a pull request, or come and talk in the
[iOS and NanoApps Discord](https://discord.gg/Er3KJwaCMg).

## Build it yourself

You don't need to build anything to use OSoniPodNano: the download in Releases has it all.
To change it, [BUILDING.md](BUILDING.md) lists the tools, how to build the kernel and the kits,
and how to run each tile in NanoEmu with the two fixes in `emu/` that make it behave like the
real iPod.

## Credits

OSoniPodNano is built on the work of these people and projects:

- [nfzerox](https://github.com/nfzerox): [NanoApps](https://github.com/nfzerox/NanoApps) and
  [iOSOniPodNano](https://github.com/nfzerox/iOSOniPodNano). The tiles are NanoApps apps, and
  they start Linux the same way iOSOniPodNano starts iOS.
- [olievans123](https://github.com/olievans123): [nano7-untethered](https://github.com/olievans123/nano7-untethered).
- [tenspav](https://github.com/tenspav): [NanoEmu](https://github.com/tenspav/NanoEmu), the
  emulator almost all of this was tested in + screenshot maker.
- [freemyipod](https://freemyipod.org): the USB FIFO layout for this chip.
- [TheREZOR](https://huggingface.co/TheREZOR): [TinyTalk 2](https://huggingface.co/TheREZOR/TinyTalk-2)
  (CC BY-NC-SA 4.0), Chat's model.
- [WollyMonjac](https://github.com/WollyMonjac): [Tiny 2.1](https://github.com/WollyMonjac/Tiny-2.1)
  (MIT), Chat's built-in model.
- [Andrej Karpathy](https://github.com/karpathy): [llama2.c](https://github.com/karpathy/llama2.c)
  and the stories260K model (MIT).
- The Android Open Source Project, Jolla and the Sailfish OS and Mer projects, Palm and HP for
  webOS (its Doctor, kept by the Internet Archive), Linux, BusyBox, musl, Mesa and Qt.
- The authors of Frozen Bubble, OpenSudoku and Blockinger, via
  [F-Droid's archive](https://f-droid.org/archive/).

## Licence

Each source file names its licence on an SPDX-License-Identifier line: MIT ([LICENSE](LICENSE))
or GPL-2.0 (the kernel drivers and everything else built into the Linux kernel or derived from GPL
programs). The GPL text is in [LICENSES](LICENSES). Files without such a line are MIT. `vendor/iOSOniPodNano/` keeps nfzerox's MIT licence.
`android/files/wallpaper-5.0.jpg` is the Android Open Source Project's Android 5.0 wallpaper for the Nexus phones
(device/moto/shamu, Apache-2.0, text in [LICENSES/Apache-2.0.txt](LICENSES/Apache-2.0.txt)), made smaller for the iPod.
