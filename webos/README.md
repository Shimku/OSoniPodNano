# webOS 1.4.5 on the iPod nano 7G (experimental)

Palm's own webOS 1.4.5 for the Pixi Plus (2010), unchanged, run from its
own Home tile (NanoApps' webOS.nanoapp; linux.bin's PID 1 target `webos`)
or the Linux tile's shell: LunaSysMgr (card view, launcher, lock screen, status bar), its
web apps and services. The phone's root file system comes from Palm's
webOS Doctor kept by the Internet Archive and is made into a squashfs
image on the user's computer, a Mac or Linux (`mkwebos.py`); none of Palm's files are in this
repository or a kit.

## Why it can run
The Pixi Plus: an ARMv6 phone with a 320 x 400 screen. webOS 1.4's userland is ARMv6 soft-float (glibc 2.5, no NEON), which the
nano's Cortex-A5 runs as it is. Its UI is Piranha, a software renderer
drawing straight into /dev/fb0 (no GPU needed). Memory is the limit: the
nano has 57 MB, so only Phone is started with it and nothing is kept
alive, and swap is 80 MB of zstd.

## What `webos.sh` does (each found in NanoEmu)
- chroot: the image read-only, an overlay in RAM, /proc, /dev, and /sys
  built from the real folders plus Palm's files: the display state, the
  low-memory levels and a battery gauge.
- System V IPC in the kernel (android.config): LunaSysMgr, Piranha,
  PmLogLib and WebKit use shared memory and semaphores.
- Hostname `qemux86`: webOS's own jobs take it for Palm's emulator.
- Battery: powerd reads the gauge at /sys/devices/w1_bus_master1/SLAVE/get*
  and runs with `-b` (fake battery); without it the battery was empty and
  webOS showed "Low Battery" and turned the display off.
- Low-memory levels: LunaSysMgr reads four numbers ("%d,%d,%d,%d") from
  /sys/module/lowmemnotify/parameters/thresholds_enter; the third is its
  limit for opening an app (with a lone 0 every app was refused: "Sorry,
  Too Many Cards").
- The screen: webOS is laid out for 320 pixels across (at 240 its dock ran
  off the edge). LunaSysMgr is started with `LD_PRELOAD=fbshim.so`, which
  gives Piranha a 320 x 576 framebuffer that is a RAM file (two buffers
  and a header page); `fbscale` shows it at 3/4 on the iPod's 240 x 432
  (4 x 4 pixels to 3 x 3, area average).
- Frames: Piranha (libPiranha's PLinuxFb, pan mode with two buffers)
  draws each frame into the buffer not shown, pans to it
  (FBIOPAN_DISPLAY), then has the Pixi's data mover (`/dev/msm_adm`,
  ioctl 0x40044b01: source then destination, each as rows, pixels a row,
  bytes a row, offset, format) copy the changed part onto the other
  buffer, so both hold the frame and only changes are drawn next. With
  `/dev/msm_adm` a link to /dev/null the copies never happened (up to
  webos-3: card trails, cut menus, typed digits seen late, flicker; seen
  on the iPod). `fbshim` does the copy. It also takes every open of
  /dev/fb0 as the same screen: LunaSysMgr opens it a second time after
  Piranha, and up to webos-4 that closed Piranha's, so all its later pans
  failed and fbscale kept showing one buffer, every other frame the one
  Piranha was drawing into (half-drawn frames on the iPod, where drawing
  is slow: the empty launcher with grey lines, the jitter, things drawn
  line by line; NanoEmu, 10 Dec: 2 opens, 1 pan in a whole run before,
  a pan per frame after). At each pan `fbshim` marks the 4-row bands that
  changed in the header and wakes `fbscale` (a futex on the frame count),
  which shows exactly those (each from its first to last changed pixel)
  and sleeps until the next frame; a whole-screen compare four times a
  second (once a second when still) is only a safety net, and finds
  nothing in NanoEmu. webos-4's fbscale compared the whole screen every
  25 ms (1.5 MB read each time): in NanoEmu at a set speed it took 15 %
  of the CPU while webOS started and 5 % when still, now 9 % and 0.5 %.
- The Pixi's LED chip (the light under the gesture area, /dev/lp8501,
  LunaSysMgr's CoreNaviLeds): the iPod has none. Its open failed, and
  from the first app that got the focus on, LunaSysMgr's LED thread asked
  "are the LED engines done?" (ioctl 8) without end, its status word never
  set: 97 % of the CPU (NanoEmu, 10 Dec: found by sampling the CPU's pc
  over NanoEmu's GDB server; on the iPod everything crawled after the
  first app, kit-20 and kit-22). `fbshim` opens it as /dev/null and
  answers "all done": with Calculator open LunaSysMgr now takes 1 %.
- The time zone: the iPod's `iOS/timezone` (one line, an IANA name such
  as Europe/London; the OS tiles kit writes it from the computer's zone,
  and it can be edited) when webOS knows the zone (its
  /usr/palm/ext-timezones.json and a zoneinfo file), else UTC. webos.sh
  puts that zone's entry in webOS's default preferences ("timeZone", with
  network time and zone off), which LunaSysService applies at every start
  (/var/luna/preferences/localtime, TZ) before LunaSysMgr starts; webOS
  took Los Angeles before (8 to 9 hours behind London). The kernel's
  clock is UTC: Linux moves it by the zone's offset at the first zone a
  program gives it after boot, which webOS's tzset did (NanoEmu: an hour
  back for London, four on for New York), so webos.sh first gives a zone
  of offset 0 itself (busybox's `hwclock --systz -u`, no clock read).
  NanoEmu: London 00:35 GMT and New York 19:35 EST at 00:35 UTC, the
  clock unmoved; the step takes about 40 ms.
- The CPU: 684 MHz, the iOS port's own switch, as Android and Sailfish
  start (an empty Android/noboost or webOS/noboost keeps 342 MHz, where
  the iPod's own system leaves it). NanoEmu does not model the switch.
- The wallpaper: Palm's is 320 x 480 (the Pre's screen); on 576 rows it
  ended above the dock (Phone's green backdrop and Memos' cork board too:
  webos.sh adds a rule to their style that scales them to cover 320 x 576,
  the middle kept). `mkwebos.py` makes a 320 x 576 copy (scaled to
  cover, centre kept; PNG read and written with Python's standard library)
  that `webos.sh` puts in its place in RAM.
- Input: hidd's Pixi plugins read the Pixi's own chips. `touchhid` sends
  LunaSysMgr what they would, over the same datagram sockets
  (/var/tmp/hidd/*EventSocket, which LunaSysMgr binds): per touch change a
  type 7 event (Palm's finger id: code = the finger's down time in ms,
  value = seconds), ABS_X, ABS_Y (scaled to 320 x 576), BTN_TOUCH and SYN;
  keys as webOS's codes (HostArmPixie::lookupKey): Power is KEY_END, Home
  the centre button (KEY_REPLY, the card view), volume as is; Play/Pause
  is the Back gesture (an event of type 6, code 0: the touch panel plugin
  recognises gestures itself, see HostArm::penEventCallback and
  lookupGesture). webOS's /var/tmp is a link to /tmp, so from outside the
  chroot the sockets are in ROOT/tmp/hidd.
- The dock and the launcher (webos.sh, through webOS's own customization
  files in /usr/lib/luna/customization): the dock Phone, Clock,
  Calculator, Help; the launcher Screen & Lock, Date & Time, Sounds &
  Ringtones, Device Info, Regional Settings. Palm's other apps are hidden
  (`"visible": false` in their appinfo.json, in RAM): Contacts, Email,
  Calendar, Messaging, Memos, Tasks, Photos need Java services (not
  started: they do not fit), the browser, Maps, YouTube, App Catalog,
  Updates, Backup a network, Wi-Fi, Bluetooth, Location, Camera hardware,
  Music, Videos, Doc and PDF View files; on the iPod they loaded for ever
  (kit-22: Calendar, Contacts) and an endless loading card keeps
  LunaSysMgr busy (Calendar: 44 %). NanoEmu: each kept app opens, and
  LunaSysMgr takes 0 to 1 % of the CPU 40 s after.
- No phone, network or encrypted app area: an empty cryptofs, `mountcfs`
  that does nothing, the D-Bus TCP listeners removed (no IPv6 here), the
  big CJK fonts left out (30 MB mapped by every thread).

## Files
| File | What |
|---|---|
| `webos.sh` | the start script (iPod/webOS/webos.sh) |
| `mkwebos.py` | the image from the webOS Doctor, reproducible (fixed times) |
| `make-webos-image.sh` | the step around it on the user's Mac or Linux computer (POSIX sh and python3 -I; tools check, tested-build check) |
| `touchhid.c`, `fbshim.c`, `fbscale.c` | the helpers; `build.sh` builds them |
| `tests/webos_emu.py` | NanoEmu test: start, first screen, dock, Back, launcher, Power |
| (gpu2's `tests/tile_target_emu.py --target webos`) | NanoEmu test: the Home tile's start, no shell |
| `tests/webos_ui_emu.py` | NanoEmu test as a person uses it: the tile (or `--shell`), the launcher, Memos, the card view, Phone, Calendar and Contacts; `--icount 2` for a set speed, `--mon` for memory, CPU and fbscale's counts every 20 s, `--sweep` to open apps one by one |
| `tests/webos_copy_test.sh` | host test of `kit/copy-webos.sh` (`SH=dash` for Ubuntu's sh) |

The kit: `kit/make-webos-kit.sh`, `kit/copy-webos.sh`, `kit/webos-README.txt`.
