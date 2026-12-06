# OSoniPodNano

Android, Sailfish OS, Linux and a chatbot on the iPod nano 7th generation.

![Android, Sailfish OS and Linux on an iPod nano 7G](docs/images/hero.png)

Four tiles on the iPod's Home screen, each starting its own OS:

- **Android** 1.6, 2.2, 2.3, 4.0 and 4.2. Tap the tile, pick a version.
- **Sailfish OS** 1.1.6, with Jolla's own home screen and apps.
- **Chat**: TinyTalk 2, a small language model running on the iPod itself.
- **Linux**: a shell with an on-screen keyboard.

Hold Home for 2 seconds to get back to the iPod.

Screenshots are from [NanoEmu](https://github.com/tenspav/NanoEmu), the iPod nano 7G emulator,
at the iPod's own 240 x 432 pixels.

OSoniPodNano wouldn't be possible without [NanoApps](https://github.com/nfzerox/NanoApps)
and [iOSOniPodNano](https://github.com/nfzerox/iOSOniPodNano) by nfzerox: the tiles are
NanoApps apps, and they start Linux the way iOSOniPodNano starts iOS. Underneath is a
mainline Linux 6.18 kernel with drivers for this iPod (`kernel/arch/arm/mach-nano7`): screen,
touch, buttons, sound, flash (read-only), USB and CPU clock.

![Android 1.6 to 4.2 on an iPod nano 7G](docs/images/android.png)

## On a real iPod

Measured on my iPod nano 7G (62 MB of RAM, CPU at 684 MHz), December 2026:

| | Home screen after | How it runs |
|---|---|---|
| Android 1.6 | about 40 s | snappy |
| Android 2.2 | about 2 min 15 s | like 2.3 |
| Android 2.3 | about 1 min 45 s | snappy, Frozen Bubble plays fine |
| Android 4.0 | about 3-5 min | usable, lags at times |
| Android 4.2 | not timed | slow for the first 10 minutes, then usable |
| Sailfish OS | @SFHOME@ | @SAILFISH@ |
| Chat | a few seconds | 2-3 tokens a second |

Everything is drawn in software. The iPod has a GPU (PowerVR MBX Lite) and iOS uses it
through Apple's own closed GL library, which can't run under Linux. A Linux driver for it
would be a project of its own.

![Your own Android apps on an iPod nano 7G](docs/images/apps.png)

**Your own Android apps:** drop any `.apk` into the iPod's `Android/apps` folder in Disk
Mode. It shows up from the next start, in every Android version it runs on. Old Android
needs old builds of apps (F-Droid's archive keeps them). The kit adds Frozen Bubble,
Replica Island and OpenSudoku.

![Sailfish OS on an iPod nano 7G](docs/images/sailfish.png)

![A chatbot and Linux on an iPod nano 7G](docs/images/chat-linux.png)

## Before you start

- **iPod:** nano 7G with [NanoApps](https://github.com/nfzerox/NanoApps), installed by
  NanoApps' own steps or by [nano7kit](https://github.com/Shimku/nano7kit). Tested on one
  Mid-2015 model with iOSOniPodNano installed too.
- **Mac:** the kit builds the Android and Sailfish images on your Mac from Google's and
  Jolla's own downloads (checked against known SHA-256 sums). None of their files are in
  this repository or the kit.
- **Risk:** the kit only copies files to the iPod in Disk Mode, saves every file it
  replaces, and has `--undo`. While Android, Sailfish, Chat or Linux runs, nothing is
  written to the iPod: its disk is read-only and changes live in RAM until the next start.
  This is a hobby project tested on one iPod; read iOSOniPodNano's issue #2 about flash
  corruption on some 2012 nanos before you start.

## Install

Download the kit from [Releases](https://github.com/Shimku/OSoniPodNano/releases) and follow
its `START-HERE.txt`: one copy script per folder, each with `--check` and `--undo`.

## Known limits

- No GPU acceleration, so 4.x and Sailfish are slow.
- No Wi-Fi or mobile data: the iPod has neither. Bluetooth is in the kernel but untested.
- The USB log (an empty `iOS/usblog` file) is for Chat and Linux only. With it on, Android
  froze within minutes, so Android and Sailfish ignore it. Why is not known yet.
- The screen stays on while Android or Sailfish runs.

## Pebble

PebbleOS on the nano runs as a NanoApps app rather than its own OS. It lives in
[nano7kit](https://github.com/Shimku/nano7kit) for now.

## Building

[BUILDING.md](BUILDING.md): the kernel, the start-up code, the tests and the kits. Nearly
everything is tested in [NanoEmu](https://github.com/tenspav/NanoEmu), the iPod nano 7G
emulator, with two fixes in `emu/` that make it behave like the real iPod.

## Credits

- nfzerox: NanoApps and iOSOniPodNano.
- olievans123: nano7-untethered.
- tenspav: NanoEmu.
- freemyipod: the USB FIFO layout for this chip.
- The Android Open Source Project, Jolla and the Sailfish OS and Mer projects, Linux,
  BusyBox, musl, Mesa and Qt.
- TheREZOR: TinyTalk 2 (CC BY-NC-SA 4.0), Chat's model.
- The authors of Frozen Bubble, Replica Island and OpenSudoku, via F-Droid.

## Licence

MIT for most of it, GPL-2.0 for what goes into the Linux kernel; each file says which.
See [LICENSE](LICENSE).
