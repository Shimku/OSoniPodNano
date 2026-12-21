#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""make-macosx-image.py: Mac OS X 10.1 made ready for the iPod, on this computer,
from the Internet Archive's copy of it (item mac-ospuma, MacOSPuma.img: a
PowerPC Mac's disk with 10.1, build 5G64, installed; none of Apple's files
are in OSoniPodNano). The download stays as it is; every change goes into a
second disk on top of it (disk.qcow2), and then the running Mac is saved:

1. On the disk, before the Mac first starts (qemu-io): the pointer's code
   (IOHIDSystem.kext's relativePointerEvent) sends each move on at once,
   one pixel a count, instead of holding it for the next screen refresh;
   the menus' fade, the chosen item's blink and the windows' zoom outlines
   (HIToolbox) are off, since the Mac's clock runs six times slower on the
   iPod. Every word is checked before it is changed.
2. Single-user mode (a root shell at boot): eleven start-up services the
   iPod has no use for (NFS, Sendmail, Cron, Apache, AppleShare, NetworkTime,
   Accounting, CrashReporter, AppleTalk, IPServices, SSH) moved aside; the
   kext cache moved aside, so the kernel loads the pointer's code from the
   patched file; the computer named "Mac OS X on iPod nano"; the dead
   "Desktop (Mac OS 9)" alias removed; the mouse's acceleration and the
   Dock's launch animation off, the Scale effect.
3. The Mac at the iPod's shape (1080 x 600), its RAM in a file: the disk
   named Macintosh HD; Energy Saver never sleeps; the screen saver never
   starts; System Preferences opened and hidden (it shows in seconds then);
   each menu, a Finder window, Applications and the right-click menu
   opened once; the pointer in the top left corner; then saved running
   (QEMU's migration, the RAM left in ram.img).

  python3 make-macosx-image.py HOST_QEMU FIRMWARE_DIR MacOSPuma.img OUT_DIR

HOST_QEMU: qemu-system-ppc built for this computer by build-qemu-ppc.sh
(OUT/host), with qemu-img and qemu-io next to it; FIRMWARE_DIR: the iPod
build's folder (openbios-ppc, the 1080 x 600 qemu_vga.ndrv). OUT_DIR gets
the saved Mac for make-macosx-kit.sh: ram.img, dev.state, disk.qcow2 (on
cheetah.qcow2, the download's name on the iPod), machine.txt,
cuda-ring.txt, and empty kernel-patches.txt and disk-patches.txt (their
changes are in the disk already). Its work folder (OUT_DIR/work) keeps
each step's screenshots, for when a step stops.
"""
import hashlib, mmap, os, re, shutil, struct, subprocess, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from macdrive import Mac

SHA1 = "54d7c82fba0e9e4051e1ad45c7c2d277447c5276"	# archive.org's own, for MacOSPuma.img
SIZE = 1109000192
# disk offset, the word there, the word it becomes (MacOSPuma.img's layout: the
# files are where the download has them, and nothing here moves them)
DISK_PATCHES = [
    # IOHIDSystem::relativePointerEvent (the kext at 0x6aa7da0): past the hold, past the rescale
    (0x6aa7f14, "8001003c", "48000054"),
    (0x6aa7fb4, "40800034", "48000034"),
    # HIToolbox (from 0xcf19000): FadeMenuWindows and FlashFeedback return at once,
    # ZoomEngine returns 0 at once
    (0xcf75ac8, "7c0802a6", "4e800020"),
    (0xcf9bf1c, "7c0802a6", "4e800020"),
    (0xd105d68, "7c0802a6", "38600000"),
    (0xd105d6c, "bde1ffbc", "4e800020"),
]
SERVICES = "NFS Sendmail Cron Apache AppleShare NetworkTime Accounting CrashReporter AppleTalk IPServices SSH"
NAME = "Mac OS X on iPod nano"
CUDA_VT, CUDA_IN = 0x22d71c, 0x108			# mach_kernel 5G64's __vt_9AppleCuda; its ring's index
MACHINE = "-M mac99,via=cuda,usb=off,memory-backend=ppc_core99.ram -m 128 -nic none -g 1080x600x16"


def stop(msg):
    print("STOPPED: " + msg)
    sys.exit(1)


def say(msg):
    print("make-macosx-image: " + msg, flush=True)


def tool(name):
    p = os.path.join(os.path.dirname(QEMU), name)
    return p if os.path.exists(p) else (shutil.which(name) or stop("no %s next to %s or on the PATH" % (name, QEMU)))


def io(img, *cmds, write=False):
    args = [tool("qemu-io"), "-f", "qcow2"] + ([] if write else ["-r"])
    for c in cmds:
        args += ["-c", c]
    return subprocess.run(args + [img], capture_output=True, text=True, check=True).stdout


def word(img, off):
    return "".join(re.findall(r"^[0-9a-f]+:\s+((?:[0-9a-f]{2} ){4})", io(img, "read -v %d 4" % off), re.M)).replace(" ", "")


def check_download(path):
    if os.environ.get("MACOSX_TEST_BASE"):		# tests only: another copy of the same disk
        return
    say("checking %s" % path)
    if os.path.getsize(path) != SIZE:
        stop("%s is %d bytes, not the Internet Archive's %d" % (path, os.path.getsize(path), SIZE))
    h = hashlib.sha1()
    with open(path, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    if h.hexdigest() != SHA1:
        stop("%s is not the Internet Archive's MacOSPuma.img (SHA-1 %s)" % (path, h.hexdigest()))


def disk_patches(disk):
    say("the pointer's code and the menus' animations, on the disk")
    for off, old, new in DISK_PATCHES:
        if word(disk, off) != old:
            stop("the disk has %s at 0x%x, not %s: not the Mac OS X this knows" % (word(disk, off), off, old))
    for off, old, new in DISK_PATCHES:
        p = os.path.join(WORK, "w.bin")
        open(p, "wb").write(bytes.fromhex(new))
        io(disk, "write -s %s %d 4" % (p, off), write=True)
        if word(disk, off) != new:
            stop("the disk did not take the word at 0x%x" % off)


def single_user(disk):
    say("single-user mode: the start-up services, the kext cache, the name, the settings")
    m = Mac(QEMU, FW, os.path.join(WORK, "1-single-user"),
            ["-M", "mac99,via=cuda,usb=off", "-m", "128", "-nic", "none", "-g", "800x600x8",
             "-drive", "file=%s,format=qcow2,media=disk" % disk, "-boot", "c", "-prom-env", "boot-args=-s"])
    time.sleep(45)
    m.settle(quiet=10, most=240)
    m.con_learn()
    P = "/Users/fbob/Library/Preferences"
    steps = [
        ("/sbin/fsck -y", None),
        ("/sbin/mount -uw /", None),
        ("cd /System/Library/StartupItems && mkdir -p ../StartupItems.off && for i in %s; do [ -d $i ] && mv $i ../StartupItems.off/; done; "
         "ls ../StartupItems.off | wc -l" % SERVICES, r"^\s*11$"),
        ("cd /; [ -f /System/Library/Extensions.mkext ] && mv /System/Library/Extensions.mkext /System/Library/Extensions.mkext.off; "
         "ls /System/Library | grep -c mkext.off", r"^1$"),
        ("sed 's/<string>memebigboy.*Computer<.string>/<string>%s<\\/string>/' /var/db/SystemConfiguration/preferences.xml > /tmp/p && "
         "cat /tmp/p > /var/db/SystemConfiguration/preferences.xml && grep -c '%s' /var/db/SystemConfiguration/preferences.xml" % (NAME, NAME), r"^1$"),
        ("rm -f \"/Users/fbob/Desktop/Desktop (Mac OS 9)\"; ls /Users/fbob/Desktop | wc -l", r"^\s*0$"),
        ("defaults write %s/.GlobalPreferences com.apple.mouse.scaling -1 && defaults write %s/com.apple.dock launchanim -bool false && "
         "defaults write %s/com.apple.dock mineffect scale && chown 501:20 %s/.GlobalPreferences.plist %s/com.apple.dock.plist && "
         "defaults read %s/.GlobalPreferences com.apple.mouse.scaling" % (P, P, P, P, P, P), r"^-1$"),
        ("sync; sync", None),
    ]
    for i, (line, want) in enumerate(steps):
        mark = "STEP%dDONE" % i
        ls = m.con_run(line, mark, most=900)
        m.shot("step%d" % i)
        if want:
            out = ls[max(i for i, l in enumerate(ls) if l == mark) - 1]
            if not re.search(want, out):
                m.quit()
                stop("single-user step %d said %r, not %s: %s" % (i, out, want, line))
    m.type("halt\n")
    try:
        m.p.wait(timeout=120)			# the Mac powers off
    except subprocess.TimeoutExpired:
        pass
    m.quit()


def pointer_at(m, x, y):
    """the pointer goes where it is sent, one pixel a count (Mac OS X's acceleration off)"""
    m.move(x, y)
    time.sleep(1)
    a = m.shot()
    m.move(x + 40, y)
    time.sleep(1)
    b = m.shot()
    bb = a.diff_box(b)
    m.move(x, y)
    return bb is not None and abs(bb[0] - x) <= 12 and abs(bb[2] - (x + 40 + 12)) <= 16


def desktop(disk, ram):
    say("the Mac at the iPod's shape: its settings, a first use, the save")
    w = os.path.join(WORK, "2-desktop")
    with open(ram, "wb") as f:
        f.truncate(128 << 20)
    m = Mac(QEMU, FW, w, ["-M", "mac99,via=cuda,usb=off,memory-backend=ppc_core99.ram", "-m", "128", "-nic", "none", "-g", "1080x600x16",
            "-object", "memory-backend-file,id=ppc_core99.ram,size=128M,mem-path=%s,share=on" % ram,
            "-global", "migration.x-ignore-shared=on", "-drive", "file=%s,format=qcow2,media=disk" % disk,
            "-boot", "c", "-accel", "tcg,tb-size=64"])
    time.sleep(60)
    m.settle(quiet=8, most=300)
    m.shot("a-desktop")
    m.corner()
    if not pointer_at(m, 540, 300):
        m.quit()
        stop("the pointer does not go where it is sent: the mouse setting did not take (see %s)" % w)
    k = m.keys
    k("meta_l", "w"); time.sleep(2)				# the Computer window it opens with
    m.click(1006, 58); time.sleep(2)				# the disk's icon, "Untitled"
    k("ret"); time.sleep(2); m.type("Macintosh HD"); time.sleep(1); k("ret"); time.sleep(4)
    m.shot("b-renamed")
    m.click(14, 10); time.sleep(2)				# the Apple menu: System Preferences
    for _ in range(3):
        k("down"); time.sleep(0.2)
    k("ret")
    m.settle(quiet=5, most=120); m.shot("c-sysprefs")
    m.click(449, 258); m.settle(quiet=4, most=60)		# Energy Saver: all three sliders to Never
    for y, x0 in ((160, 481), (237, 398), (320, 397)):
        m.drag(x0, y, 745, y)
    m.shot("d-energy")
    m.click(276, 80); m.settle(quiet=3, most=60)		# Show All
    m.click(693, 162); m.settle(quiet=4, most=60)		# Screen Saver
    m.click(543, 135); time.sleep(4)			# Activation
    m.click(706, 201); time.sleep(3)			# Never
    m.shot("e-screensaver")
    m.click(276, 85); m.settle(quiet=3, most=60)		# Show All
    k("meta_l", "h"); time.sleep(4)				# System Preferences hidden, running
    m.click(540, 300); time.sleep(1); m.click(700, 380); time.sleep(1)
    for x in (25, 77, 131, 174, 220, 264, 318, 377):	# each of the Finder's menus, opened and closed
        m.click(x, 10); time.sleep(2); m.click(x, 10); time.sleep(1)
    k("meta_l", "n"); time.sleep(4); k("meta_l", "w"); time.sleep(2)		# a Finder window
    k("meta_l", "alt", "a"); time.sleep(5); k("meta_l", "w"); time.sleep(2)	# Applications
    m.click(700, 380, ctrl=True); time.sleep(2); m.click(1000, 460); time.sleep(2)	# the right-click menu
    m.move(0, 0); time.sleep(1)
    m.settle(quiet=5, most=120); m.shot("f-ready")
    say("saving the running Mac")
    m.cmd("migrate-set-capabilities", capabilities=[{"capability": "x-ignore-shared", "state": True}])
    m.cmd("migrate", uri="file:" + os.path.join(OUT, "dev.state"))
    while True:
        st = m.cmd("query-migrate").get("status")
        if st in ("completed", "failed", "cancelled"):
            break
        time.sleep(0.5)
    m.quit()
    if st != "completed":
        stop("the save: " + st)


def ram_checks(ram):
    say("checking the saved RAM")
    b = bytearray(open(ram, "rb").read())
    # the computer's name, should a copy of the old one have stayed (the same length, as when it was done in RAM)
    old = "memebigboy\u2019s Computer"
    for e, new in (("utf-8", "Mac OS\xa0X on iPod\xa0nano"), ("mac_roman", NAME), ("utf-16-be", NAME)):
        o, n = old.encode(e), new.encode(e)
        assert len(o) == len(n)
        b = b.replace(o, n)
    # the AppleCuda object: its vtable, both indexes of its ring under 8
    vt, cand, i = struct.pack(">I", CUDA_VT), [], b.find(struct.pack(">I", CUDA_VT))
    while i != -1:
        if i % 4 == 0 and i + CUDA_IN + 8 <= len(b) and max(struct.unpack(">II", b[i + CUDA_IN:i + CUDA_IN + 8])) < 8:
            cand.append(i)
        i = b.find(vt, i + 1)
    if len(cand) != 1:
        stop("the Mac's AppleCuda object: %d candidates in the saved RAM, not one" % len(cand))
    open(ram, "wb").write(b)
    return "0x%x:0x%x:0x%x" % (cand[0], CUDA_VT, CUDA_IN)


def main():
    global QEMU, FW, OUT, WORK
    if len(sys.argv) != 5:
        print(__doc__.split("\n\n")[-2])
        sys.exit(2)
    QEMU, FW, SRC, OUT = (os.path.abspath(a) for a in sys.argv[1:5])
    os.makedirs(OUT, exist_ok=True)
    WORK = os.path.join(OUT, "work")
    shutil.rmtree(WORK, ignore_errors=True)
    os.makedirs(WORK)
    check_download(SRC)
    disk = os.path.join(OUT, "disk.qcow2")
    base = os.path.join(OUT, "cheetah.qcow2")		# the download's name on the iPod; a link to it here
    if os.path.lexists(base):
        os.unlink(base)
    os.symlink(SRC, base)
    if os.path.exists(disk):
        os.unlink(disk)
    subprocess.run([tool("qemu-img"), "create", "-q", "-f", "qcow2", "-b", "cheetah.qcow2", "-F", "qcow2", disk], cwd=OUT, check=True)
    disk_patches(disk)
    single_user(disk)
    ram = os.path.join(OUT, "ram.img")
    desktop(disk, ram)
    ring = ram_checks(ram)
    open(os.path.join(OUT, "cuda-ring.txt"), "w").write(ring + "\n")
    open(os.path.join(OUT, "machine.txt"), "w").write(MACHINE + "\n")
    for n in ("kernel-patches.txt", "disk-patches.txt"):
        open(os.path.join(OUT, n), "w").write("# none: make-macosx-image.py patched the disk before the Mac started\n")
    say("%s: ram.img, dev.state, disk.qcow2 (on cheetah.qcow2 = %s), AppleCuda at %s" % (OUT, SRC, ring.split(":")[0]))


if __name__ == "__main__":
    main()
