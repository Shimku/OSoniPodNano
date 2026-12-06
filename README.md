# OSoniPodNano

**Android, Sailfish OS, Linux and a chatbot on the iPod nano 7th generation.**

<p>
  <img src="docs/screens/android-2.3-home.png" width="200" alt="Android 2.3 home">
  <img src="docs/screens/android-4.0-home.png" width="200" alt="Android 4.0 home">
  <img src="docs/screens/sailfish-calculator.png" width="200" alt="Sailfish OS calculator">
  <img src="docs/screens/sailfish-system-settings.png" width="200" alt="Sailfish OS system settings">
</p>

OSoniPodNano adds four tiles to the iPod's Home Screen. Each one boots its own system:

- **Android**: 1.6, 2.2, 2.3, 4.0 and 4.2. Tap the tile and pick a version.
- **Sailfish OS** 1.1.6, with Jolla's home screen and apps.
- **Chat**: TinyTalk 2, a small language model that runs on the iPod itself.
- **Linux**: a shell with an on-screen keyboard.

Hold Home for 2 seconds to go back to the iPod.

The tiles are [NanoApps](https://github.com/nfzerox/NanoApps) apps, and they start Linux the
same way [iOSOniPodNano](https://github.com/nfzerox/iOSOniPodNano) starts iOS. Both are by
nfzerox. The kernel is mainline Linux 6.18 with drivers for the nano's screen, touch, buttons,
sound, flash (read-only), USB and CPU clock.

<p>
  <img src="docs/screens/android-1.6-home.png" width="160" alt="Android 1.6 home">
  <img src="docs/screens/android-2.2-home.png" width="160" alt="Android 2.2 home">
  <img src="docs/screens/android-2.3-home.png" width="160" alt="Android 2.3 home">
  <img src="docs/screens/android-4.0-home.png" width="160" alt="Android 4.0 home">
  <img src="docs/screens/android-4.2-home.png" width="160" alt="Android 4.2 home">
</p>

<p>
  <img src="docs/screens/android-2.3-calculator.png" width="200" alt="Android 2.3 calculator">
  <img src="docs/screens/android-2.3-clock.png" width="200" alt="Android 2.3 clock">
  <img src="docs/screens/android-4.0-settings.png" width="200" alt="Android 4.0 settings">
  <img src="docs/screens/android-4.2-clock.png" width="200" alt="Android 4.2 clock">
</p>

## How it runs

Timed on my iPod nano 7G (62 MB of RAM, CPU at 684 MHz):

| | Home screen after | |
|---|---|---|
| Android 1.6 | about 40 s | snappy |
| Android 2.2 | about 2 min 15 s | like 2.3 |
| Android 2.3 | about 1 min 45 s | snappy, games play fine |
| Android 4.0 | 3 to 5 min | usable, lags at times |
| Android 4.2 | not timed | slow for the first 10 minutes, then usable |
| Sailfish OS | about 2 min | slow, but Settings and Calculator work |
| Chat | a few seconds | 2 to 3 tokens a second |

Everything is drawn by the CPU. The nano has a GPU, but iOS drives it through Apple's closed
GL library, and Linux has no driver for it.

The screenshots come from [NanoEmu](https://github.com/tenspav/NanoEmu), an iPod nano 7G
emulator, at the nano's 240 x 432 pixels.

## Your own apps

<p>
  <img src="docs/screens/android-2.3-your-apps.png" width="200" alt="Android 2.3 app list with apps from the Android folder">
  <img src="docs/screens/android-4.0-frozen-bubble.png" width="200" alt="Frozen Bubble on Android 4.0">
  <img src="docs/screens/android-2.3-blockinger.png" width="200" alt="Blockinger on Android 2.3">
</p>

Copy any `.apk` into the iPod's `Android/apps` folder in Disk Mode. It shows up the next time
Android starts, in every version it runs on. Old versions need old builds, and F-Droid's archive
keeps those. The kit comes with Frozen Bubble, OpenSudoku and Blockinger.

## Sailfish OS, Chat and Linux

<p>
  <img src="docs/screens/sailfish-home.png" width="200" alt="Sailfish OS home">
  <img src="docs/screens/sailfish-calculator.png" width="200" alt="Sailfish OS calculator">
  <img src="docs/screens/sailfish-system-settings.png" width="200" alt="Sailfish OS system settings">
  <img src="docs/screens/sailfish-app-card.png" width="200" alt="Sailfish OS app card">
</p>

<p>
  <img src="docs/screens/chat.png" width="400" alt="Chat: TinyTalk 2 answering on the iPod">
  <img src="docs/screens/linux.png" width="400" alt="The Linux tile: a BusyBox shell">
</p>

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
and follow `START-HERE.txt` inside. Each part has a copy script with `--check` and `--undo`.

## Known limits

- No GPU acceleration, so Android 4.x and Sailfish are slow.
- No Wi-Fi or mobile data; the nano has neither. Bluetooth is in the kernel but untested.
- The USB log (an empty `iOS/usblog` file) only works with Chat and Linux. Android froze with it
  on and I haven't found out why yet, so Android and Sailfish ignore it.
- The screen stays on while Android or Sailfish runs.
- Nothing is saved between starts. Android and Sailfish run in memory and never write to the
  iPod, so apps and games start fresh each time.

## Pebble

PebbleOS runs on the nano as a NanoApps app rather than its own system, so it lives in
[nano7kit](https://github.com/Shimku/nano7kit).

## Building

See [BUILDING.md](BUILDING.md). Most of the testing happens in NanoEmu, patched with the two
fixes in `emu/` so it behaves like the real iPod.

## Credits

- nfzerox: NanoApps and iOSOniPodNano.
- olievans123: nano7-untethered.
- tenspav: NanoEmu.
- freemyipod: the USB FIFO layout for this chip.
- The Android Open Source Project, Jolla and the Sailfish OS and Mer projects, Linux, BusyBox,
  musl, Mesa and Qt.
- TheREZOR: TinyTalk 2 (CC BY-NC-SA 4.0), Chat's model.
- WollyMonjac: Tiny 2.1 (MIT), Chat's small built-in model.
- Andrej Karpathy: llama2.c and the stories260K model (MIT).
- The authors of Frozen Bubble, OpenSudoku and Blockinger, via F-Droid.

## Licence

Each source file names its licence on an SPDX-License-Identifier line: MIT ([LICENSE](LICENSE)),
GPL-2.0 (the kernel drivers and everything else built into the Linux kernel or derived from GPL
programs) or GPL-3.0 (the ScummVM backend). The GPL texts are in [LICENSES](LICENSES). Files
without such a line are MIT. `vendor/iOSOniPodNano/` keeps nfzerox's MIT licence.
