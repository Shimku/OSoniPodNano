#!/usr/bin/env python3
"""Android started the way the Android Home tile starts it, in NanoEmu, and
what a person can do with it: the tile linux.bin (make android-tile, or
sailfish-tile with --bundle) with the images in Android/ on a test flash
volume.

  tests/android_tile_emu.py REL AOUT QEMU [--level off|bt] [--imgs DIR] [--minutes N] [--quick]
      [--bundle FILE] [--rows] [--slow-installd]

Steps (screenshots in AOUT/tile-test-REL-LEVEL/shots, results in result.json):
 1 The Home tile's start: "android Android/android-REL.sqfs" goes into the
   bundle's boot slot (tests/n7slot.py, as the iOS app does after its CRC
   check), and Linux's PID 1 must go straight to Android with no Linux home.
   --rows instead taps the Linux home's Android row, list and Start (only
   for a launcher built with OS_ROWS=1).
 2 Android boots from the image (times, free memory as in android_emu.py).
 3 Buttons: Play = Menu (a menu opens), Power = Back (it closes),
   Volume + (Android's volume panel and its beep through /dev/eac ->
   eacpipe -> ALSA: the emulator's audio capture must get sound),
   Home = Home.
 4 Apps, each opened by tapping its icon is not scripted (icon places
   differ per release): opened with "am start" from the serial shell, then
   used by touch: Calculator (taps 7 + 8 =), Settings (a swipe), Browser
   (a local page in RAM, no network), the clock app.
 5 Hold Home 2.5 s: the kernel restarts the iPod (the way back).
The flash file must be unchanged afterwards (checked). Pass/fail per step
is printed; screenshots are for a person to look at.
CPU: cortex-a7 with neon=off,vfp-d32=off, as android_emu.py.
"""
import hashlib, json, os, re, socket, struct, subprocess, sys, time, wave

REL, AOUT, Q = sys.argv[1], os.path.abspath(sys.argv[2]), os.path.abspath(sys.argv[3])
opt = lambda k, d: sys.argv[sys.argv.index(k) + 1] if k in sys.argv else d
LV = opt("--level", "off")
IMGS = os.path.abspath(opt("--imgs", AOUT))
MINUTES = float(opt("--minutes", "6"))
QUICK = "--quick" in sys.argv
ROWS = "--rows" in sys.argv
SLOW_INSTALLD = "--slow-installd" in sys.argv   # stage 1 starts installd 12 s late (the 1.6 race)
SLOW_SM = "--slow-sm" in sys.argv               # stage 1 starts servicemanager 8 s late (the binder race)
# --ipod-speed: NanoEmu at about the real iPod's pace, a little slower
# (10 Dec, against the iPod's own times: 2.3's home screen 92 s after power
# on here, about 70 s after the tap on the iPod; 5.0 of android-images-14
# 974 s here, about 13 minutes on the iPod): instructions at 125 million a
# second (-icount shift=3) and each flash page read taking 1 ms of polling
# (NANO7_NAND_READ_US, emu/nanoemu-nand-read-time.patch; an emulator
# without that patch ignores it). Times are then the guest's own (the
# kernel log's), not the Mac's. sleep=off: the guest's clock never follows
# the Mac's, so a busy Mac cannot stall it (with sleep=on, three runs on a
# loaded Mac all ended in a soft lockup panic in the idle task: the guest's
# clock had jumped 100 s while QEMU was not running).
IPOD_SPEED = "--ipod-speed" in sys.argv
# --open NAME=PKG/ACTIVITY,...: also open these (apps from Android/apps,
# put there with --ipod-add) after the stock ones, the same way
OPEN_MORE = [a.split("=", 1) for a in opt("--open", "").split(",") if "=" in a]
if IPOD_SPEED:
    os.environ.setdefault("QEMU_EXTRA", "-icount shift=3,sleep=off")
    os.environ.setdefault("NANO7_NAND_READ_US", "1000")
# --ipod-file NAME (repeatable): an empty Android/NAME on the volume, as a person
# makes one in Finder (console, nosound, boost684, noboost)
IPOD_FILES = [sys.argv[i + 1] for i, a in enumerate(sys.argv) if a == "--ipod-file"]
# --ipod-add SRC=Android/apps/X.apk (repeatable): a file on the volume, as a
# person puts one there in Finder (the apps folder, hide.txt)
IPOD_ADDS = [sys.argv[i + 1] for i, a in enumerate(sys.argv) if a == "--ipod-add"]
# --apps-check +PKG,-PKG: after home, Android has (+) or has not (-) each
# package (its data folder, made by the package manager at every start), and
# stage 1 said what it did with Android/apps and Android/hide.txt
APPS_CHECK = [a for a in opt("--apps-check", "").split(",") if a]
# --save N: saving (android/rootfs/init): the test flash grants N bands as
# the tile's write pool, every block of the volume on the map, and an empty
# data file Android/data-REL.img (android/mkdata.sh); /data must then be on
# it, a line written there must be there at the next start, and nothing
# outside the granted bands may change. --reuse-vol: the next start, on the
# volume as the last run left it (after tests/ftl_remap.py, the iPod's
# restart). Hold Home ends the run, as a person leaves Android.
SAVE = int(opt("--save", "0"))
REUSE = "--reuse-vol" in sys.argv
T = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, T)
import n7slot  # noqa: E402
W = os.path.join(AOUT, "tile-test-%s-%s%s%s%s" % (REL, LV, "-slowinstalld" if SLOW_INSTALLD else "", "-slowsm" if SLOW_SM else "",
                                               "".join("-" + f for f in IPOD_FILES)))
SHOTS = os.path.join(W, "shots")
os.makedirs(SHOTS, exist_ok=True)
CPU = "cortex-a7,neon=off,vfp-d32=off"
R = {"rel": REL, "level": LV, "steps": {}, "mem": []}
# what each release calls its apps (all in the stock SDK images, kept by mkandroid.py;
# the 2.2 image has AlarmClock, DeskClock came with 2.3: run 01:43)
APPS = {
    "calc": "com.android.calculator2/.Calculator",
    "settings": "com.android.settings/.Settings",
    "browser": "com.android.browser/.BrowserActivity",
    "clock": "com.android.alarmclock/.AlarmClock" if REL < "2.3" else "com.android.deskclock/.DeskClock",
}

# Calculator taps (Android's 240 x 432 view): 7, +, 8, =. 2.3: key centres
# read off the screenshot of its Calculator (2.3 run 19:31); the others are
# filled in from their own first screenshot (until then a miss only shows
# in the 11-calc shot, the step does not depend on it).
CALC = {
    "2.3": [(30, 183), (210, 396), (90, 183), (150, 396)],
}


def changed(a, b, limit=4.0):
    """two screenshots differ (mean absolute pixel difference above limit)"""
    from PIL import Image, ImageChops, ImageStat
    try:
        # the bottom 60 rows hold the start status lines (android-hw-diag),
        # which go away 60 s after home: not part of Android's picture
        A, B = Image.open(a).convert("RGB"), Image.open(b).convert("RGB")
        box = (0, 0, A.size[0], A.size[1] - 60)
        d = ImageChops.difference(A.crop(box), B.crop(box))
        return sum(ImageStat.Stat(d).mean) / 3 > limit
    except Exception:
        return False


def say(m):
    print("  " + m, flush=True)


def until(e, name, ok, sec):
    """screenshots every 2 s until ok(shot) or sec seconds: 4.0 under memory
    pressure takes 10 s or more to finish a fade (run 2 Dec: the menu still
    fading 9 s after Back, the volume panel up 19 s after Volume +)"""
    end = time.time() + sec
    while True:
        s = e.shot(name)
        if ok(s) or time.time() > end:
            return s
        time.sleep(2)


def step(k, ok, note=""):
    R["steps"][k] = {"ok": bool(ok), "note": note}
    say("%s %s %s" % ("PASS" if ok else "FAIL", k, note))


imgs = sorted(f for f in os.listdir(IMGS) if re.match(r"android-([0-9.]+|firefoxos)\.sqfs$", f))
if "android-%s.sqfs" % REL not in imgs:
    sys.exit("no android-%s.sqfs in %s" % (REL, IMGS))
d = os.path.join(W, "vol")
mb = int(sum(os.path.getsize(os.path.join(IMGS, f)) for f in imgs) / 1e6) + 40
adds = []
for f in imgs:
    adds += ["--add", os.path.join(IMGS, f) + "=Android/" + f]
if SLOW_INSTALLD:
    empty = os.path.join(W, "test-slowinstalld")
    open(empty, "w").close()
    adds += ["--add", empty + "=Android/test-slowinstalld"]
if SLOW_SM:
    empty = os.path.join(W, "test-slowsm")
    open(empty, "w").close()
    adds += ["--add", empty + "=Android/test-slowsm"]
for f in IPOD_FILES:
    empty = os.path.join(W, "ipod-file-" + f)
    open(empty, "w").close()
    adds += ["--add", empty + "=Android/" + f]
for a in IPOD_ADDS:
    src, dest = a.split("=", 1)
    adds += ["--add", os.path.abspath(src) + "=" + dest]
    mb += os.path.getsize(src) // 1000000 + 1
store = os.path.join(d, "store.bin")
if not (REUSE and os.path.exists(store)):
    extra = []
    if SAVE:
        dimg = os.path.join(W, "data.img")
        subprocess.run(["sh", os.path.join(os.path.dirname(T), "android", "mkdata.sh"), dimg, "64"],
                       check=True, stdout=subprocess.DEVNULL)
        adds += ["--add", dimg + "=Android/data-%s.img" % REL]
        mb += 66
        extra = ["--no-holes", "--pool", str(SAVE)]
        for f in ("pool-history.txt", "marker.txt"):
            if os.path.exists(os.path.join(W, f)):
                os.unlink(os.path.join(W, f))
    subprocess.run([sys.executable, os.path.join(T, "nand_store.py"), d, "--mb", str(mb)] + adds + extra,
                   check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    os.unlink(os.path.join(d, "volume.img"))
sha_before = hashlib.sha256(open(store, "rb").read()).hexdigest()
BEFORE_PAGES = {}
if SAVE:
    import struct as _st0
    _b = open(store, "rb").read()
    for _i in range(len(_b) // (0x80 + 4 * 4096)):
        _h = _st0.unpack_from("<4I", _b, _i * (0x80 + 4 * 4096))
        if _h[0] == 0x4750374E:
            BEFORE_PAGES[(_h[1], _h[2])] = _b[_i * (0x80 + 4 * 4096):(_i + 1) * (0x80 + 4 * 4096)]
    del _b
WAV = os.path.join(W, "audio.wav")


class Emu:
    def __init__(self, bundle):
        self.n = 0
        self.inp, self.log = (os.path.join(W, x) for x in ("in.txt", "log.txt"))
        self.qmp = "/tmp/n7qmp-%d.sock" % os.getpid()   # a Unix socket path may be only 104 bytes on macOS
        open(self.inp, "w").close()
        if os.path.exists(self.qmp):
            os.unlink(self.qmp)
        env = dict(os.environ, NANO7_CTL_FILE=self.inp)
        m = "nano7,entry=0x0a000000,cpsr=0xd3,nand-store=%s,audio-out=%s" % (store, WAV)
        self.t0 = time.time()
        self.p = subprocess.Popen(
            [Q, "-M", m, "-cpu", CPU, "-device", "loader,file=%s,addr=0x0a000000,force-raw=on" % bundle,
             "-device", "loader,file=%s/map.bin,addr=0x0be80000,force-raw=on" % d,
             "-display", "none", "-qmp", "unix:%s,server,nowait" % self.qmp] + os.environ.get("QEMU_EXTRA", "").split(),
            cwd=W, env=env, stdout=open(self.log, "w"), stderr=subprocess.STDOUT)
        for _ in range(100):
            try:
                self.s = socket.socket(socket.AF_UNIX)
                self.s.connect(self.qmp)
                break
            except OSError:
                time.sleep(0.2)
        self.f = self.s.makefile("rw")
        self.f.readline()
        self.cmd("qmp_capabilities")

    def cmd(self, ex, **a):
        self.f.write(json.dumps({"execute": ex, "arguments": a} if a else {"execute": ex}) + "\n")
        self.f.flush()
        while True:
            r = json.loads(self.f.readline())
            if "return" in r or "error" in r:
                return r

    def text(self):
        # the Mac's virus scanner holds a fresh file for a moment (EPERM on this Mac, 4 Dec:
        # two runs ended in a PermissionError here): try again
        for k in range(20):
            try:
                return open(self.log, errors="replace").read()
            except PermissionError:
                time.sleep(0.5)
        return open(self.log, errors="replace").read()

    def t(self):
        return round(time.time() - self.t0, 1)

    def wait(self, pat, sec):
        end = time.time() + sec
        while time.time() < end and self.p.poll() is None:
            if re.search(pat, self.text()):
                return True
            time.sleep(0.5)
        return False

    def wait_from(self, pat, start, sec):
        end = time.time() + sec
        while time.time() < end and self.p.poll() is None:
            if re.search(pat, self.text()[start:]):
                return True
            time.sleep(0.5)
        return False

    def run(self, line, t=60):
        self.n += 1
        mark = "ZZ%dQ" % self.n
        start = len(self.text())
        with open(self.inp, "a") as f:
            f.write("%s%s echo %s\n" % (line, "" if line.rstrip().endswith("&") else ";", mark.replace("Q", "\"\"Q")))
        end = time.time() + t
        while time.time() < end:
            out = self.text()[start:]
            if re.search(r"^%s" % mark, out, re.M):
                return [l for l in out.splitlines() if mark not in l and "ZZ%d" % self.n not in l]
            time.sleep(0.5)
        return None

    def shot(self, name):
        from PIL import Image
        ppm = os.path.join(W, "s.ppm")
        self.cmd("screendump", filename=ppm)
        path = os.path.join(SHOTS, name + ".png")
        Image.open(ppm).save(path)
        os.unlink(ppm)
        return path

    # Linux's view: 432 x 240 sideways (launcher_emu.py's touch())
    def touch(self, vx, vy, down):
        ev = [{"type": "abs", "data": {"axis": "x", "value": int((239 - vy) * 32767 / 239)}},
              {"type": "abs", "data": {"axis": "y", "value": int(vx * 32767 / 431)}}]
        if down is not None:
            ev.append({"type": "btn", "data": {"down": down, "button": "left"}})
        self.cmd("input-send-event", events=ev)

    def tap(self, vx, vy):
        self.touch(vx, vy, True)
        time.sleep(0.2)
        self.touch(vx, vy, False)
        time.sleep(0.5)

    # Android's view: 240 x 432 upright (the panel's own coordinates)
    def ptap(self, px, py, hold=0.15):
        self.touch(py, 239 - px, True)
        time.sleep(hold)
        self.touch(py, 239 - px, False)
        time.sleep(0.6)

    def pswipe(self, x0, y0, x1, y1):
        self.touch(y0, 239 - x0, True)
        time.sleep(0.1)
        for k in range(1, 9):
            self.touch(y0 + (y1 - y0) * k // 8, 239 - (x0 + (x1 - x0) * k // 8), None)
            time.sleep(0.05)
        self.touch(y1, 239 - x1, False)
        time.sleep(0.8)

    def key(self, k, hold=0.3):   # 0.15 s presses were missed under load (garbled emulated PMU reads, 3 Dec)
        self.cmd("input-send-event", events=[{"type": "key", "data": {"down": True, "key": {"type": "qcode", "data": k}}}])
        time.sleep(hold)
        self.cmd("input-send-event", events=[{"type": "key", "data": {"down": False, "key": {"type": "qcode", "data": k}}}])
        time.sleep(0.6)


def mem(e, tag):
    out = e.run("cat /proc/meminfo", 40) or []
    keep = ("MemFree", "MemAvailable", "SwapTotal", "SwapFree")
    v = " ".join(re.sub(r"\s+", " ", l.strip()) for l in out if l.strip().startswith(keep))
    ds = e.run("cat /proc/diskstats; cat /proc/vmstat; cat /sys/block/nanda/nand_stats", 40) or []
    v += " | " + " ".join(re.sub(r"\s+", " ", l.strip()) for l in ds if re.search(r" (nanda|loop0|zram0) |^(pswpin|pswpout|pgmajfault|pgpgin) |^mode \d+ page_reads", l))
    R["mem"].append((tag, e.t(), v))
    say("%s at %.0f s: %s" % (tag, e.t(), v))
    return v


def wav_samples():
    """the capture so far (the emulator writes the WAV header's length only
    when it exits, so the data are read by file size)"""
    import numpy as np
    try:
        d = open(WAV, "rb").read()[44:]
    except OSError:
        return np.zeros(0, dtype="<i2")
    return np.frombuffer(d[:len(d) // 4 * 4], dtype="<i2")


def wav_frames():
    return len(wav_samples()) // 2


def wav_peak(f0):
    """loudest sample after frame f0 (left and right), and the new frames"""
    import numpy as np
    a = wav_samples()[f0 * 2:]
    return (int(np.abs(a.astype(np.int32)).max()) if len(a) else 0), len(a) // 2


def fg(e):
    """the activity on top"""
    # no grep or head in the older Android shells: filter here
    for cmd in ("dumpsys window windows", "dumpsys window"):
        out = e.run(cmd + " 2>/dev/null", 60) or []
        top = " ".join(l.strip() for l in out if "mCurrentFocus" in l or "mFocusedApp" in l)[:160]
        if top:
            return top
    return ""


bundle = os.path.abspath(opt("--bundle", os.path.join(AOUT, "linux-tile.bin" if LV == "off" else "linux-tile-bt.bin")))
if not ROWS:
    # what the Android Home tile does: the image goes into the boot slot
    b = n7slot.write_target(bytearray(open(bundle, "rb").read()), "android Android/android-%s.sqfs" % REL)
    bundle = os.path.join(W, "linux-slot.bin")
    open(bundle, "wb").write(b)
e = Emu(bundle)
try:
    if ROWS:
        ok = e.wait(r"launcher: ready", 60)
        time.sleep(2)
        e.shot("01-linux-home")
        step("linux_home", ok, "launcher ready at %.0f s" % e.t())
        v = e.run("grep MemAvailable /proc/meminfo", 20) or []   # Linux side: busybox grep
        R["linux_free"] = " ".join(l.strip() for l in v if "MemAvailable" in l)
        say("Linux launcher: " + R["linux_free"])
        e.tap(8 + 67, 126 + 24)                       # the Android tile (3rd row, left)
        ok = e.wait(r"android: \d+ image", 15)
        time.sleep(1)
        e.shot("02-android-list")
        m = re.search(r"android: (\d+) image", e.text())
        step("tile_list", ok and m and int(m.group(1)) == len(imgs), "%s image(s) listed, %d on the volume" % (m.group(1) if m else "?", len(imgs)))
        i = imgs.index("android-%s.sqfs" % REL)
        e.tap(200, 30 + i * 26 + 12)
        time.sleep(1)
        e.shot("03-selected")
        e.tap(292 + 66, 190 + 20)                     # Start
        t_start = e.t()
        ok = e.wait(r"android-tile: Android/android-%s\.sqfs" % re.escape(REL), 15)
        time.sleep(0.5)
        e.shot("04-starting")
        step("tile_start", ok, "PID 1 got the image at %.0f s" % e.t())
    else:
        ok = e.wait(r"nano7-boot: Android/android-%s\.sqfs: starting, no Linux home" % re.escape(REL), 60)
        t_start = e.t()
        shim = re.search(r"\[linux-shim\] boot target: (.*)", e.text())
        step("slot_shim", bool(shim) and shim.group(1).strip() == "android Android/android-%s.sqfs" % REL,
             "shim read: %s" % (shim.group(1).strip() if shim else "nothing"))
        time.sleep(0.5)
        e.shot("01-starting")
        step("slot_start", ok and "launcher: ready" not in e.text(),
             "PID 1 went to Android at %.0f s, no Linux home" % e.t())
    if "--fxos" in sys.argv:
        # Firefox OS (firefoxos/fxbuild.sh): no Android launcher to wait for;
        # a screenshot every minute, then --probe-after and the stall dump
        for k in range(int(MINUTES)):
            e.wait(r"this never appears", 60)
            e.shot("fx-%02d-min" % (k + 1))
        # --fx-steps "swipe X0 Y0 X1 Y1;tap X Y;key home|p|spc|up [S];wait S;shot NAME;run CMD":
        # what a person does next, in the panel's own 240 x 432 view
        for st in [x.split() for x in opt("--fx-steps", "").split(";") if x.strip()]:
            say("fx step: %s" % " ".join(st))
            if st[0] == "swipe":
                e.pswipe(*[int(v) for v in st[1:5]])
            elif st[0] == "tap":
                e.ptap(int(st[1]), int(st[2]))
            elif st[0] == "key":            # key NAME [SECONDS held]
                e.key(st[1], float(st[2]) if len(st) > 2 else 0.3)
            elif st[0] == "wait":
                e.wait(r"this never appears", float(st[1]))
            elif st[0] == "shot":
                e.shot("fx-" + st[1])
            elif st[0] == "run":            # run CMD WORDS: in the serial shell, its lines printed
                for l in e.run(" ".join(st[1:]), 60) or []:
                    say("  run: " + l.rstrip()[:200])
        home = False
    else:
        home = e.wait(r"Displayed (activity )?com\.android\.launcher", MINUTES * 60)
    t_home = e.t()
    marks = {}
    txt = e.text()
    for k, pat in (("stage1", "android-stage1: free before"), ("sound", "android-stage1: sound"),
                   ("eacpipe", "eacpipe: ready"), ("system_server", "SystemServer")):
        marks[k] = k in txt or pat in txt
    R["marks"] = marks
    step("android_home", home, "home %.0f s after Start (%.0f s after power on)" % (t_home - t_start, t_home))
    # the guest's own time of the launcher's first frame (the kernel log's
    # stamp on ActivityManager's "Displayed" line): with -icount this is the
    # emulated iPod's time, whatever the Mac's load
    gm = re.search(r"\[ *(\d+\.\d+)\] I/ActivityManager: Displayed (activity )?com\.android\.launcher", e.text())
    if gm:
        R["home_guest_s"] = float(gm.group(1))
        say("launcher's first frame at %.0f s of the guest's time (after power on)" % R["home_guest_s"])
    if SAVE:
        txt = e.text()
        said = re.findall(r"android-stage1: (saving: [^\n]*)", txt)
        out = e.run("cat /proc/mounts", 60) or []
        on = any(" /data ext4 " in l for l in out)
        step("save_data_mounted", on, "%s | %s" % (" / ".join(said)[:160], [l.strip() for l in out if " /data " in l][:1]))
        mk = os.path.join(W, "marker.txt")
        if REUSE and os.path.exists(mk):
            want = open(mk).read().strip()
            got = " ".join(l.strip() for l in (e.run("cat /data/local/tmp/nano7-test.txt", 60) or []) if l.strip().startswith("nano7-saved"))
            step("save_kept", got == want, "the line written at the last start: %s (now: %s)" % (want, got or "nothing"))
        line = "nano7-saved-%d" % int(time.time())
        # written without a sync: the Home-hold restart must save it
        e.run("echo %s > /data/local/tmp/nano7-test.txt" % line, 60)
        open(mk, "w").write(line + "\n")
        st = " ".join(l.strip() for l in (e.run("cat /sys/block/nandsave/save_stats", 60) or []) if l.strip())
        say("save stats at home: %s" % st[:200])
        R["save_stats_home"] = st
    # --probe-after S CMD: wait S seconds after home, run CMD in the console, print its output (looking into things)
    if "--probe-after" in sys.argv:
        i = sys.argv.index("--probe-after")
        time.sleep(float(sys.argv[i + 1]))
        for l in e.run(sys.argv[i + 2], 300) or []:
            print("  probe:", l.rstrip()[:200])
    if not home:
        # what is everything waiting on (2.2 run 20:15 stalled on
        # "MountService: Waiting too long for mReady", vold not answering)
        out = e.run("for p in /proc/[0-9]*; do echo \"ps: ${p#/proc/} $(cat $p/cmdline) $(cat $p/wchan) $(cat $p/stat)\"; done", 90) or []
        R["stall_ps"] = [l.strip()[:200] for l in out if l.startswith("ps: ")]
        for l in R["stall_ps"]:
            if any(k in l for k in ("vold", "system_server", "zygote", "servicemanager", "mediaserver")):
                print("  stall:", l[:160])
        # the kernel stack and system call of the start-up processes (a 2.3
        # run at 58 MB stalled with servicemanager never the binder context
        # manager and 10 s of kernel time: where is it?)
        out = e.run("for p in /proc/[0-9]*; do case \"$(cat $p/cmdline 2>/dev/null)\" in "
                    "*servicemanager*|*mediaserver*|*surfaceflinger*|system_server*) "
                    "echo \"stack: ${p#/proc/} $(cat $p/cmdline) syscall $(cat $p/syscall 2>/dev/null)\"; "
                    "cat $p/stack 2>/dev/null | while read l; do echo \"stack: ${p#/proc/}   $l\"; done;; esac; done", 90) or []
        R["stall_stacks"] = [l.strip()[:200] for l in out if l.startswith("stack: ")]
        for l in R["stall_stacks"]:
            print("  ", l[:180])
        raise SystemExit
    time.sleep(20)
    e.shot("05-android-home")
    mem(e, "home")
    out = e.run("ls -l /dev/eac", 30) or []
    step("sound_bridge", marks["eacpipe"] and any("/eac" in l for l in out),
         " | ".join(l.strip() for l in out if l.strip())[:120])
    # stage 1's helper sets stay-on once Android reports boot completed:
    # check for up to 2 minutes
    t_pw = e.t()
    while True:
        pw = e.run("dumpsys power", 60) or []
        pw = " ".join(l.strip() for l in pw if "mStayOnConditions" in l or "mLastScreenOnTime" in l)
        if ("mStayOnConditions=" in pw and "mStayOnConditions=0" not in pw) or e.t() - t_pw > 120:
            break
        time.sleep(10)
    R["screen_on_after_home_s"] = round(e.t() - t_home)
    step("screen_on", "mLastScreenOnTime=0" not in pw and "mStayOnConditions=0" not in pw, pw[:120])
    # the click stage 1 plays once Android is ready (2.2 and up)
    # it comes after "svc power stayon" takes (tried every 5 s), so wait up to 90 s for it
    t_wait = e.t()
    while True:
        peak0, n0 = wav_peak(0)
        clicked = REL >= "2.2" and peak0 > 200   # the click must be in the capture
        # 1.6 has no sound file: there the helper's log line is the check
        if clicked or (REL < "2.2" and "ready click" in e.text()) or e.t() - t_wait > 90:
            break
        time.sleep(3)
    R["ready_click_after_home_s"] = round(e.t() - t_home) if clicked else None
    step("ready_click", clicked or (REL < "2.2" and "ready click" in e.text() and peak0 == 0),
         "%s; capture so far %.1f s, peak %d" % ("ready click played %.0f s after home" % (e.t() - t_home) if clicked else "no ready click" + (" (1.6: helper reached the click step, no sound file)" if REL < "2.2" and "ready click" in e.text() else ""),
                                                 n0 / 44100.0, peak0))
    # debugging: ANDROID_DEBUG_CMDS="cmd1;;cmd2" runs each on the console here
    for c in [c for c in os.environ.get("ANDROID_DEBUG_CMDS", "").split(";;") if c.strip()]:
        for l in (e.run(c, 60) or [])[:40]:
            print("  dbg[%s]: %s" % (c[:30], l.rstrip()[:150]))
    # the helper's processes (sh /nano-boot.sh, svc's app_process, stagefright)
    psl = e.run("ps", 40) or []
    R["helper_ps"] = [l.strip() for l in psl if any(k in l for k in ("/system/bin/sh", " sh", "app_process", "stagefright", "svc"))]
    for l in R["helper_ps"][:6]:
        print("  ps:", l[:120])
    nl = [l.strip() for l in (e.run("logcat -d -s nano7:*", 30) or []) if "nano7" in l]
    R["nano7_log"] = nl
    for l in nl[-4:]:
        print("  logcat:", l[:150])
    # buttons and touch, each checked by the screen changing as expected
    home_shot = e.shot("05-android-home")
    e.key("spc")                                  # Play = Menu
    time.sleep(3)
    s6 = e.shot("06-play-menu")
    step("key_play_menu", changed(home_shot, s6), "Play: the menu opens (screen changed)")
    # 4.0 animates each change slowly with swap in use (run 01:56: the menu
    # and the app list were still fading out 3 s after the key): wait longer
    SLOW = 3 if REL >= "4" else 1
    e.key("p")                                    # Power = Back
    t0 = time.time()
    s7 = until(e, "07-power-back", lambda s: changed(s6, s) and not changed(home_shot, s), 30)
    step("key_power_back", changed(s6, s7) and not changed(home_shot, s7), "Power: the menu closes again (%.0f s)" % (time.time() - t0))
    e.ptap(120, 410)                              # the all-apps button in the dock (2.3 Launcher2)
    time.sleep(6)
    s7b = e.shot("07b-touch-all-apps")
    step("touch_all_apps", changed(s7, s7b), "tap at the all-apps button: the screen changed")
    e.key("p")
    time.sleep(3 * SLOW)
    e.key("up")                                   # Volume + (Android's volume panel)
    # 1.6's "Ringer volume" panel is small and see-through: 3.4 mean
    # difference over the screen (run 4 Dec, plainly on the screenshot),
    # under the 4.0 used elsewhere; a still screen differs by 0.05 (the clock)
    s8 = until(e, "08-volume-up", lambda s: changed(home_shot, s, 1.5), 10)
    step("key_volume", changed(home_shot, s8, 1.5), "Volume +: the volume panel shows")
    # the volume panel goes by itself (4.0: late, run 00:15); then Home from the app list
    until(e, "08b-panel-gone", lambda s: not changed(home_shot, s), 40)
    e.ptap(120, 410)
    s9a = until(e, "09a-all-apps", lambda s: changed(home_shot, s), 20)
    # and until the app list has finished opening: 2.2's Home went in while
    # it was still fading in (runs 3 and 4 Dec, shot 09a: the dock still
    # showing through) and the list stayed
    import shutil
    prev = os.path.join(SHOTS, "09a-before.png")
    shutil.copy(s9a, prev)                        # until() reuses one file name
    def settled(s):
        still = not changed(prev, s, 1.0)
        shutil.copy(s, prev)
        return changed(home_shot, s) and still
    s9a = until(e, "09a-all-apps", settled, 20)
    e.key("home")
    t0 = time.time()
    s9 = until(e, "09-home-key", lambda s: not changed(home_shot, s), 30)
    step("key_home", changed(home_shot, s9a) and not changed(home_shot, s9),
         "Home: from the app list back to the home screen (%.0f s)" % (time.time() - t0))
    if not R["steps"]["key_home"]["ok"]:
        # why (1.6 and 2.2 runs on 2 Dec: Home did nothing on a slow start, fine on a fast one)
        db = "/data/data/com.android.providers.settings/databases/settings.db"
        diag = (e.run("sqlite3 %s \"select name, value from secure where name='device_provisioned'\"" % db, 60) or [])
        diag += [l for l in (e.run("dumpsys window", 120) or []) if re.search(r"(?i)keyguard|lock|mScreenOn|mHomePressed|mShowing|provision", l)]
        diag += [l for l in (e.run("dumpsys power", 120) or []) if re.search(r"mStayOn|mPowerState|mScreenOffTime|mUserState|mWakeLock", l)]
        R["home_diag"] = [l.strip()[:200] for l in diag if l.strip()]
        for l in R["home_diag"][:30]:
            print("  home-diag:", l[:180])
        # 2.2 (4 Dec, 2 of 6 runs): the kernel sent Home down and up and the
        # window manager took it (its "Unable to find ITelephony interface" is
        # on Home's key-up path), but no "Starting activity ... HOME" followed,
        # as it does at once in the runs that pass: the lock screen code still
        # counted the device as not set up. Whether a second press works
        e.key("home")
        t0 = time.time()
        s9c = until(e, "09c-home-again", lambda s: not changed(home_shot, s), 30)
        R["home_again"] = not changed(home_shot, s9c)
        print("  home-again: %s (%.0f s)" % ("back on the home screen after a second press" if R["home_again"] else "still not home after a second press", time.time() - t0))
        if not R["home_again"]:
            # the idea (4 Dec): SdkSetup wrote device_provisioned=1 through the
            # settings provider, which bumps sys.settings_secure_version and then
            # tells the lock screen; the property reaches init over a socket
            # without waiting (2.x's property_set), so the lock screen can re-read
            # its cached 0 before the bump lands, and keeps it. Running SdkSetup
            # once more writes it again: Home should work after that
            out = e.run("getprop sys.settings_secure_version; pm enable com.android.sdksetup/.DefaultActivity; "
                        "am start -n com.android.sdksetup/.DefaultActivity; sleep 10; getprop sys.settings_secure_version", 240) or []
            R["sdksetup_again"] = [l.strip()[:160] for l in out if l.strip()]
            for l in R["sdksetup_again"]:
                print("  sdksetup-again:", l)
            e.key("home")
            t0 = time.time()
            s9d = until(e, "09d-home-after-sdksetup", lambda s: not changed(home_shot, s), 30)
            R["home_after_sdksetup"] = not changed(home_shot, s9d)
            print("  home-after-sdksetup: %s (%.0f s)" % ("back on the home screen" if R["home_after_sdksetup"] else "still not home", time.time() - t0))
    # sound through Android's own mixer: AudioFlinger -> /dev/eac -> eacpipe ->
    # ALSA (the capture is the emulator's I2S output, before the codec's gain)
    f0 = wav_frames()
    snd = "/system/media/audio/ui/camera_click.ogg"
    # in the background and stopped after 5 s: 2.2's stagefright does not exit
    out = e.run("ls %s" % snd, 30) or []
    e.run("stagefright -a -o %s >/dev/null 2>&1 &" % snd, 30)
    time.sleep(5)
    e.run("kill $!", 20)
    time.sleep(2)
    peak, n = wav_peak(f0)
    R["sound_peak"] = peak
    nofile = "No such file" in " ".join(out)
    step("sound_out", peak > 200 or (REL < "2.2" and nofile), "stagefright -a -o camera_click.ogg: %.1f s in the I2S capture, peak %d of 32767%s"
         % (n / 44100.0, peak, " (no such file in this image: not possible on 1.6)" if nofile else ""))
    # ear safety: the capture is the digital stream; the level the ears get
    # is the codec's headphone gain (registers 0x227/0x228, -20 dB = 0x6c,
    # 1 dB per step). Every write since power on must be at most 0x6c, and
    # Android must not have moved it from the kernel's -36 dB start (0x5c).
    hp = [int(v, 16) for v in re.findall(r"\[nano7-codec\][^\n]* W 0x022[78] = (0x[0-9a-f]+)", e.text())]
    step("ear_safe", hp and max(hp) <= 0x6c and set(hp) == {0x5c},
         "headphone gain writes: %s (0x5c = -36 dB, ceiling 0x6c = -20 dB)" % (" ".join("0x%02x" % v for v in hp) or "none"))
    if APPS_CHECK:
        txt = e.text()
        said = re.findall(r"android-stage1: ((?:your apps|hidden|hide\.txt|app ).*)", txt)
        res = []
        for a in APPS_CHECK:
            # 1.6's ls has no -d and its sh no [: cd says whether the folder is there
            out = e.run("cd /data/data/%s 2>/dev/null && echo HAS-%s; cd /" % (a[1:], a[1:]), 60) or []
            has = any(l.strip() == "HAS-" + a[1:] for l in out)
            res.append((a, has == (a[0] == "+")))
        step("apps_folder", all(ok for _, ok in res) and bool(said),
             "; ".join("%s %s" % (a, "ok" if ok else "WRONG") for a, ok in res) + " | stage 1: " + " / ".join(dict.fromkeys(said)))
    # --home-presses N: from an app, Home N times: every press must start the
    # home screen (the log's HOME start after each key-up), as the lock
    # screen's "set up" race could leave Home dead for the whole start
    if "--home-presses" in sys.argv:
        n = int(opt("--home-presses", "3"))
        starts = 0
        for k in range(n):
            e.run("am start -n %s%s" % (APPS["settings"], " &" if REL < "2.3" else ""), 60)
            time.sleep(20 if REL >= "4" else 10)
            at = len(e.text())
            e.key("home")
            # 1.6-2.3 "Starting activity: Intent { act=...", 4.x "START {act=..."
            if e.wait_from(r"(Starting|START)[^\n]{0,40}act=android\.intent\.action\.MAIN cat=\[android\.intent\.category\.HOME\]", at, 30):
                starts += 1
            time.sleep(5)
        e.shot("12-after-home-presses")
        step("home_presses", starts == n, "%d of %d Home presses started the home screen" % (starts, n))
    # --sleep-wake (4.x): Power puts Android to sleep (input keyevent 26),
    # Menu wakes it: the home screen must come back, with no lock screen
    if "--sleep-wake" in sys.argv and REL >= "4":
        before = e.shot("12-before-sleep")
        e.run("input keyevent 26", 120)
        time.sleep(10)
        e.run("input keyevent 82", 120)
        time.sleep(15)
        after = e.shot("12-after-wake")
        kg = " ".join(l.strip() for l in (e.run("dumpsys window windows", 60) or []) if "Keyguard" in l and "isVisible" not in l)[:200]
        step("sleep_wake", not changed(before, after), "after Power then Menu the screen is as before (no lock screen); %s" % (kg or "no Keyguard window listed"))
    # --open-apps: the apps added on 4 Dec (mkandroid's KEEP_MORE and F-Droid
    # list), each opened by its launcher entry (monkey, which finds it by
    # package), running 15 s later with something drawn, then Home
    if "--open-apps" in sys.argv:
        apps = [a for a in sys.argv[sys.argv.index("--open-apps") + 1].split(",") if a]
        for pkg in apps:
            home0 = e.shot("13-before-%s" % pkg)
            # 1.6 and 2.2: Android's tools started from here do not return (am,
            # pm, monkey; see the apps below): in the background
            e.run("monkey -p %s -c android.intent.category.LAUNCHER 1 >/dev/null 2>&1%s" % (pkg, " &" if REL < "2.3" else ""), 120)
            time.sleep(15)
            shot = e.shot("13-app-%s" % pkg)
            out = e.run("ps", 60) or []
            alive = any(l.rstrip().endswith(pkg) for l in out)
            fc = re.search(r"FATAL EXCEPTION|has stopped unexpectedly|Force finishing activity %s" % re.escape(pkg), e.text()[-20000:])
            step("app_" + pkg.split(".")[-1], alive and changed(home0, shot) and not fc,
                 "%s: running %s, screen changed %s%s (shots/13-app-%s.png)" % (pkg, alive, changed(home0, shot),
                                                                                 ", crashed" if fc else "", pkg))
            e.key("home")
            time.sleep(4)
            if REL < "2.3":	# the monkey that did not return (its cmdline stays app_process)
                e.run("for p in /proc/[0-9]*; do case \"$(cat $p/cmdline 2>/dev/null)\" in app_process*) kill -9 ${p#/proc/};; esac; done", 30)
        mem(e, "after the apps")
    # --switch calc,clock,settings,...: apps opened one after another with
    # Home between them, the way a person moves between apps: Android's own
    # time to show each ("Displayed ..." in its log), memory after each Home,
    # which app processes are still running, and what Android or the kernel
    # closed on the way. --bg-limit N first sets Android's background process
    # limit (Developer options; IActivityManager call 51 in 1.6 to 4.4), to
    # compare settings in one image.
    if "--switch" in sys.argv:
        if "--bg-limit" in sys.argv:
            out = e.run("service call activity 51 i32 %s" % opt("--bg-limit", "2"), 60) or []
            say("bg-limit %s: %s" % (opt("--bg-limit", "2"), " ".join(l.strip() for l in out)[:160]))
        seq = [a for a in opt("--switch", "").split(",") if a]
        pkgs = sorted({APPS.get(a, a).split("/")[0] for a in seq})
        R["switch"] = []
        t_all = time.time()
        at0 = len(e.text())
        for k, name in enumerate(seq):
            act = APPS.get(name, name)
            pkg = act.split("/")[0]
            at = len(e.text())
            t0 = time.time()
            if "/" in act:
                e.run("am start -n %s%s" % (act, " &" if REL < "2.3" else ""), 60)
            else:
                e.run("monkey -p %s -c android.intent.category.LAUNCHER 1 >/dev/null 2>&1%s" % (pkg, " &" if REL < "2.3" else ""), 120)
            # a fresh start logs "Displayed"; an app brought back (it was still
            # running) does not: then its window having the focus counts
            ok = resumed = False
            while time.time() - t0 < 180 and not ok:
                ok = e.wait_from(r"Displayed (?:activity )?%s/" % re.escape(pkg), at, 15)
                if not ok:
                    foc = " ".join(l for l in (e.run("dumpsys window windows | /nano/busybox grep mCurrentFocus", 90) or []) if "mCurrentFocus" in l)
                    if pkg in foc and "Displayed" not in e.text()[at:]:
                        ok = resumed = True
            wall = time.time() - t0
            m = re.findall(r"Displayed (?:activity )?%s/[^:\n]*: \+?([0-9smh]+)(?: ms)?" % re.escape(pkg), e.text()[at:])
            def ms(v):
                if v.isdigit():
                    return int(v)
                t = 0
                for n, u in re.findall(r"(\d+)(ms|s|m)", v):
                    t += int(n) * {"ms": 1, "s": 1000, "m": 60000}[u]
                return t
            shown = ms(m[0]) if m else None
            time.sleep(8)
            e.shot("16-switch-%02d-%s" % (k, name))
            e.key("home")
            time.sleep(8 if REL >= "4" else 5)
            if REL < "2.3":
                e.run("for p in /proc/[0-9]*; do case \"$(cat $p/cmdline 2>/dev/null)\" in app_process*) kill -9 ${p#/proc/};; esac; done", 30)
            out = e.run("ps", 60) or []
            alive = [p for p in pkgs if any(l.rstrip().endswith(p) for l in out)]
            v = mem(e, "switch %d %s" % (k, name))
            fr = re.search(r"MemFree: (\d+)", v)
            sw = re.search(r"SwapFree: (\d+)", v)
            row = {"app": name, "shown": ok, "resumed": resumed, "android_ms": shown, "wall_s": round(wall, 1), "alive": alive,
                   "free_kb": int(fr.group(1)) if fr else None, "swapfree_kb": int(sw.group(1)) if sw else None}
            R["switch"].append(row)
            say("switch %d %s: shown %s%s in %s ms (%.0f s here); running after Home: %s" % (k, name, ok, " (brought back)" if resumed else "", shown, wall, " ".join(alive) or "none"))
        txt = e.text()[at0:]
        closed = re.findall(r"(No longer want [^\n]{0,90}|Exiting (?:empty )?application process [^ \n]+|lowmemorykiller: Killing [^\n]{0,60}|Process [a-z.]+ \(pid \d+\) has died)", txt)
        R["switch_closed"] = closed[:60]
        for c in closed[:40]:
            say("switch closed: " + c.strip()[:150])
        n_ok = sum(1 for r in R["switch"] if r["shown"])
        tot = sum(r["android_ms"] or 0 for r in R["switch"])
        step("switch", n_ok == len(seq), "%d of %d apps shown, Android's times add up to %.1f s (%.0f s in all)" % (n_ok, len(seq), tot / 1000.0, time.time() - t_all))
    # --rotation PKG: an app that asks for landscape (Replica Island), then
    # Home: the home screen must be upright again. The nano has no motion
    # sensor; Android kept the last app's rotation for every screen after it
    # (iPod, 4.0, kit-13, 6 Dec: home stayed sideways after Replica Island)
    if "--rotation" in sys.argv:
        pkg = opt("--rotation", "")
        def rotation():
            # the screen's configuration: 4.x "... nrml long port finger ...",
            # 1.6-2.3 "{ scale=1.0 ... orien=1 ...}" (1 portrait, 2 landscape)
            out = "\n".join(l for l in (e.run("dumpsys window", 120) or []) if "mCurConfiguration" in l)
            if not out:   # 1.6's dumpsys has no such line: the window manager's last "Config changed" in the log
                out = "\n".join(re.findall(r"WindowManager: Config changed: \{[^}\n]*", e.text()))
            m = re.findall(r"\b(port|land)\b|orien=(\d)", out)
            if not m:
                return None
            word, n = m[-1]
            return 0 if word == "port" or n == "1" else 1 if word == "land" or n == "2" else None
        e.run("monkey -p %s -c android.intent.category.LAUNCHER 1 >/dev/null 2>&1%s" % (pkg, " &" if REL < "2.3" else ""), 120)
        time.sleep(40)
        e.shot("14-rotation-app")
        r_app = rotation()
        # --app-taps "X,Y;key:play;X,Y": taps in the app (Android's upright
        # 240 x 432 view) or button presses (cmd:... runs a console command
        # and prints its output, for debugging), a screenshot 20 s after each
        # (shots/14-rotation-tap-N.png). drag:X0,Y0,X1,Y1 presses, moves
        # slowly (1 s), holds and lets go (a game's slingshot); gap:N waits
        # N s after each following step instead of 20
        gap = 20

        def steps():
            # live:PATH: further steps from PATH, one a line, as they are
            # added (a person or a script watching the shots), until "end"
            for t in opt("--app-taps", "").split(";"):
                if not t.startswith("live:"):
                    if t:
                        yield t
                    continue
                done = 0
                while True:
                    try:
                        ls = open(t[5:]).read().splitlines()
                    except OSError:
                        ls = []
                    for l in ls[done:]:
                        done += 1
                        if l.strip() == "end":
                            return
                        if l.strip():
                            yield l.strip()
                    time.sleep(1)
        for k, xy in enumerate(steps()):
            print("  app step %d: %s" % (k, xy), flush=True)
            if xy.startswith("gap:"):
                gap = float(xy[4:])
                continue
            if xy.startswith("key:"):
                e.key(xy[4:])
            elif xy.startswith("cmd:"):     # debugging: a console command, its output printed
                for l in (e.run(xy[4:], 60) or [])[:60]:
                    print("  cmd[%s]: %s" % (xy[4:20], l.rstrip()[:160]))
                continue
            elif xy.startswith("drag:"):
                x0, y0, x1, y1 = (int(v) for v in xy[5:].split(","))
                e.touch(y0, 239 - x0, True)
                time.sleep(0.5)
                for s in range(1, 21):
                    e.touch(y0 + (y1 - y0) * s // 20, 239 - (x0 + (x1 - x0) * s // 20), None)
                    time.sleep(0.05)
                time.sleep(0.6)
                e.touch(y1, 239 - x1, False)
            else:
                e.ptap(*(int(v) for v in xy.split(",")))
            time.sleep(gap)
            e.shot("14-rotation-tap-%d" % k)
        e.key("home")
        time.sleep(20)
        e.shot("14-rotation-home")
        r_home = rotation()
        if REL < "2.3":
            e.run("for p in /proc/[0-9]*; do case \"$(cat $p/cmdline 2>/dev/null)\" in app_process*) kill -9 ${p#/proc/};; esac; done", 30)
        step("rotation", r_app in (1, 3) and r_home == 0,
             "%s: rotation %s, then home: %s (0 is upright; shots/14-rotation-*.png)" % (pkg, r_app, r_home))
    # --scroll PKG/ACTIVITY[,swipe]: the app's list flung up and down six
    # times; frame times from SurfaceFlinger's own record of the window
    # (dumpsys SurfaceFlinger --latency, 4.1 and up: when each frame was
    # ready, in the emulated iPod's clock). swipe "h" pages sideways (the
    # app list). Prints frames, frames per second while moving and the
    # longest gap between frames.
    for spec in [sys.argv[i + 1] for i, a in enumerate(sys.argv) if a == "--scroll"]:
        comp, _, how = spec.partition(",")
        e.run("am start -n %s%s" % (comp, " &" if REL < "2.3" else ""), 60)
        time.sleep(30)
        win = comp.split("/")[0] + "/" + (comp.split("/")[1] if not comp.split("/")[1].startswith(".") else comp.split("/")[0] + comp.split("/")[1])
        e.run("dumpsys SurfaceFlinger --latency-clear >/dev/null 2>&1", 30)
        t0 = e.t()
        for k in range(6):
            if how == "h":
                e.pswipe(220, 250, 20, 250) if k % 2 == 0 else e.pswipe(20, 250, 220, 250)
            else:
                e.pswipe(120, 380, 120, 80) if k % 2 == 0 else e.pswipe(120, 80, 120, 380)
            time.sleep(2.5)
        out = e.run("dumpsys SurfaceFlinger --latency '%s'" % win, 60) or []
        ts = []
        for x in out:                       # desired present, actual present, frame ready
            f = x.split()
            if len(f) == 3 and all(v.isdigit() for v in f):
                t = int(f[1]) if 0 < int(f[1]) < 2**62 else int(f[2])
                if 0 < t < 2**62:
                    ts.append(t)
        ts.sort()
        name = comp.split("/")[0].split(".")[-1]
        e.shot("15-scroll-" + name)
        if len(ts) >= 2:
            gaps = [(b2 - a2) / 1e6 for a2, b2 in zip(ts, ts[1:])]
            moving = [g for g in gaps if g < 1000]
            fps = len(moving) / (sum(moving) / 1000) if moving and sum(moving) else 0
            R.setdefault("scroll", {})[name] = {"frames": len(ts), "fps_moving": round(fps, 2), "max_gap_ms": round(max(gaps)), "median_ms": round(sorted(gaps)[len(gaps) // 2])}
            step("scroll_" + name, True, "%d frames, %.2f fps while moving, median %d ms, longest gap %d ms (%s)" % (
                len(ts), fps, sorted(gaps)[len(gaps) // 2], max(gaps), win))
        else:
            step("scroll_" + name, False, "no frame times for %s (%d lines)" % (win, len(out)))
        e.key("home")
        time.sleep(10)
    # --keyboard: the Browser, a tap on its address bar: Android's keyboard
    # must come up (dumpsys input_method: mInputShown=true; shots/12-keyboard)
    if "--keyboard" in sys.argv and REL < "2":
        # 1.6's Browser has no address bar to tap (its address is Menu > Go;
        # the title bar opens it from 2.0 on)
        say("  keyboard: not checked on %s (no address bar to tap in its Browser)" % REL)
    elif "--keyboard" in sys.argv:
        e.run("am start -a android.intent.action.VIEW -d 'about:blank' -n %s%s" % (APPS["browser"], " &" if REL < "2.3" else ""), 60)
        time.sleep(30 if REL >= "4" else 15)
        e.shot("12-browser")
        if REL < "4":
            # 2.x's Browser opens with "No network connection" over the
            # page; its OK button (a tap on the blank page if it is not there)
            e.ptap(120, 281)
            time.sleep(5)
        e.ptap(110, 32)
        shown = False
        for k in range(8):
            time.sleep(5)
            out = e.run("dumpsys input_method", 60) or []
            if any("mInputShown=true" in l for l in out):
                shown = True
                break
        e.shot("12-keyboard")
        ime = [l.strip() for l in out if "mCurMethodId" in l][:1]
        step("keyboard", shown, "%s after the tap on the address bar; %s (shots/12-keyboard.png)" % (
            "keyboard shown %d s" % (5 * (k + 1)) if shown else "no keyboard", ime[0] if ime else "no input method"))
        mem(e, "keyboard")
        e.key("home")
        time.sleep(4)
    if QUICK:
        raise SystemExit
    # apps
    # Browser offline: a data: URL (2.3's Browser answered "The file requested
    # was not found" for a world-readable page in /data/local/tmp, run 19:36)
    from urllib.parse import quote
    page = "data:text/html," + quote("<html><body><h1>iPod nano</h1><p>Android %s, Browser, offline. "
                                     "This page is in the address.</p><p><a href=\"#x\">a link</a></p></body></html>" % REL)
    for name, comp in OPEN_MORE:
        APPS[name] = comp
    for name in ["calc", "settings", "browser", "clock"] + [n for n, _ in OPEN_MORE]:
        t0 = e.t()
        pos = len(e.text())
        # 1.6's am does not return after starting the activity ("thread attach
        # failed", run 19:52) and blocks the console: run it in the background
        # 2.2's am does the same (the console stopped answering after the
        # first app in the 21:26 and 00:17 runs, with memory to spare)
        bg = " &" if REL < "2.3" else ""
        if name == "browser":
            e.run("am start -a android.intent.action.VIEW -d '%s' -n %s%s" % (page, APPS[name], bg), 60)
        else:
            e.run("am start -n %s%s" % (APPS[name], bg), 60)
        time.sleep(25 if REL >= "4" else 15)
        e.shot("10-%s" % name)
        top = fg(e)
        crashed = re.search(r"FATAL EXCEPTION|has stopped|ANR in com\.android\.(calculator2|settings|browser|deskclock|alarmclock)", e.text()[-20000:])
        pkg = APPS[name].split("/")[0]
        m = re.search(r"Displayed (?:activity )?%s[^:\n]*: \+?(?:(\d+)s)?(\d+) ?ms" % re.escape(pkg), e.text()[pos:])
        shown = "shown after %.1f s (ActivityManager)" % (int(m.group(1) or 0) + int(m.group(2)) / 1000.0) if m else "no 'Displayed' line"
        if name == "browser":
            shown += "; page error" if "onReceivedError" in e.text()[pos:] else "; page loaded (no error)"
        if name == "calc":
            # 7 + 8 = on the ldpi keypad (bottom part of the screen): positions found
            # from the screenshot of the first run; the result is in the next shot
            for x, y in CALC.get(REL, []):
                e.ptap(x, y)
            time.sleep(2)
            e.shot("11-calc-7+8")
        elif name == "settings":
            e.pswipe(120, 360, 120, 120)
            time.sleep(2)
            e.shot("11-settings-swiped")
        elif name == "browser":
            time.sleep(10)
            e.shot("11-browser-later")
        else:
            time.sleep(3)
            e.shot("11-%s-later" % name)
        v = mem(e, name)
        # shown means ActivityManager's "Displayed" line or the app's window on top
        step("app_" + name, not crashed and (m is not None or pkg in top), "%s; top: %s%s" % (shown, top[:90], " CRASH/ANR in log" if crashed else ""))
        if bg:
            # the am that did not return still holds a few MB: stop it (it and svc
            # are still named app_process; apps and services are renamed)
            e.run("for p in /proc/[0-9]*; do case \"$(cat $p/cmdline 2>/dev/null)\" in app_process*) kill -9 ${p#/proc/};; esac; done", 30)
        e.key("home")
        time.sleep(3)
    e.shot("12-home-again")
finally:
    if e.p.poll() is None:
        if SAVE:
            st = " ".join(l.strip() for l in (e.run("cat /sys/block/nandsave/save_stats", 60) or []) if l.strip())
            say("save stats before Home: %s" % st[:200])
            R["save_stats_end"] = st
        e.key("home", hold=2.6)                   # the way back to the iPod
        ok = e.wait(r"Home held for 2 seconds", 10)
        step("hold_home_restart", ok, "kernel: 'Home held for 2 seconds, restarting the iPod'")
        time.sleep(2)
        if SAVE:
            step("save_before_restart", "saving the last changes first" in e.text() and "did not finish" not in e.text(),
                 "kernel: 'Home held: saving the last changes first', finished in time")
            try:                                  # the flash store written out whole
                e.cmd("quit")
                e.p.wait(30)
            except Exception:
                e.p.kill()
        else:
            e.p.kill()
    e.p.wait()
    if SAVE:
        # nothing outside the granted bands changed (as tests/save2_emu.py)
        import struct as _st
        def _pages(path):
            b, o = open(path, "rb").read(), {}
            for i in range(len(b) // (0x80 + 4 * 4096)):
                h = _st.unpack_from("<4I", b, i * (0x80 + 4 * 4096))
                if h[0] == 0x4750374E:
                    o[(h[1], h[2])] = b[i * (0x80 + 4 * 4096):(i + 1) * (0x80 + 4 * 4096)]
            return o
        pl = open(os.path.join(d, "pool.txt")).read().splitlines()
        hist = os.path.join(d, "pool-history.txt")
        bands = {int(l.split()[0]) for l in pl[1:] if l.strip()}
        if os.path.exists(hist):
            for l in open(hist).read().splitlines():
                bands |= {int(x) for x in l.split()[1:]}
        after = _pages(store)
        before = BEFORE_PAGES
        outside = [k for k in set(before) | set(after) if (k[1] >> 8 & 0x7ff) not in bands and before.get(k) != after.get(k)]
        inside = [k for k in set(after) if (k[1] >> 8 & 0x7ff) in bands and before.get(k) != after.get(k)]
        step("flash_outside_pool_unchanged", not outside, "%d pages outside the granted bands changed; %d written inside them" % (len(outside), len(inside)))
    else:
        R["flash_unchanged"] = hashlib.sha256(open(store, "rb").read()).hexdigest() == sha_before
        step("flash_unchanged", R["flash_unchanged"])
    R["tail"] = [l for l in e.text().splitlines() if not l.startswith("[nano7")][-80:]
    json.dump(R, open(os.path.join(W, "result.json"), "w"), indent=1)
    fails = [k for k, v in R["steps"].items() if not v["ok"]]
    say("%s %s: %s" % (REL, LV, "PASS" if not fails else "FAIL " + " ".join(fails)))
