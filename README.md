# OSoniPodNano

**Android, Firefox OS, Sailfish OS, webOS, postmarketOS (Nura), TempleOS, Mac OS X, Linux and a chatbot on the iPod nano 7th generation.**

![Android 1.6-5.0, webOS, Sailfish OS, PebbleOS, Firefox OS, Nura (postmarketOS), TempleOS and Mac OS X on the iPod nano 7G](docs/banners/operating-systems.png)

World's smallest Android device? It weighs 31 grams and has 64 MB of RAM
and a 240 x 432 screen. OSoniPodNano turns it into a tiny computer: seven versions of Android,
from 1.6 Donut to 5.0 Lollipop, Mozilla's Firefox OS, Jolla's Sailfish OS, Palm's webOS,
postmarketOS (Nura), TempleOS, Mac OS X 10.1 and a Linux shell. How elegant! Hold Home for 2 seconds and
you're back to your music on the usual iPod OS.

Contributions are welcome! See [Contributing](#contributing) and join the
[iOS and NanoApps Discord](https://discord.gg/Er3KJwaCMg). For games and apps that run on the
iPod's own system (Super Mario 64, Plants vs. Zombies, PebbleOS), see
[nano7kit](https://github.com/Shimku/nano7kit) or [NanoApps](https://github.com/nfzerox/NanoApps)
by nfzerox.

## What you can put on it

Pick what you want. You don't have to install all of it.

- **Android** 1.6, 2.2, 2.3, 4.0, 4.2, 4.4 and 5.0, each with its own home screen, Browser,
  Calculator, Clock and Settings, plus three games. Install one version or all seven, and the
  Android tile asks which one to start. Android can also keep its settings and your apps' data
  between starts if you want.
- **Sailfish OS** 1.1.6, built from Jolla's own packages, with its home screen, swipe
  gestures, lock screen, Settings and Calculator.
- **webOS** 1.4.5 from the Palm Pixi, built from Palm's own webOS Doctor, with its cards,
  launcher, Phone, Clock and Calculator.
- **PebbleOS**, the real watch system, runs as an app on the iPod's own system, so it comes
  from [nano7kit](https://github.com/Shimku/nano7kit).
- **Firefox OS** 1.0, Mozilla's phone system from 2013, built from Mozilla's own archive, with
  its lock screen, home screen, Browser, Gallery, Music, Calendar and Settings.
- **postmarketOS** 26.12 (now called Nura), the Linux distribution for old phones, built from its
  own packages: its console with a touch keyboard, plus fastfetch, htop and nano.
- **Chat**: TinyTalk 2, a small language model that answers on the iPod with no network.
- **Linux**: a shell with an on-screen keyboard.
- **TempleOS** 5.03, Terry A. Davis's own operating system, in a PC that QEMU emulates on the
  iPod, with 14 of Terry's games ready to start.
- **Mac OS X** 10.1, Apple's own, with its Finder, Dock, menus and System Preferences, in a
  PowerPC Mac that QEMU emulates on the iPod, saved at its desktop so it's there in seconds.

You can install just Android, just Chat or all nine tiles, and for Android you pick the
versions too. It all lives next to your music, and next to
[iOSOniPodNano](https://github.com/nfzerox/iOSOniPodNano) if you want iOS too.

## How it runs

Timed on my iPod nano 7G (CPU at 684 MHz), from the tap on its tile:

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
| PebbleOS | 5 to 10 s | the touch keys work |
| Firefox OS | about 1 min 30 s | snappy |
| postmarketOS (Nura) | about 40 s | its console and keyboard work fine |
| Chat | a few seconds | 2 to 3 tokens a second |
| TempleOS | 30 to 40 s | 5 to 8 frames a second, typing is fine, games are too slow |
| Mac OS X | about 30 s, then a few minutes getting ready | slow: about 30 s to open a window |

The nano's GPU (a PowerVR MBX Lite) now has its own Linux driver, and you switch it on with one
command. Android 4.x and 5.0 use it to put their screens together, Sailfish draws everything with
it, and OpenGL ES games run on it. Android apps still draw themselves on the CPU, though.

Most of the speed comes from saving memory. Each Android image leaves out what the nano can't
use, doesn't start apps you didn't open, closes the ones you leave, and reads its code from flash
in small pieces.

## Android

![Android 1.6, 2.2, 2.3, 4.0, 4.2, 4.4 and 5.0 on the iPod nano](docs/banners/android-1.6-5.0.png)

<p>
  <img src="docs/screens/android-1.6-home.png" width="115" alt="Android 1.6 home">
  <img src="docs/screens/android-2.2-home.png" width="115" alt="Android 2.2 home">
  <img src="docs/screens/android-2.3-home.png" width="115" alt="Android 2.3 home">
  <img src="docs/screens/android-4.0-home.png" width="115" alt="Android 4.0 home">
  <img src="docs/screens/android-4.2-home.png" width="115" alt="Android 4.2 home">
  <img src="docs/screens/android-4.4-home.png" width="115" alt="Android 4.4 home">
  <img src="docs/screens/android-5.0-home.png" width="115" alt="Android 5.0 home">
</p>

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

By default Android starts fresh every time, as it runs in memory and writes nothing to the iPod.
If you turn saving on (one extra copy step), Android 1.6 to 4.4 keep their settings and your
apps' data between starts, in one 64 MB file per version on the iPod. Android only writes into
those files, the same way the iPod's own software writes, and `--undo` turns saving off again
after copying Android's data to your computer.

## Sailfish OS

![Sailfish OS on the iPod nano: home, Calculator and System settings](docs/banners/sailfish-os.png)

<p>
  <img src="docs/screens/sailfish-lock.png" width="130" alt="Sailfish OS lock screen with the Origami ambience">
  <img src="docs/screens/sailfish-home.png" width="130" alt="Sailfish OS home with the app grid">
  <img src="docs/screens/sailfish-system-settings.png" width="130" alt="Sailfish OS System settings">
  <img src="docs/screens/sailfish-calculator.png" width="130" alt="Sailfish OS Calculator">
  <img src="docs/screens/sailfish-clock.png" width="130" alt="Sailfish OS Clock">
</p>

Sailfish OS 1.1.6 is what Jolla's first phone ran, and the kit builds it on your computer from
Jolla's own packages. You get the home screen with its app grid and app covers, the swipe
gestures, the lock screen, Settings and Calculator. Only one app runs at a time, which keeps it
quick in 64 MB.

The wallpaper is Origami, the paper swan from the Jolla Tablet. You can swap it for another of
Jolla's (Salamander, Silent, Sailing, Flow, Sailfish 3 or the Jolla phone's red train), and the
Sailfish kit's README shows how.

## webOS

![webOS on the iPod nano: Screen & Lock, Phone and the launcher](docs/banners/webos.png)

webOS 1.4.5 is what the Palm Pixi Plus ran, and the kit builds it on your computer from Palm's
webOS Doctor (the Internet Archive still has it). You get the cards, the launcher, Phone, Clock,
Calculator and Help. Apps that need a network or webOS's Java services are left out, since the
nano has no network and the Java services don't fit in 64 MB.

## PebbleOS

![PebbleOS on the iPod nano: splash, TicToc, timeline, launcher and watch faces](docs/banners/pebbleos.png)

The real PebbleOS (Core Devices' open-source code) also boots on the nano. It runs as a
NanoApps app instead of its own system, so it lives in nano7kit. On the iPod it boots to the
TicToc watch face and the touch keys work. Pebble apps and watch faces from Rebble's archive
run in the emulator so far. See
[nano7kit's PebbleOS notes](https://github.com/Shimku/nano7kit/blob/cursor/pebbleos/docs/PEBBLEOS.md).

## Firefox OS

![Firefox OS on the iPod nano: lock screen, Device information and Browser](docs/banners/firefox-os.png)

<p>
  <img src="docs/screens/firefoxos-lock.png" width="130" alt="Firefox OS lock screen">
  <img src="docs/screens/firefoxos-home.png" width="130" alt="Firefox OS home screen with its dock">
  <img src="docs/screens/firefoxos-settings.png" width="130" alt="Firefox OS Settings">
  <img src="docs/screens/firefoxos-gallery.png" width="130" alt="Firefox OS Gallery showing a picture from the iPod">
  <img src="docs/screens/firefoxos-music.png" width="130" alt="Firefox OS Music playing a song">
</p>

Firefox OS 1.0 is Mozilla's phone system as it was in February 2013: its engine (Gecko 18) and
its apps (Gaia). Firefox OS ran on Gonk, the lower half of Android, so here it runs on the lower
half of the Android 4.0 image. The kit builds it on your computer from Mozilla's own archive.
You get the lock screen, the home screen, Browser, Gallery, Music, Calendar and Settings, and it
has its own tile. Put pictures and songs in the iPod's `Firefox OS` folder and Gallery and Music
find them.

## postmarketOS (Nura)

![Nura, postmarketOS's new name, on the iPod nano: fastfetch and GNU nano with the touch keyboard](docs/banners/postmarketos-nura.png)

<p>
  <img src="docs/screens/pmos-console.png" width="400" alt="postmarketOS console with fastfetch and the buffyboard keyboard">
  <img src="docs/screens/pmos-htop.png" width="400" alt="htop on postmarketOS">
</p>

postmarketOS is the Linux distribution that keeps old phones going, and since 26.12 it calls
itself Nura. The kit builds it on your computer from postmarketOS's and Alpine's own packages,
checked by their signatures. You get its console with buffyboard, postmarketOS's touch keyboard
(rebuilt with a smaller font so its keys fit the nano), OpenRC and apk, plus fastfetch, htop and
nano to try. You're logged in, and `sudo` needs no password.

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

## TempleOS

![TempleOS on the iPod nano: Terry's charter and the start screen with his games](docs/banners/templeos.png)

<p>
  <img src="docs/screens/templeos-start.png" width="400" alt="TempleOS start screen with the games list">
  <img src="docs/screens/templeos-personal-menu.png" width="400" alt="TempleOS personal menu with Terry's game pictures">
  <img src="docs/screens/templeos-varoom.png" width="400" alt="Varoom, Terry's 3D racing game">
  <img src="docs/screens/templeos-lines.png" width="400" alt="TempleOS Lines demo">
</p>

TempleOS 5.03 is Terry A. Davis's own operating system, from its unchanged CD. There's no ARM
TempleOS, so it runs in a 64-bit PC that QEMU emulates on the iPod's CPU, saved at TempleOS's
command line so it doesn't have to compile itself at every start. TempleOS is public domain, so
its image comes ready in the kit. Things to try:

- The start screen lists 14 of Terry's games, from FlapBat to the 3D Varoom. Tap one, or type
  its name and a semicolon (`FlapBat;`). Shift Esc ends a game.
- fn, then F7, asks God for a word, the way Terry did.
- `Type("::/Doc/Charter.DD");` prints Terry's charter for TempleOS, and
  `ExeFile("::/Demo/Graphics/Lines.HC");` fills the screen with coloured lines.
- Code runs straight from the prompt: `"Hello from an iPod nano!\n";`

On my iPod TempleOS draws 5 to 8 frames a second and typing is fine. Its games are slow, though,
at 2 frames a second at best and under 1 for the 3D ones, since every frame is TempleOS's own
drawing code translated from x86 for the iPod's ARM CPU.

## Mac OS X

![Mac OS X 10.1 on the iPod nano](docs/banners/macosx.png)

<p>
  <img src="docs/screens/macosx-applications-and-about.png" width="400" alt="Mac OS X's Applications window and About This Mac">
  <img src="docs/screens/macosx-apple-menu.png" width="400" alt="The Apple menu">
  <img src="docs/screens/macosx-system-preferences.png" width="400" alt="System Preferences">
  <img src="docs/screens/macosx-desktop-pane.png" width="400" alt="System Preferences' Desktop pane with its pictures">
  <img src="docs/screens/macosx-keyboard.png" width="400" alt="The on-screen keyboard over the Desktop pane">
  <img src="docs/screens/macosx-right-click-menu.png" width="400" alt="The desktop's right-click menu">
</p>

Mac OS X 10.1 (Puma) runs in a PowerPC Mac (a G4) that QEMU emulates on the iPod's CPU. There's no
Linux under it: its tile starts nanokern, a small kernel of our own that runs QEMU, reads the Mac's
128 MB of RAM from a file on the iPod only as the Mac touches it, and compresses what doesn't fit
in the nano's 64 MB. The Mac is saved at its desktop, so it's there in seconds instead of booting,
and every start is the same fresh Mac.

None of Apple's files are in this repo or the kit. The kit makes Mac OS X on your computer from the
Internet Archive's copy of a Mac's disk with 10.1 installed: it builds QEMU for your computer,
starts the Mac, sets it up the way a person would at its keyboard and mouse (the pointer, the
start-up services the iPod has no use for, no screen saver, System Preferences open and hidden)
and saves it running.

- The screen is a trackpad: slide to move the pointer, tap to click, two taps to double-click.
  Hold still until the ring turns blue to hold the button down (drag a window) or, letting go,
  for the right-click menu.
- The Mac's clock runs six times slower than real time, so the iPod has time for you between its
  timers.
- Menus and windows that have been opened once open quickly. An app opened for the first time
  takes minutes, while QEMU translates its PowerPC code for the iPod's ARM CPU.

## Buttons

- **Android:** Play is Menu, Sleep/Wake is Back, Home is Home, and the volume buttons set the
  volume. Hold Home briefly for your recent apps.
- **Sailfish OS:** swipe in from the edges, like on a Jolla phone. Power turns the screen off and
  locks it, and Home takes you to the home screen.
- **webOS:** Home opens the card view, Play/Pause is Back, and Power turns the screen off. Drag
  the lock up to unlock.
- **Firefox OS:** Home is Home, Power locks the screen (hold it for the power menu), Play plays or
  pauses Music, and the volume buttons set the volume.
- **postmarketOS (Nura):** hold the iPod on its side. Play is Enter, and the volume buttons page up and
  down.
- **TempleOS:** hold the iPod on its side. Touch is the mouse, like a laptop's trackpad, and a PC
  keyboard sits on the screen. Home or Power hides and shows the keyboard, the volume buttons
  zoom, and Play is Enter.
- **Mac OS X:** hold the iPod on its side. Touch is the trackpad, Home or Power shows and hides the
  keyboard, Volume + and - zoom, and holding Volume - shows the iPod's load.
- **Everywhere:** hold Home for 2 seconds to go back to the iPod.

## The time

Every system shows the time in your time zone. The install copies your computer's time zone to
`iOS/timezone` on the iPod (for example `Europe/London`), so you can edit that file if you want
a different one.

## Before you start

- **iPod:** a nano 7G with NanoApps, installed with
  [NanoApps' own steps](https://github.com/nfzerox/NanoApps#download-and-install-nanoapps) or
  with [nano7kit](https://github.com/Shimku/nano7kit). I tested on one Mid-2015 model that also
  has iOSOniPodNano. Its disk can be Windows-formatted (FAT32) or Mac-formatted (HFS+); I've
  tested HFS+ only in the emulator. Mac OS X needs FAT32 for now.
- **A Mac or Linux:** the kit builds the Android, Firefox OS, Sailfish, webOS, postmarketOS and
  Mac OS X images on your computer from Google's, Mozilla's, Jolla's, Palm's and postmarketOS's own
  downloads and the Internet Archive's copy of Mac OS X 10.1, and checks each one against a known
  SHA-256. None of their files are in this repo or the kit. Mac OS X also builds QEMU for your
  computer, so it needs glib, pixman, ninja and pkg-config (on a Mac, from Homebrew). TempleOS is public domain, so its image comes in the kit. On Linux you need `python3` and `curl`, plus a
  C compiler, `make` and zlib's headers for the image tools. I tested the Linux install on Ubuntu
  22.04 and 24.04 (x64 and arm64) with a FAT32 disk standing in for the iPod, and the images came
  out identical to the Mac ones. Actual process has not been done on Linux end-to-end, but it should work. NanoApps
  installs from Linux with its own `./start`.
- **Risk:** the kit only copies files to the iPod in Disk Mode. It saves every file it replaces
  and can undo the copy. While a tile's system runs, the iPod's disk is read-only and changes
  stay in RAM until the next start (apart from Android's save files, if you turn saving on). This is a hobby project tested on one iPod. Earlier
  iOSOniPodNano releases left a few 2012 nanos stuck on the Apple logo; that is fixed in its
  current release, and its `./start unbrick` recovers such an iPod.

## Install

Download `OSoniPodNano-1.3.tar` from [Releases](https://github.com/Shimku/OSoniPodNano/releases)
and follow `START-HERE.txt` inside. It's all Terminal commands. Each part has its own copy
script with `--check` and `--undo`, so you can install only the parts you want and take any of
them off again. To pick tiles, run `copy-os-tiles.sh --only android,chat`.

## Known limits

- Android 5.0 is slow: about 10 minutes to its home screen and a minute or so to open an app. Its
  Browser doesn't open, and neither do apps that show web pages inside them, such as OpenSudoku:
  the image leaves out Chromium's WebView.
- Android 4.4: Play (Menu) opens no menus.
- Android 4.4 and 5.0: Frozen Bubble draws a box around each bubble, because they drop the
  transparency of GIF pictures.
- webOS has no on-screen keyboard (webOS 1.4 used the Pixi's keys), and Sailfish has no sound.
- No Wi-Fi or mobile data; the nano has neither. Bluetooth is in the kernel but untested.
- Sound comes through the headphone socket (the nano has no speaker), kept at a quiet level.
- Android, Firefox OS and Sailfish ignore the USB log (an empty `iOS/usblog` file): Android froze
  with it on and I haven't found out why yet.
- TempleOS's games are too slow to really play, and God's Bible passage (Shift F7) takes minutes.
- Firefox OS's Clock app doesn't open.
- postmarketOS is its console only, with no graphical desktop.
- Mac OS X has no sound, no network and no saving, and an app takes minutes to open the first time.
- The screen stays on while Android runs.
- Saving is for Android 1.6 to 4.4 only. Sailfish, webOS and Android 5.0 start fresh each time.

## Contributing

All contributions are welcome, and you don't need an iPod to start, as NanoEmu runs every tile
on a Mac (see [BUILDING.md](BUILDING.md)). Good places to start:

- Android 5.0's speed (it spends most of its start waiting for flash)
- Apps drawing themselves on the GPU (Android's hwui), not just the screen and games
- Saving for Sailfish, webOS and Android 5.0
- An on-screen keyboard for webOS, and menus on Android 4.4
- Bluetooth headphones and keyboards
- Building the images on Windows
- TempleOS's speed (QEMU's x86 translation on the iPod's CPU)
- Mac OS X's speed: a PowerPC to ARM translator that uses the iPod's own MMU instead of QEMU's
  software one

Open an issue or a pull request, or come and talk in the
[iOS and NanoApps Discord](https://discord.gg/Er3KJwaCMg).

## Build it yourself

You don't need to build anything to use OSoniPodNano, since the download in Releases has it
all. If you want to change it, [BUILDING.md](BUILDING.md) lists the tools, how to build the kernel
and the kits,
and how to run each tile in NanoEmu with the two fixes in `emu/` that make it behave like the
real iPod.

## Credits

OSoniPodNano is built on the work of these people and projects:

- [nfzerox](https://github.com/nfzerox): [NanoApps](https://github.com/nfzerox/NanoApps) and
  [iOSOniPodNano](https://github.com/nfzerox/iOSOniPodNano). None of this would be possible
  without his work! The tiles are NanoApps apps, and they start Linux the same way iOSOniPodNano
  starts iOS.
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
  webOS (and the Internet Archive for keeping its Doctor), Linux, BusyBox, musl, Mesa and Qt.
- Terry A. Davis for TempleOS (public domain), and [QEMU](https://www.qemu.org), whose PC runs it.
- Apple for Mac OS X, the Internet Archive for keeping a copy of it, and QEMU's PowerPC Mac with
  [OpenBIOS](https://github.com/openbios/openbios) and
  [QemuMacDrivers](https://github.com/ozbenh/QemuMacDrivers).
- Mozilla for Firefox OS (Gecko and Gaia), and the [postmarketOS](https://postmarketos.org) and
  [Alpine Linux](https://alpinelinux.org) projects, including buffyboard.
- The authors of Frozen Bubble, OpenSudoku and Blockinger, via
  [F-Droid's archive](https://f-droid.org/archive/).

Built with [Cursor](https://cursor.com) and [Claude Code](https://claude.com/claude-code).

## Licence

Each source file says its licence on an SPDX-License-Identifier line. That's MIT
([LICENSE](LICENSE)) or GPL-2.0 for the kernel drivers and anything else built into the Linux
kernel or based on GPL programs (text in [LICENSES](LICENSES)). Files without that line are MIT,
except the patches to other projects (`*.patch`), which take those projects' licences.
`vendor/iOSOniPodNano/` and `nanoapps/` keep nfzerox's MIT licence. `android/files/wallpaper-5.0.jpg`
is the Android 5.0 wallpaper for the Nexus phones from the Android Open Source Project
(device/moto/shamu, Apache-2.0, text in [LICENSES/Apache-2.0.txt](LICENSES/Apache-2.0.txt)),
made smaller for the iPod. `pmos/rootfs/usr/bin/buffyboard` is postmarketOS's buffyboard, built
again by `pmos/buffyboard/` with a smaller font (GPL-3.0, text in
[LICENSES/GPL-3.0.txt](LICENSES/GPL-3.0.txt)).
