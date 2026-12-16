TempleOS 5.03 on the iPod nano 7G (experimental)

Terry A. Davis's own TempleOS, its CD unchanged, in a 64-bit PC that
QEMU 9.2.4 makes on the iPod's ARM CPU (there is no ARM TempleOS). It has
its own Home tile (TempleOS), and the Linux tile's shell starts it too
("templeos"). On the iPod's side: its screen, touch as the mouse, and a
PC keyboard on the screen that hides and comes back.

templeos-5 since templeos-4: the same TempleOS, saved PC and games; only
QEMU was built again, so that it no longer carries the build computer's
folder names in its messages. Nothing else changed.

templeos-4 since templeos-3 (on the iPod, 15 Dec: 5 to 8 frames a second,
typing fine, but the personal menu stayed white and #include of a game
did nothing):
- Games ready to play: TempleOS's start screen lists 14 of Terry's (the
  personal menu's, less Talons, whose 34 MB map is more than this PC
  has); tap one, or type its name and ; (FlapBat;). Each was compiled
  once, before the machine was saved, so it starts at once (on the iPod
  an #include compiled for minutes, and at the command line it went on
  only one statement per Enter). Shift Esc ends a game (some show a
  message first: space closes it); then the list shows again, and Games;
  shows it any time. They are slow on the iPod: FlapBat, the lightest,
  drew 20 frames a second in the emulator (about 2 on the iPod, which
  draws TempleOS's empty screen 5 to 8 times a second); the 3D ones
  (Varoom, CastleFrankenstein, ZoneOut) and BlackDiamond 6 to 10 (well
  under 1 on the iPod): each frame is TempleOS's own drawing code,
  translated from x86.
- Sprites, the personal menu's pictures and most games no longer stop:
  TempleOS's flood fill took a 29 MB block each time it filled, and in
  this 96 MB PC there often was none (an error in its window manager,
  the window left white). It now takes what it needs.
- The terminal comes back: Shift Esc at the command line ended the only
  one (a blue screen was left); now a new one opens by itself.
- The menus: TempleOS opens a menu item only while the button is held
  from the menu bar down to the item. With the trackpad: pointer on the
  menu bar, hold still half a second, slide down to the item, let go. Or
  win, the arrows, win again.

templeos-3 since templeos-2: on the iPod (14 Dec) templeos-2 stayed up but
drew 1 frame a second, its CPU at 99%, and a typed letter took 20-30 s to
show. TempleOS's own profiler found where its time went: each frame it
copies its 640 x 480 screen to the video card in x86 code (79% of its
time, one loop of it alone 64%), and its AutoComplete searched its whole
word list after every key. Now:
- QEMU does the screen copy and draws TempleOS's text layer, in the
  iPod's own code instead of translated x86, with exactly TempleOS's
  pixels (compared pixel by pixel). TempleOS still draws its windows,
  graphics, pointer and menus itself.
- AutoComplete is off (AutoComplete(ON); brings it back).
- One terminal fills the screen, instead of two side by side plus
  AutoComplete's window.
- The blue background's task list is printed only when some of it shows.
- QEMU itself: no more translating and throwing away code all the time,
  and TempleOS's clock no longer slows when it is idle.
In the emulator, with the same iPod CPU: 29-30 frames a second (TempleOS's
own maximum is 30; it was 8), each frame a twelfth of the iPod's work it
was. On the iPod itself, which ran 8 times slower than the emulator, expect
around 10. All 20 checks pass.

Everything here runs the same on a Mac and on Linux (POSIX sh and
python3; the commands below with "sh").


WHAT IS IN THIS KIT

- iPod/TempleOS/templeos.sqfs: the image (39 MB). QEMU built for the
  iPod with our display and keyboard, its PC's firmware, TempleOS 5.03's
  CD, and that PC saved at TempleOS's command line, so it starts in
  seconds rather than minutes (TempleOS compiles much of itself as it
  starts from its CD).
- iPod/TempleOS/templeos.sh: our start script.
- iPod/Apps/TempleOS.nanoapp: TempleOS's Home tile (NanoApps, MIT).
- copy-templeos.sh: copies these to the iPod. Plain file copies;
  everything it replaces is saved first.
- SOURCES.txt, LICENSES/, src/: where everything comes from, the licence
  texts, our changes (src/templeos/ builds QEMU and the image again).

The Linux that starts TempleOS (its tile's start, sound through Linux's
/dev/dsp) is the OS tiles kit's, named in tiles-NAME.txt: copy that kit
first. This kit has no linux.bin.


COPY (iPod in Disk Mode)

If you use nano7kit, back up first (./start nabase backup).

    sh copy-templeos.sh --check
    sh copy-templeos.sh                     (ends with TEMPLEOS_COPY_OK)

then eject the iPod: sh eject-ipod.sh (a Mac or Linux), or Finder, or
your file manager. copy-templeos.sh finds the iPod where nano7kit's
backup found it, else under /Volumes, /media, /run/media or /mnt;
IPOD_VOLUME=/path/to/it sh copy-templeos.sh names it.

To take it off again:

    sh copy-templeos.sh --undo


USING IT

Tap the TempleOS tile on the iPod's Home Screen. "Starting TempleOS"
shows until TempleOS's screen appears. Or open the Linux tile and type

    templeos

Hold the iPod on its side, Home on the right. Nothing is written to the
iPod: what you do in TempleOS lives in its memory and is gone when the
iPod restarts.

The buttons:
- Home or Power (a short press): hide the keyboard, bring it back
- Volume + and -: zoom (double, one to one, full width, the whole screen)
- Play/Pause: Enter
- Hold Home 2 seconds: back to the iPod (it restarts)

Touch is TempleOS's mouse, like a laptop's trackpad (TempleOS's links,
menus and window buttons are a millimetre tall, too small to hit with a
fingertip):
- slide a finger anywhere: the pointer moves as far, beside your finger,
  not under it; a ring shows where it is
- tap anywhere: click where the pointer is
- hold still half a second, then let go: the right button
- hold still half a second, then slide: drag (the ring turns blue)
- the view follows the pointer, and a finger kept at the screen's edge
  keeps it going
The mode key on the fn layer changes this: pad (the trackpad), tap (a tap
clicks where it lands, a drag drags) and pan (a drag moves the view).

The keyboard is a PC's, US layout:
- shft, ctrl, alt: tap once for the next key only, twice to keep it (shft
  twice: capitals), a third time to let go
- win: TempleOS's pull-down menu. Tap it, the menu stays while it is lit;
  the arrows move in it; tap win again to choose
- fn: the second layer, F1 to F12, the symbols, ins, del, home, end, pgup,
  pgdn, z- z+ (zoom) and mode; abc goes back
- hide: hides it (or Home or Power); the small "kb" tab at the bottom
  right brings it back
- the key you hold shows larger above your finger; held keys repeat

One to one, TempleOS's text is a millimetre tall; double, two. The view
follows what you type, and the pointer. Full width shrinks TempleOS's
screen to the iPod's width; the whole screen shows all of it (best with
the keyboard hidden).

Some things to try: a game from the start screen's list (or its name and
;), Dir; (Enter), Beep;, the Help & Index link at the top of TempleOS's
screen, F1 (help), F7 (God Word: a word from God at the cursor), and the
Ctrl M menu (its pictures take a while to draw).
Shift Esc at the command line (or File, Abort) ends the terminal; a new
one opens by itself, with the games list. ctrl, alt, c stops a program
that will not end.
To close a window: Shift Esc. TempleOS's Esc saves and closes, and its
files are on its CD, which cannot be written: Esc then shows red errors
(harmless).


IF IT STOPS, AND HOW FAST IT IS

The reason shows at the bottom of the screen ("TempleOS stopped: ...")
until you hold Home 2 s.

Its log: with the OS tiles kit's USB log (an empty file usblog in the
iPod's iOS folder; start the TempleOS tile, then plug the dock cable in):

    sh ~/nano7-tests/os-tiles-22/mac/nano-usb-log.sh    (saves to ~/nano7-tests/usb-logs/)

It shows each step ("templeos: ..."), QEMU's own messages ("templeos:
qemu: ..."), and how many frames a second TempleOS draws ("nano display:
TempleOS draws ...", 10 s after it starts and then each minute; 29 to 30
in the emulator). TempleOS shows it too, at the top of its screen (FPS). A
screenshot of the iPod's screen, TempleOS's way up (stop nano-usb-log.sh
first: one program at a time on the cable):

    sh ~/nano7-tests/os-tiles-22/mac/nano-shot.sh --sideways

Delete iOS/usblog when you're done.


KNOWN PROBLEMS

- TempleOS's PC is emulated on the iPod's CPU: slower than a PC,
  especially programs that compute a lot (the CPU runs at 684 MHz for it;
  an empty file TempleOS/noboost keeps 342 MHz).
- 96 MB of memory for TempleOS's PC (TempleOS asks for 512 MB): the
  iPod has 57, so what is not in use goes into compressed swap. With 48
  it started, but ran out at its personal menu (Ctrl M) and stopped in
  its debugger. In the emulator about 40 MB is in the swap.
- Nothing is saved: TempleOS's drives are its CD and its RAM.
- No network, no hard drive; sound is TempleOS's PC speaker only.


TIME (why the machine counts instructions)

TempleOS counts its time in its timer's 1000 interrupts a second. QEMU
normally fires that timer from its main loop, and the iPod's Linux wakes
a sleeping program at best every 10 ms, so most of the interrupts were
lost: TempleOS's clock ran about 8 times slow in the emulator (a 0.5 s
Beep lasted 4 s, a key took up to 1.4 s to show). The machine now runs
with QEMU's instruction counting (-icount shift=auto): the timer fires at
its exact instruction, and QEMU sets how much time an instruction counts
for so TempleOS keeps time with the iPod's clock (a key shows in 0.1 to
0.25 s in the emulator). When TempleOS is idle QEMU's clock still waits
for the iPod's 10 ms wake-ups; the timer's ticks it passed are now given
to TempleOS one after another (templeos-2 lost them: TempleOS's clock and
frames slowed whenever it had little to do).
