Mac OS X 10.1 on the iPod nano 7G (@NAME@)
==========================================

Apple's Mac OS X 10.1 (Puma), the whole system with its Finder, Dock,
menus and System Preferences, on a PowerPC Mac (QEMU's mac99, a G4) that
QEMU makes on the iPod's own CPU. There is no Linux under it: the tile
starts nanokern, OSoniPodNano's own small kernel, which runs QEMU, keeps
the Mac's RAM in a file on the iPod (a page comes from the flash only when
the Mac touches it) and compresses what does not fit. The Mac was saved at
its desktop on your computer, so on the iPod it is there in seconds
instead of booting.

None of Apple's files are in this kit. Step 1 makes Mac OS X on your
computer from the Internet Archive's copy of a Mac's disk with 10.1
installed (https://archive.org/details/mac-ospuma), checked against its
SHA-1 and SHA-256, for your own iPod.

It has its own Home tile (Mac OS X) and its own files: nothing of the other
tiles changes.

Needs: a Mac or Linux computer with a C compiler, glib, pixman, ninja,
pkg-config, curl and python3 (a Mac: xcode-select --install, then brew
install glib pixman ninja pkg-config; Debian, Ubuntu: sudo apt install
build-essential libglib2.0-dev libpixman-1-dev ninja-build pkg-config
python3-venv curl), about 6 GB free on it while step 1 works, and about
1.3 GB free on the iPod.

1. Make Mac OS X (iPod not needed). In Terminal, in this folder:

       sh mac/make-macosx-image.sh --tools
       sh mac/make-macosx-image.sh

   It builds QEMU for your computer (about 3 minutes), downloads Mac OS X
   (1.1 GB from archive.org: often an hour or more; run it again to go on
   where it stopped), then starts the Mac on your computer and sets it up
   the way a person would at its keyboard and mouse, with no window (about
   10 minutes; keep the computer awake). It ends with MACOSX_IMAGE_OK. If it
   stops, its screenshots are in work/state/work.

   What it changes, in a disk of its own on top of the download: the
   pointer moves at once, a pixel a count; menus, blinks and zoom outlines
   do not wait for the Mac's clock; eleven start-up services the iPod has
   no use for are moved aside; the computer is "Mac OS X on iPod nano" and
   the disk Macintosh HD; Energy Saver and the screen saver never start;
   System Preferences is open, hidden. Then the running Mac is saved.

2. Copy it to the iPod (Disk Mode):

       sh copy-macosx.sh --check
       sh copy-macosx.sh

   It ends with MACOSX_COPY_OK.

3. Eject it (sh eject-ipod.sh) and tap the Mac OS X tile. The screen says
   "Mac OS X", then "starting" with a percentage while it reads the saved
   Mac from the flash, then the Mac's desktop. The first time after each
   start the display opens each menu and a window once behind a "getting
   ready" screen, so they are quick when you use them: that takes a few
   minutes on the iPod. (That warm-up can also be saved once, in the iPod
   emulator NanoEmu, so the iPod starts in seconds: OSoniPodNano's
   BUILDING.md, "Mac OS X".)

Using it (held on its side, Home on the right):
- The screen is a trackpad, as on a laptop: slide a finger anywhere and the
  pointer moves with it, slowly for small moves (to hit small things),
  across the screen with a quick swipe. Lift the finger and slide again to
  go on. A ring shows at once where the pointer is going; the Mac's own
  arrow follows it there, up to a second or so behind on a long swipe.
- Tap anywhere: a click where the pointer is. Two taps on the same spot
  within about 3 seconds: a double click (opens things).
- To drag a window or an icon: slide to put the pointer on the window's
  title bar (the striped strip at its top) or on the icon, and lift. Touch
  again, anywhere, and hold still for half a second until the ring turns
  blue: the button is now held down. Without lifting, slide: the window
  follows, a few seconds behind. Lifting keeps the button held (the ring
  stays blue): slide again to go further. Tap once to let go.
- Hold still until the ring is blue and let go: Control-click, the Mac's
  right-click menu.
- The Mac's screen is the iPod's shape (1080 x 600). Volume + zooms in
  (larger, one to one, double) and the view follows the pointer; Volume -
  zooms back out.
- Home or Power shows and hides the keyboard. On it, cmd is Command, opt
  is Option, ctrl is Control.
- Hold Home for 2 seconds to go back to the iPod.
- Hold Volume - for a second: the iPod's load shows at the top for 12
  seconds (how busy its CPU is, how fast the Mac answers).
- The spinning colour wheel means the Mac is busy. Taps still go through
  and are done in order.
- The Mac's clock runs six times slower than real time: at real time the
  Mac spends all of the iPod's CPU keeping its own clock and timers.
- Each start is the same fresh Mac: nothing is kept, so nothing can break.
- System Preferences is already open, hidden: tap its icon in the Dock
  (the light switch with the apple) and it shows in seconds. Command-H
  hides it again.
- Any other application takes minutes to open the first time, while QEMU
  turns its code into the iPod's.

If it freezes:
- The kernel's 1 ms tick comes as the CPU's fast interrupt, which the
  kernel never blocks: if the kernel stops taking ticks for 5 seconds, the
  screen turns red and says where it stopped. Hold Home for 2 seconds from
  there.
- Holding both Volume buttons shows the kernel's own figures at the bottom
  of the screen after a second; after 4 seconds the iPod restarts, even if
  Home does nothing.
- If neither works, restart the iPod with Home and Power held together.

Not there yet: sound, saving, the network, and an iPod restored on a Mac
(Mac OS Extended): nanokern reads FAT32 only, as the iPod's disk is when
set up on Windows or by iOSOniPodNano's tools.

To take Mac OS X off the iPod: sh copy-macosx.sh --remove (only its own
files go). sh copy-macosx.sh --undo puts back what this copy replaced.
