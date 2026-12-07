# OSoniPodNano

**Android, Sailfish OS, Linux and a chatbot on the iPod nano 7th generation.**

![Android on iPod nano 7](docs/banners/android-on-ipod-nano.png)

Apple made the iPod nano 7th generation to play music. It weighs 31 grams and has 64 MB of RAM
and a 240 x 432 screen. OSoniPodNano turns it into a tiny computer: six versions of Android,
from 1.6 Donut to 4.4 KitKat, Jolla's Sailfish OS, a Linux shell and a language model that runs
on the iPod itself. Each one is a tile on the iPod's Home Screen. Hold Home for 2 seconds and
you're back to your music.

Contributions are welcome! See [Contributing](#contributing) and join the
[iOS and NanoApps Discord](https://discord.gg/Er3KJwaCMg). For games and apps that run on the
iPod's own system (Super Mario 64, Plants vs. Zombies, PebbleOS), see
[nano7kit](https://github.com/Shimku/nano7kit).

## What you can put on it

Pick what you want. You don't have to install all of it.

- **Android** 1.6, 2.2, 2.3, 4.0, 4.2 and 4.4, each with its own home screen, Browser,
  Calculator, Clock and Settings, plus three games. Install one version or all six: the
  Android tile asks which one to start.
- **Sailfish OS** 1.1.6, built from Jolla's own packages, with its home screen, swipe
  gestures, Settings and Calculator.
- **Chat**: TinyTalk 2, a small language model that answers on the iPod with no network.
- **Linux**: a shell with an on-screen keyboard.

The tiles, Chat and Linux come as one part. Android and Sailfish are optional parts on top,
and for Android you choose the versions. All of it lives next to your music, and next to
[iOSOniPodNano](https://github.com/nfzerox/iOSOniPodNano) if you want iOS too.

## Android

<p>
  <img src="docs/banners/android-4.4.png" width="400" alt="Android 4.4 on the iPod nano">
  <img src="docs/banners/android-4.0.png" width="400" alt="Android 4.0 on the iPod nano">
  <img src="docs/banners/android-2.3.png" width="400" alt="Android 2.3 on the iPod nano">
  <img src="docs/banners/android-1.6.png" width="400" alt="Android 1.6 on the iPod nano">
</p>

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
| Sailfish OS | about 1 min 30 s | slow, but Settings and Calculator work |
| Chat | a few seconds | 2 to 3 tokens a second |

The nano has a GPU, but Linux has no driver for it, so the CPU draws everything. Most of the
speed comes from memory: each Android image leaves out what the nano can't use, starts no
apps in the background that you didn't open, and reads its code from flash in small pieces.

The screenshots come from [NanoEmu](https://github.com/tenspav/NanoEmu), an iPod nano 7G
emulator, at the nano's 240 x 432 pixels.

## Buttons

- **Android:** Play is Menu, Sleep/Wake is Back, Home is Home, and the volume buttons set the
  volume. Hold Home briefly for your recent apps.
- **Sailfish OS:** swipe in from the edges, as on a Jolla phone.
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

## Sailfish OS

![Sailfish OS on the iPod nano: home, Calculator and System settings](docs/banners/sailfish-os.png)

Sailfish OS 1.1.6 is the system Jolla's first phone ran, built on your Mac from Jolla's own
packages. You get its home screen with the app grid and the running apps' covers, the swipe
gestures, Settings and Calculator. It's the slowest system here for now: Sailfish draws its
whole interface with OpenGL, and without a GPU driver the CPU draws every frame. Making it
faster is one of the best places to help.

## Chat and Linux

<p>
  <img src="docs/banners/chat.png" width="400" alt="Chat: TinyTalk 2 answering on the iPod">
  <img src="docs/banners/linux.png" width="400" alt="The Linux tile: a BusyBox shell">
</p>

**Chat** runs TinyTalk 2 by TheREZOR, a 19.7 MB language model, on the iPod's own CPU at 2 to 3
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
- **Mac:** the kit builds the Android and Sailfish images on your Mac from Google's and Jolla's
  downloads, checked against known SHA-256 sums. Neither this repo nor the kit contains their
  files.
- **Risk:** the kit only copies files to the iPod in Disk Mode. It saves every file it replaces
  and can undo the copy. While a tile's system runs, the iPod's disk is read-only and changes
  stay in RAM until the next start. This is a hobby project tested on one iPod. If you have a
  2012 nano, read [iOSOniPodNano's issue #2](https://github.com/nfzerox/iOSOniPodNano/issues/2)
  ("2012 iPod nano bricked after a restart") first.

## Install

Download `OSoniPodNano-1.0.tar` from [Releases](https://github.com/Shimku/OSoniPodNano/releases)
and follow `START-HERE.txt` inside. It's all Terminal commands, and there's nothing to drag in
Finder. Each part has its own copy script with `--check` and `--undo`, so you can install only
the parts you want and take any of them off again.

## Known limits

- No GPU acceleration, so Android 4.x has the odd stutter and Sailfish is slow.
- No on-screen keyboard on Android 4.2 and 4.4. There isn't enough memory to keep one running
  next to the apps.
- Android 4.4: Play (Menu) opens no menus, and Frozen Bubble draws a box around each bubble,
  because Android 4.4 drops the transparency of GIF pictures.
- No Wi-Fi or mobile data; the nano has neither. Bluetooth is in the kernel but untested.
- Sound comes through the headphone socket (the nano has no speaker), kept at a quiet level.
- The USB log (an empty `iOS/usblog` file) only works with Chat and Linux. Android froze with it
  on and I haven't found out why yet, so Android and Sailfish ignore it.
- The screen stays on while Android or Sailfish runs.
- Nothing is saved between starts. Android and Sailfish run in memory and never write to the
  iPod, so apps and games start fresh each time.

## Contributing

All contributions are welcome, and you don't need an iPod to start: NanoEmu runs every tile on
a Mac (see [BUILDING.md](BUILDING.md)). Good places to start:

- Sailfish OS speed: find what makes it so much slower than Android on the same CPU
- A Linux driver for the nano's GPU (PowerVR MBX Lite; iOSOniPodNano already drives it under
  iOS)
- An on-screen keyboard for Android 4.2 and 4.4 that fits in memory, and menus on 4.4
- Saving between starts: writing to the iPod's flash
- Bluetooth headphones and keyboards
- Building the images on Windows and Linux, not only on a Mac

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
  emulator almost all of this was tested in.
- [freemyipod](https://freemyipod.org): the USB FIFO layout for this chip.
- [TheREZOR](https://huggingface.co/TheREZOR): [TinyTalk 2](https://huggingface.co/TheREZOR/TinyTalk-2)
  (CC BY-NC-SA 4.0), Chat's model.
- [WollyMonjac](https://github.com/WollyMonjac): [Tiny 2.1](https://github.com/WollyMonjac/Tiny-2.1)
  (MIT), Chat's built-in model.
- [Andrej Karpathy](https://github.com/karpathy): [llama2.c](https://github.com/karpathy/llama2.c)
  and the stories260K model (MIT).
- The Android Open Source Project, Jolla and the Sailfish OS and Mer projects, Linux, BusyBox,
  musl, Mesa and Qt.
- The authors of Frozen Bubble, OpenSudoku and Blockinger, via
  [F-Droid's archive](https://f-droid.org/archive/).

## Licence

Each source file names its licence on an SPDX-License-Identifier line: MIT ([LICENSE](LICENSE)),
GPL-2.0 (the kernel drivers and everything else built into the Linux kernel or derived from GPL
programs) or GPL-3.0 (the ScummVM backend). The GPL texts are in [LICENSES](LICENSES). Files
without such a line are MIT. `vendor/iOSOniPodNano/` keeps nfzerox's MIT licence.
