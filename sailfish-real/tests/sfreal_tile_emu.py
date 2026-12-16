#!/usr/bin/env python3
"""Real Sailfish OS 1.1.6.27 (mksfreal.py's image) started the way the
Sailfish Home tile starts it, in NanoEmu, on the os-tiles linux.bin:

  sailfish-real/tests/sfreal_tile_emu.py SQFS LINUX_BIN QEMU OUTDIR [--minutes N] [--no-app] [--compact] [--open-apps a,b,c] [--lock]

  slot:     "sailfish" goes into the bundle's boot slot (tests/n7slot.py, as
            the iOS app does after its CRC check); PID 1 goes straight to
            Sailfish/sailfish.sqfs, no Linux home
  stage 1:  names the image (nano-os.name), zram 56 MB from the image, and
            none of Android's own steps (zygote, sound bridge, init.rc)
  stage 2:  Jolla's mce and lipstick start; the Wayland socket comes up
  status:   the start-up status lines leave the panel about 60 s later
  home:     screenshot of Jolla home; memory (MemAvailable, swap, lipstick)
  app:      unlock (a slow swipe up: Sailfish starts at its lock screen),
            start Settings as Jolla's launcher does (our invoker),
            jolla-settings must be running a while later; then a swipe in
            from the right edge must change the screen (Settings goes to
            the switcher as its cover) (--no-app skips both)
  keys:     Home, Volume up, Power (screenshots; Sailfish's reaction is
            not checked, only that nothing stops)
  back:     hold Home 2.5 s: the kernel restarts the iPod
  always:   no SIGILL, no OOM kill, no kernel panic, flash file unchanged
The screenshots (OUTDIR/shots) are for a person to look at.
CPU: cortex-a7 with neon=off,vfp-d32=off (the iPod's Cortex-A5: VFPv4-D16,
no NEON). QEMU_EXTRA is added to QEMU's arguments (QEMU_EXTRA="-icount
shift=2": about the iPod's speed).
"""
import hashlib, json, os, re, socket, subprocess, sys, time

SQ, BIN, Q, W = (os.path.abspath(a) for a in sys.argv[1:5])
opt = lambda k, d: sys.argv[sys.argv.index(k) + 1] if k in sys.argv else d
MINUTES = float(opt("--minutes", "8"))
APP = "--no-app" not in sys.argv
# --ipod-file NAME (repeatable): an empty Sailfish/NAME on the volume (softpipe, llvmpipe)
IPOD_FILES = [sys.argv[i + 1] for i, a in enumerate(sys.argv) if a == "--ipod-file"]
# --ipod-add SRC=DEST (repeatable): a file on the volume, such as SRC=Sailfish/sfreal.conf
IPOD_ADDS = [sys.argv[i + 1] for i, a in enumerate(sys.argv) if a == "--ipod-add"]
# --smaps: each memory probe also sums lipstick's (and the app's) memory by mapping
SMAPS = "--smaps" in sys.argv
L = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(L, "tests"))
import n7slot  # noqa: E402

SHOTS = os.path.join(W, "shots")
os.makedirs(SHOTS, exist_ok=True)
CPU = "cortex-a7,neon=off,vfp-d32=off"
R = {"sqfs": SQ, "sqfs_sha256": hashlib.sha256(open(SQ, "rb").read()).hexdigest(), "bin": BIN,
     "steps": {}, "mem": []}
fails = []


def say(m):
    print("  [%s] %s" % (time.strftime("%H:%M:%S"), m), flush=True)


def step(k, ok, note=""):
    R["steps"][k] = {"ok": bool(ok), "note": note}
    say("%s %s %s" % ("PASS" if ok else "FAIL", k, note))
    if not ok:
        fails.append(k)


d = os.path.join(W, "vol")
mb = int(os.path.getsize(SQ) / 1e6) + 40
extra = []
for f in IPOD_FILES:
    os.makedirs(W, exist_ok=True)
    open(os.path.join(W, "ipod-file-" + f), "w").close()
    extra += ["--add", os.path.join(W, "ipod-file-" + f) + "=Sailfish/" + f]
for x in IPOD_ADDS:
    src, dest = x.split("=", 1)
    extra += ["--add", os.path.abspath(src) + "=" + dest]
# --tz ZONE (kit-23): an iOS/timezone file on the volume with ZONE in it
# ("none": no file); the "timezone" step checks what Sailfish uses
TZ_ARG = opt("--tz", None)
if TZ_ARG and TZ_ARG != "none":
    os.makedirs(W, exist_ok=True)
    open(os.path.join(W, "timezone"), "w").write(TZ_ARG + "\r\n")    # as a Windows editor might leave it
    extra += ["--add", os.path.join(W, "timezone") + "=iOS/timezone"]
# Since kit-23 the screen goes off after a minute without a touch (mce,
# the backlight device). The steps below open apps without touching the
# screen, so they keep it on (as every kit before), except --buttons,
# which tests the screen going off and Power
if "--buttons" not in sys.argv and not any(x.endswith("=Sailfish/sfreal.conf") for x in IPOD_ADDS):
    os.makedirs(W, exist_ok=True)
    open(os.path.join(W, "sfreal-test.conf"), "w").write("export SFREAL_SCREENOFF=0\n")
    extra += ["--add", os.path.join(W, "sfreal-test.conf") + "=Sailfish/sfreal.conf"]
subprocess.run([sys.executable, os.path.join(L, "tests", "nand_store.py"), d, "--mb", str(mb),
                "--add", SQ + "=Sailfish/sailfish.sqfs"] + extra, check=True, stdout=subprocess.DEVNULL,
               stderr=subprocess.DEVNULL)
os.path.exists(os.path.join(d, "volume.img")) and os.unlink(os.path.join(d, "volume.img"))
store = os.path.join(d, "store.bin")
sha_before = hashlib.sha256(open(store, "rb").read()).hexdigest()
bundle = os.path.join(W, "linux-slot.bin")
open(bundle, "wb").write(n7slot.write_target(bytearray(open(BIN, "rb").read()), "sailfish"))


class Emu:
    def __init__(self, bundle):
        self.n = 0
        self.inp, self.log = (os.path.join(W, x) for x in ("in.txt", "log.txt"))
        self.qmp = "/tmp/n7qmp-%d.sock" % os.getpid()   # a Unix socket path may be only 104 bytes on macOS
        open(self.inp, "w").close()
        if os.path.exists(self.qmp):
            os.unlink(self.qmp)
        env = dict(os.environ, NANO7_CTL_FILE=self.inp)
        m = "nano7,entry=0x0a000000,cpsr=0xd3,nand-store=%s" % store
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
        # the Mac's virus scanner holds a fresh file for a moment (EPERM, 4 Dec): try again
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
            m = re.search(pat, self.text())
            if m:
                return m
            time.sleep(0.5)
        return None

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

    def touch(self, vx, vy, down):
        ev = [{"type": "abs", "data": {"axis": "x", "value": int((239 - vy) * 32767 / 239)}},
              {"type": "abs", "data": {"axis": "y", "value": int(vx * 32767 / 431)}}]
        if down is not None:
            ev.append({"type": "btn", "data": {"down": down, "button": "left"}})
        self.cmd("input-send-event", events=ev)

    # the panel's own upright 240 x 432 view (Sailfish is portrait)
    def ptap(self, px, py, hold=0.15):
        self.touch(py, 239 - px, True); time.sleep(hold); self.touch(py, 239 - px, False); time.sleep(0.6)

    def pswipe(self, x0, y0, x1, y1, n=10):
        self.touch(y0, 239 - x0, True); time.sleep(0.1)
        for k in range(1, n + 1):
            self.touch(y0 + (y1 - y0) * k // n, 239 - (x0 + (x1 - x0) * k // n), None); time.sleep(0.05)
        self.touch(y1, 239 - x1, False); time.sleep(0.8)

    def key(self, k, hold=0.15):
        self.cmd("input-send-event", events=[{"type": "key", "data": {"down": True, "key": {"type": "qcode", "data": k}}}])
        time.sleep(hold)
        self.cmd("input-send-event", events=[{"type": "key", "data": {"down": False, "key": {"type": "qcode", "data": k}}}])
        time.sleep(0.6)


def picture(path):
    """mean brightness of the panel above the status-line area, 0-255"""
    from PIL import Image, ImageStat
    a = Image.open(path).convert("L")
    return ImageStat.Stat(a.crop((0, 0, a.size[0], a.size[1] - 60))).mean[0]


def changed(p1, p2):
    """mean change per pixel between two screenshots (above the status-line
    area), 0-255: a picture-for-picture compare, as two different screens
    over the same wallpaper can have the same mean brightness"""
    from PIL import Image, ImageChops, ImageStat
    a, b = (Image.open(p).convert("L") for p in (p1, p2))
    box = (0, 0, a.size[0], a.size[1] - 60)
    return ImageStat.Stat(ImageChops.difference(a.crop(box), b.crop(box))).mean[0]


# no awk in the Sailfish image: bash 3.2 and sort sum Rss + Swap by mapping name
SMAPS_SH = ("while read -r a b c d e f; do case \"$a\" in [0-9a-f]*-*) n=${f:-anon} ;; Rss:|Swap:) echo \"$n $b\" ;; esac; "
            "done < /proc/$i/smaps | sort | { p=; t=0; while read -r n k; do if [ \"$n\" != \"$p\" ]; then "
            "[ -n \"$p\" ] && [ $t -ge 400 ] && echo \"SM $t $p\"; p=$n; t=0; fi; t=$((t + k)); done; "
            "[ $t -ge 400 ] && echo \"SM $t $p\"; } | sort -k2 -rn | head -n 14")


def mem(e, tag, app=None):
    out = e.run("grep -E 'MemAvailable|SwapTotal|SwapFree' /proc/meminfo; "
                "for p in lipstick mce jolla-settings %s; do i=$(pidof $p) && echo $p $(grep -E 'VmRSS|VmSwap' /proc/$i/status); done; "
                "grep -E '^compact_(stall|success|fail) ' /proc/vmstat" % (app or ""), 120) or []
    v = " ".join(re.sub(r"\s+", " ", l.strip()) for l in out if l.strip())
    R["mem"].append((tag, e.t(), v))
    say("%s at %.0f s: %s" % (tag, e.t(), v))
    if SMAPS:
        for p in ["lipstick"] + ([app] if app else []):
            sm = e.run("i=$(pidof %s | cut -d' ' -f1) && %s" % (p, SMAPS_SH), 300) or []
            rows = [l.split(None, 2)[1:] for l in sm if l.startswith("SM ")]
            R.setdefault("smaps", []).append({"tag": tag, "proc": p, "rows": rows})
            for r in rows:
                say("  smaps %s %s: %s kB %s" % (tag, p, r[0], r[1] if len(r) > 1 else ""))
        z = e.run("cat /sys/block/zram0/mm_stat", 60) or []
        z = [l for l in z if re.match(r"^\s*\d+\s+\d+", l)]
        if z:
            f = z[0].split()
            R.setdefault("zram", []).append({"tag": tag, "orig": int(f[0]), "compr": int(f[1]), "used": int(f[2])})
            say("  zram %s: %d kB of memory held in %d kB (all in, %d kB)" % (tag, int(f[0]) // 1024, int(f[1]) // 1024, int(f[2]) // 1024))
    return v


e = Emu(bundle)
try:
    ok = e.wait(r"nano7-boot: Sailfish/sailfish\.sqfs: starting, no Linux home", 60)
    t_start = e.t()
    shim = re.search(r"\[linux-shim\] boot target: (.*)", e.text())
    step("slot_shim", bool(shim) and shim.group(1).strip() == "sailfish", "shim read: %s" % (shim.group(1).strip() if shim else "nothing"))
    step("slot_start", ok and "launcher: ready" not in e.text(), "PID 1 went to Sailfish at %.0f s, no Linux home" % t_start)
    ok = e.wait(r"android-stage1: free before", 90)
    txt = e.text()
    named = "android-stage1: Sailfish OS 1.1.6 from Sailfish/sailfish.sqfs" in txt
    zram = re.search(r"zram swap [0-9]+ MB", txt) is not None
    android_steps = [k for k in ("zygote waits", "sound: /dev/eac", "test: installd") if k in txt]
    step("stage1", ok and named and zram and not android_steps,
         "named %s, zram 56 MB %s, Android steps run: %s" % (named, zram, android_steps or "none"))
    ok = e.wait(r"sfreal: stage 2 at", 120)
    step("stage2", bool(ok), "Sailfish's /init at %.0f s" % e.t())
    m = e.wait(r"sfreal: wayland-0 at ([0-9.]+) s", MINUTES * 60)
    t_comp = e.t()
    R["t_compositor"] = t_comp - t_start
    step("compositor", bool(m) and "lipstick stopped" not in e.text(),
         "lipstick's Wayland socket %.0f s after Start (guest uptime %s s)" % (t_comp - t_start, m.group(1) if m else "?"))
    e.shot("01-compositor")
    # Jolla home draws after the socket; k4 had it by about 60 s after (measured on the box)
    for k in range(6):
        time.sleep(15)
        e.shot("02-home-%02d" % k)
    home = e.shot("03-home")
    R["home_brightness"] = round(picture(home), 1)
    step("home_drawn", picture(home) > 8, "panel mean brightness %.1f of 255 (black is 0; screenshot shots/03-home.png)" % picture(home))
    # between markers: kernel messages on the same serial console can come in between
    out = "\n".join(e.run('echo "ST<$(cat /sys/module/nano7_lcd/parameters/status)>ST"', 60) or [])
    m = re.search(r"^ST<(.*?)>ST", out, re.M | re.S)
    st = m.group(1).strip() if m else None
    step("status_cleared", st == "", "status lines now: %r" % (st if st else "none"))
    mem(e, "home")
    if "--grid" in sys.argv:
        # --grid: Jolla's app grid: home pulled up from inside the screen
        # (from the bottom edge, Sailfish 1.1 opens Events instead), for the
        # icon layout (screenshots)
        e.pswipe(120, 330, 120, 60, n=12); time.sleep(20)
        e.shot("03c-app-grid")
        e.pswipe(120, 200, 120, 60, n=12); time.sleep(15)
        e.shot("03d-app-grid-scrolled")
        e.key("home"); time.sleep(15)
    if "--frames" in sys.argv:
        # --frames (with QSG_RENDER_TIMING=1 in Sailfish/sfreal.conf): the home
        # screen's frame times while a person moves it: the app grid pulled up
        # and pushed down again, twice, and a swipe each way across home. Qt
        # prints a line per frame drawn ("Frame rendered with 'threaded'
        # renderloop in N ms, sync, render, swap"); times are the emulator's.
        # The 'basic' loop (QSG_RENDER_LOOP=basic) prints "polish, sync,
        # render, swap, frameDelta" and its total and swap are garbled
        # (negative), so for it the frame's time is frameDelta.
        frame = re.compile(r"Frame rendered with '(\w+)' renderloop in (-?\d+)ms, (?:polish=\d+, )?sync=(\d+), render=(\d+), swap=(-?\d+)(?:, frameDelta=(\d+))?")
        at = len(e.text()); t0 = e.t()
        for _ in range(2):
            e.pswipe(120, 425, 120, 150, n=12); time.sleep(8)
            e.pswipe(120, 150, 120, 425, n=12); time.sleep(8)
        e.pswipe(230, 250, 10, 250, n=12); time.sleep(8)
        e.pswipe(10, 250, 230, 250, n=12); time.sleep(8)
        e.shot("03b-after-frames")
        fr = [(int(m.group(6)) if m.group(6) else int(m.group(2)), int(m.group(3)), int(m.group(4)))
              for m in frame.finditer(e.text()[at:])]
        span = e.t() - t0
        if fr:
            tot = sorted(f[0] for f in fr); ren = sorted(f[2] for f in fr)
            R["frames"] = {"n": len(fr), "seconds": span, "median_ms": tot[len(tot) // 2], "mean_ms": round(sum(tot) / len(tot), 1),
                           "median_render_ms": ren[len(ren) // 2], "p90_ms": tot[int(len(tot) * 0.9)]}
        step("frames", bool(fr), "%d frames in %.0f s: %s" % (len(fr), span, R.get("frames", "no frame lines (QSG_RENDER_TIMING=1 in sfreal.conf?)")))
    if APP:
        # Sailfish starts at its lock screen (since the buttons kit): unlock
        # first, as a person does (a slow swipe up from the bottom), or
        # Settings opens behind the lock screen and the edge swipe below has
        # nothing to move (it failed that way, the lock screen's clock in
        # both pictures)
        lk = " ".join("\n".join(e.run("mcetool | grep 'Keypad lock'", 60) or []).split())
        if "Keypad lock: locked" in lk:
            e.pswipe(120, 400, 120, 100, n=30); time.sleep(12)
            lk = " ".join("\n".join(e.run("mcetool | grep 'Keypad lock'", 60) or []).split())
        e.shot("03e-unlocked")
        step("unlock", "Keypad lock: unlocked" in lk, "mce: %s (shots/03e-unlocked.png)" % lk)
        # Settings: started as Jolla's launcher starts it (our invoker). Until
        # 4 Dec it was tapped as the gear on the home screen; with Calculator,
        # Clock and Notes in the image the home screen's three icons are those
        # (NanoEmu, 4 Dec: the tap opened Notes), Settings is in the app grid
        e.shot("04-before-tap")
        e.run("invoker --type=silica-qt5 /usr/bin/jolla-settings", 30); t_tap = e.t()
        say("tapped Settings at %.0f s" % t_tap)
        running = None
        for k in range(8):
            time.sleep(20)
            e.shot("05-settings-%02d" % k)
            out = e.run("pidof jolla-settings", 60) or []
            if any(re.match(r"^\d+", l.strip()) for l in out):
                running = running or e.t()
        step("settings_runs", running is not None,
             "jolla-settings running %s" % ("%.0f s after the tap" % (running - t_tap) if running else "never"))
        mem(e, "settings")
        if "--system-settings" in sys.argv:
            # --system-settings: Settings' "System settings" page (its section
            # headings and icons), then scrolled down: screenshots only
            e.ptap(60, 366); time.sleep(60)      # (since kit-23 Accounts is hidden: one row lower)
            e.shot("05b-system-settings-0")
            e.pswipe(120, 380, 120, 120, n=12); time.sleep(30)
            e.shot("05b-system-settings-1")
            e.pswipe(120, 380, 120, 120, n=12); time.sleep(30)
            e.shot("05b-system-settings-2")
        # the app's own messages (the invoker sends them to /tmp/APP.log)
        R["settings_log"] = [l.rstrip()[:200] for l in (e.run("tail -n 40 /tmp/jolla-settings.log", 60) or [])]
        for l in R["settings_log"][-12:]:
            say("  jolla-settings: " + l)
        for l in (e.run("grep -A 16 '^sfgl' /tmp/jolla-settings.log | head -n 120", 60) or []):
            say("  jolla-settings sfgl: %s" % l.rstrip()[:160])
    if APP:
        # (while Settings is still open: --open-apps below closes it first)
        # Sailfish's way out of an app: swipe in from the side edge; the app goes to the
        # switcher as its cover (CATEGORY=cover, QT_QPA_PLATFORM=wayland in the invoker)
        before = e.shot("05-settings-last")
        e.pswipe(238, 216, 30, 216, n=12); time.sleep(15)
        after = e.shot("06-edge-swipe")
        d = changed(before, after)
        step("edge_swipe", d > 4, "the screen changed (%.1f per pixel; mean brightness %.1f -> %.1f; shots/06-edge-swipe.png)" % (d, picture(before), picture(after)))
    if "--open-apps" in sys.argv:
        # the apps added on 4 Dec (Jolla's Calculator, Clock, Notes): each started
        # the way the launcher starts it (our invoker), running 20 s later with a
        # window drawn, then closed again (memory); one step each. Settings is
        # closed first, as the kit's instructions say (one app at a time). Each
        # app must draw with the apps' renderer (its environment), the home
        # screen with its own (since kit-11: llvmpipe home, softpipe apps)
        if APP:
            e.run("kill $(pidof jolla-settings) 2>/dev/null; sleep 5", 60)
        for app in sys.argv[sys.argv.index("--open-apps") + 1].split(","):
            before = e.shot("09-before-%s" % app)
            e.run("invoker --type=silica-qt5 /usr/bin/%s" % app, 30)
            up = None
            for k in range(12):
                time.sleep(10)
                out = e.run("pidof %s" % app, 60) or []
                if any(re.match(r"^\d+", l.strip()) for l in out):
                    up = up or e.t()
                    break
            time.sleep(20)
            after = e.shot("09-app-%s" % app)
            if app == "jolla-calculator":
                # 1 + 2 = (new glyphs: Qt's glyph caches grow; kit-20 on the
                # iPod: the digits went after the first keys)
                for x, y in ((24, 361), (168, 361), (72, 361), (192, 409)):
                    e.ptap(x, y); time.sleep(4)
                time.sleep(8)
                e.shot("09-app-%s-sum" % app)
            out = e.run("pidof %s" % app, 60) or []
            alive = any(re.match(r"^\d+", l.strip()) for l in out)
            env = " ".join(l.strip() for l in (e.run("tr '\\000' '\\n' < /proc/$(pidof %s)/environ | grep GALLIUM_DRIVER" % app, 60) or [])
                           if l.strip().startswith("GALLIUM_DRIVER="))
            R.setdefault("app_renderer", {})[app] = env
            say("  %s: %s" % (app, env or "no GALLIUM_DRIVER seen"))
            log = [l.rstrip()[:160] for l in (e.run("tail -n 6 /tmp/%s.log" % app, 60) or [])]
            for l in log:
                say("  %s: %s" % (app, l))
            # sfgl's lines (a shader it does not know: its source follows)
            for l in (e.run("grep -A 16 '^sfgl' /tmp/%s.log | head -n 120" % app, 60) or []):
                say("  %s sfgl: %s" % (app, l.rstrip()[:160]))
            if "--trace" in sys.argv:
                # --trace (with SFGL_TRACE=1 in Sailfish/sfreal.conf): sfgl's
                # draws of the app's last frame
                for l in (e.run("for f in /tmp/sfgl-trace-*-240x432.txt; do case \"$(head -n 1 $f)\" in *%s*) cat $f;; esac; done | head -n 1500" % app, 300) or []):
                    say("  %s trace: %s" % (app, l.rstrip()[:400]))
            m = mem(e, app)
            # (with --one-at-a-time "before" is the app before, which can be
            # as dark as this one: the pixels are compared, not the brightness;
            # Clock to Notes, 9 Dec: 1.8, a still screen about 0.05)
            if "--one-at-a-time" in sys.argv and R.get("_prev_app"):
                from PIL import Image, ImageChops, ImageStat
                moved = ImageStat.Stat(ImageChops.difference(Image.open(before).convert("L"), Image.open(after).convert("L"))).mean[0] > 0.5
            else:
                moved = abs(picture(after) - picture(before)) > 1
            step("app_" + app, bool(up) and alive and moved,
                 "started %s, running 20 s later: %s, screen %.1f -> %.1f (shots/09-app-%s.png); %s"
                 % ("yes" if up else "never", alive, picture(before), picture(after), app, m[:80]))
            if "--one-at-a-time" in sys.argv:
                # the app starter closes the app opened before (kit-22): it
                # must be gone, said so, and lipstick must be the last thing
                # the kernel may close
                prev = R.get("_prev_app")
                if prev:
                    out = e.run("pidof %s; echo ADJ $(cat /proc/$(pidof lipstick | cut -d' ' -f1)/oom_score_adj)" % prev, 60) or []
                    gone = not any(re.match(r"^\d+", l.strip()) for l in out)
                    adj = " ".join(l.strip() for l in out if l.startswith("ADJ"))
                    said = ("invoker: %s closed (one app at a time)" % prev) in e.text()
                    step("one_at_a_time_" + app, gone and said and adj == "ADJ -800",
                         "%s closed when %s opened: %s, said so: %s, lipstick %s" % (prev, app, gone, said, adj))
                R["_prev_app"] = app
            else:
                e.run("kill $(pidof %s) 2>/dev/null; sleep 5" % app, 60)
    if "--time-apps" in sys.argv:
        # --time-apps APP,APP [--rounds N]: each app opened through the app
        # starter (/run/nano-apps, the invoker's environment), with Qt's QML
        # interpreter (QV4_FORCE_INTERPRETER=1, the image's default since 2
        # Dec) and with its JIT, in turns (A B, then B A, so neither always
        # gets the warm start). Timed: the first screen change, and when the
        # screen then stays the same for 3 shots 2 s apart. Times are the
        # emulator's (with -icount shift=2 about the iPod's speed)
        from PIL import Image, ImageChops, ImageStat
        dif = lambda a, b: ImageStat.Stat(ImageChops.difference(a, b)).mean[0]
        envs = ("EGL_PLATFORM=wayland EGL_SOFTWARE=1 QT_QPA_PLATFORM=wayland WAYLAND_DISPLAY=wayland-0 "
                "GALLIUM_DRIVER=${NANO_APP_GALLIUM:-softpipe} LD_PRELOAD=/usr/lib/nano-touchfix.so")
        R["app_times"] = []
        for app in sys.argv[sys.argv.index("--time-apps") + 1].split(","):
            for rnd in range(int(opt("--rounds", "2"))):
                modes = opt("--modes", "interp,jit").split(",")
                for mode in (modes if rnd % 2 == 0 else modes[::-1]):
                    pre = "QV4_FORCE_INTERPRETER=1" if mode == "interp" else "-u QV4_FORCE_INTERPRETER"
                    tag = "%s-%s-%d" % (app, mode, rnd)
                    b = Image.open(e.shot("10-before-" + tag)).convert("L")
                    t0 = e.t()
                    e.run("echo 'cd /tmp; env %s %s /usr/bin/%s > /tmp/%s.log 2>&1 < /dev/null' > /run/nano-apps"
                          % (pre, envs, app, tag), 30)
                    seen, first, settled = [], None, None
                    end = time.time() + 300
                    while time.time() < end and settled is None:
                        time.sleep(2)
                        im = Image.open(e.shot("10-current")).convert("L")
                        t = e.t() - t0
                        changed = dif(im, b) > 3
                        if changed and first is None:
                            first = t
                        seen.append((t, im))
                        if changed and len(seen) >= 3 and all(dif(im, x) < 0.5 for _, x in seen[-3:-1]):
                            settled = seen[-3][0]
                    e.shot("10-app-" + tag)
                    alive = any(re.match(r"^\d+", l.strip()) for l in (e.run("pidof %s" % app, 60) or []))
                    m = mem(e, tag, app)
                    log = [l.rstrip()[:160] for l in (e.run("tail -n 4 /tmp/%s.log" % tag, 60) or [])]
                    R["app_times"].append({"app": app, "mode": mode, "round": rnd, "first": first,
                                           "settled": settled, "alive": alive, "mem": m, "log": log})
                    say("time %s: first change %s s, settled %s s, alive %s" % (tag, first, settled, alive))
                    for l in log:
                        say("  %s: %s" % (tag, l))
                    e.run("kill $(pidof %s) 2>/dev/null; sleep 10" % app, 60)
        os.path.exists(os.path.join(SHOTS, "10-current.png")) and os.unlink(os.path.join(SHOTS, "10-current.png"))
    if "--compact" in sys.argv:
        # the kernel's compaction (on since the order-2 OOM kill of 3 Dec), asked
        # for directly: it should scan, isolate and move pages. Whether that leaves
        # bigger free blocks depends on how cut up memory was: kcompactd may have
        # tidied it already (run 4 Dec: woke 4 times by itself, free blocks the
        # same before and after), so /proc/buddyinfo is only reported
        out = e.run("cat /proc/buddyinfo; echo 1 > /proc/sys/vm/compact_memory; "
                    "grep -E '^(compact_|pgmigrate_)' /proc/vmstat; cat /proc/buddyinfo", 240) or []
        R["compact"] = [re.sub(r"\s+", " ", l.strip()) for l in out if l.strip()]
        for l in R["compact"]:
            say("  " + l)
        v = {m.group(1): int(m.group(2)) for m in (re.match(r"((?:compact|pgmigrate)_\w+) (\d+)$", l) for l in R["compact"]) if m}
        bi = [[int(x) for x in l.split()[4:]] for l in R["compact"] if l.startswith("Node 0, zone Normal")]
        big = lambda c: sum(n << o for o, n in enumerate(c) if o >= 2)   # pages in free blocks of 4 or more
        step("compaction", v.get("compact_migrate_scanned", 0) > 0 and v.get("compact_isolated", 0) > 0
             and v.get("pgmigrate_success", 0) > 0,
             "migrate_scanned %s, isolated %s, pages moved %s (failed %s), kcompactd woke %s times; "
             "pages free in blocks of 4+: %s -> %s"
             % (v.get("compact_migrate_scanned"), v.get("compact_isolated"), v.get("pgmigrate_success"),
                v.get("pgmigrate_fail"), v.get("compact_daemon_wake"),
                big(bi[0]) if bi else "?", big(bi[1]) if len(bi) == 2 else "?"))
    if "--lock" in sys.argv:
        # --lock: the lock screen (the big clock), as the iPod shows it after
        # the screen was off: Power twice; then pulled down slowly from the
        # middle towards home, with screenshots part-way (kit-20 on the iPod:
        # the clock was black and blurred, and this pull flickered)
        e.key("p"); time.sleep(10)
        e.key("p"); time.sleep(15)
        e.shot("10-lock")
        e.touch(150, 239 - 120, True); time.sleep(0.3)
        for k in range(1, 13):
            e.touch(150 + k * 20, 239 - 120, None); time.sleep(0.25)
            if k in (3, 6, 9, 12):
                e.shot("10-lock-pull-%02d" % k)
        e.touch(390, 239 - 120, False); time.sleep(10)
        e.shot("10-lock-after")
    if "--buttons" in sys.argv:
        # --buttons (kit-23): the iPod's buttons in Sailfish (kit-22 on the
        # iPod: Power, Home and the volume keys did nothing). Sailfish starts
        # at its lock screen. Once it is up (the init's mcetool settings, a
        # minute after the compositor) the lock screen goes dark by itself
        # after 30 s (the backlight off: mce, buttons.c's backlight device);
        # a short Home turns it on again (nano-homekey); a slow swipe up
        # unlocks; Home in front of an app shows the home screen with the
        # app's card; Power turns the screen off, and on to the lock screen
        from PIL import Image, ImageChops, ImageStat
        dif = lambda a, b: ImageStat.Stat(ImageChops.difference(Image.open(a).convert("L"), Image.open(b).convert("L"))).mean[0]
        m = e.wait(r"sfreal: the screen goes off after a minute without a touch", 300)
        step("screen_off_allowed", bool(m) and "Sailfish: start script and Home button from this linux.bin" in e.text()
             and "sfreal: the backlight follows mce" in e.text(),
             "the init's line %s, stage 1 copied the init, the backlight follows mce" % ("seen" if m else "missing"))
        st = lambda: " ".join("\n".join(e.run("mcetool | grep -E 'Display state|Keypad lock'; "
                                              "echo BL $(cat /sys/class/backlight/nano7-backlight/brightness)", 60) or []).split())
        bl = lambda: ("\n".join(e.run("dmesg | grep 'nano7-buttons: backlight' | tail -n 1", 60) or [])).strip()
        R["mce_after_start"] = [l.strip() for l in (e.run("mcetool | grep -E 'never blank|Blank inhibit|Dim timeout|"
                                                          "Blank from lockscreen|als mode|ps mode'", 60) or [])]
        # 1. the screen goes dark by itself (the lock screen after 30 s; at
        # the iPod's speed Sailfish can be unlocked by then: after a minute)
        s = ""
        for k in range(12):
            time.sleep(5)
            s = st()
            if re.search(r"Display state: off", s):
                break
        step("screen_goes_off", "Display state: off" in s and "backlight off" in bl(), "mce: %s; kernel: %s" % (s, bl()))
        # 2. Home turns it on (locked or not, as mce had it: it locks 30 s
        # after the screen went off)
        e.key("home"); time.sleep(10)
        s = st()
        e.shot("11-home-wakes")
        step("home_wakes", "Display state: on" in s and "backlight on" in bl(),
             "mce: %s; kernel: %s (shots/11-home-wakes.png)" % (s, bl()))
        # the rest of this test with three minutes before the screen dims
        # (apps open untouched here)
        e.run("mcetool --set-dim-timeout=180 >/dev/null", 60)
        # 3. a slow swipe up from the bottom unlocks (to the home screen)
        if "Keypad lock: locked" in s:
            e.pswipe(120, 400, 120, 100, n=30); time.sleep(12)
        s = st()
        e.shot("12-unlocked")
        step("unlocked", "Keypad lock: unlocked" in s, "mce: %s (shots/12-unlocked.png)" % s)
        # 4. Home in front of an app (Calculator): the home screen, the app
        # still open as its card
        e.run("invoker --type=silica-qt5 /usr/bin/jolla-calculator", 30)
        for k in range(12):
            time.sleep(10)
            if any(re.match(r"^\d+", l.strip()) for l in (e.run("pidof jolla-calculator", 60) or [])):
                break
        time.sleep(25)
        b = e.shot("13-calculator")
        e.key("home"); time.sleep(10)
        a = e.shot("13-after-home-key")
        alive = any(re.match(r"^\d+", l.strip()) for l in (e.run("pidof jolla-calculator", 60) or []))
        step("home_key", dif(b, a) > 3 and alive and "nano-homekey: \"" not in e.text(),
             "screen changed by %.1f (Calculator to home, shots/13-*), Calculator still open: %s" % (dif(b, a), alive))
        # 5. Power: off; Power again: on, at the lock screen (a press can be
        # lost in NanoEmu's PMU model, "ignored a garbled PMU read": one more)
        for k in range(2):
            e.key("p"); time.sleep(8)
            s = st()
            if "Display state: off" in s:
                break
        step("power_off", "Display state: off" in s and "backlight off" in bl() and k == 0,
             "mce: %s; kernel: %s; presses %d" % (s, bl(), k + 1))
        for k in range(2):
            e.key("p"); time.sleep(12)
            s = st()
            if "Display state: on" in s:
                break
        e.shot("14-lock-via-power")
        step("power_on_lock", "Display state: on" in s and "Keypad lock: locked" in s and "backlight on" in bl() and k == 0,
             "mce: %s; kernel: %s; presses %d (shots/14-lock-via-power.png)" % (s, bl(), k + 1))
        e.pswipe(120, 400, 120, 100, n=30); time.sleep(12)
        s = st()
        e.shot("14-unlocked")
        step("unlocked_again", "Keypad lock: unlocked" in s, "mce: %s" % s)
        # 6. Volume: Sailfish has no sound on the iPod (no audio server), so
        # nothing to change; nothing may stop
        e.key("up"); time.sleep(4); e.shot("15-volume-up")
        step("dsme_running", "dsme stopped" not in e.text()
             and any(re.match(r"^\d+", l.strip()) for l in (e.run("pidof dsme-server", 60) or [])),
             "dsme (mce's system state) still running")
    if "--settings-pages" in sys.argv:
        # --settings-pages (kit-23): Settings as the iPod shows it, reached by
        # taps (jolla-settings has no D-Bus call for a page): System
        # settings (Display, Shortcuts, About device; no location, sound,
        # network...), About device (Apple, iPod nano (7th generation),
        # 1.1.6.27; no disk circle, IMEI or type approval) and Display
        # (brightness and blank after; no adaptive brightness, charger or
        # orientation). Sailfish starts locked: unlocked first
        txt = e.text()
        R["settings_init"] = re.findall(r"sfreal: Settings: .*", txt)[:1]
        step("settings_init", bool(re.search(r"sfreal: Settings: 6 entry files; Display 3 hidden, About 7 changed", txt)),
             "the init: %s" % R["settings_init"])
        e.run("mcetool --set-tklock-mode=unlocked >/dev/null 2>&1; kill $(pidof jolla-settings) 2>/dev/null; sleep 3", 60)
        e.run("invoker --type=silica-qt5 /usr/bin/jolla-settings", 30)
        for k in range(12):
            time.sleep(10)
            if any(re.match(r"^\d+", l.strip()) for l in (e.run("pidof jolla-settings", 60) or [])):
                break
        time.sleep(30)
        e.shot("14-settings")
        e.ptap(60, 366); time.sleep(35)          # System settings
        e.shot("14-system-settings")
        e.ptap(100, 204); time.sleep(35)         # About device
        e.shot("15-about")
        e.ptap(8, 22); time.sleep(25)            # back (the page indicator)
        e.ptap(70, 100); time.sleep(35)          # Display
        e.shot("16-display")
        R["about_files"] = [l.strip() for l in (e.run("cat /etc/os-release /etc/hw-release", 60) or [])]
        e.run("kill $(pidof jolla-settings) 2>/dev/null; sleep 5", 60)
    if TZ_ARG:
        # the time zone from iOS/timezone: the init's line, then what the
        # shell, lipstick and an app started now get (TZ, /etc/localtime)
        want = TZ_ARG if TZ_ARG not in ("none",) and "/" in TZ_ARG and TZ_ARG != "Mars/Olympus" else "UTC"
        line = re.findall(r"sfreal: time zone: .*", e.text())[:1]
        out = [l.strip() for l in (e.run("date '+%Y-%m-%d %H:%M %Z'; date -u '+%H:%M UTC'; readlink /etc/localtime; cat /etc/timezone; "
                                         "tr '\\000' '\\n' < /proc/$(pidof lipstick | cut -d' ' -f1)/environ | grep '^TZ='", 60) or [])]
        R["timezone"] = {"line": line, "out": out}
        e.shot("17-timezone")
        if "--tz-clock" in sys.argv:
            # the Clock app in that zone too (unlocked first: Sailfish
            # starts locked)
            e.run("mcetool --set-tklock-mode=unlocked >/dev/null 2>&1", 30)
            e.run("invoker --type=silica-qt5 /usr/bin/jolla-clock", 30)
            for k in range(12):
                time.sleep(10)
                if any(re.match(r"^\d+", l.strip()) for l in (e.run("pidof jolla-clock", 60) or [])):
                    break
            time.sleep(30)
            e.shot("17-clock")
            out += [l.strip() for l in (e.run("date '+%H:%M %Z'", 30) or [])]
        step("timezone", bool(line) and line[0].startswith("sfreal: time zone: %s (" % want)
             and ("TZ=%s" % want) in out and ("/usr/share/zoneinfo/%s" % want) in out,
             "the init: %s; %s (shots/17-timezone.png)" % (line, out))
    if "--ambience" in sys.argv:
        # --ambience (with --ipod-add .../ambience.png=Sailfish/ambience.png
        # and ambience.txt): Jolla's ambience from the iPod's disk as the
        # wallpaper, with its colours
        txt = e.text()
        step("ambience", "android-stage1: ambience: Sailfish/ambience.png" in txt
             and re.search(r"sfreal: wallpaper: \w+ \(Jolla's ambience", txt) is not None,
             "stage 1 bound it, the init set it: %s" % (re.findall(r"sfreal: wallpaper: .*", txt)[:1]))
    for k, name in (("home", "06-key-home"), ("up", "07-key-volup"), ("p", "08-key-power")):
        e.key(k); time.sleep(10); e.shot(name)
    step("still_running", e.p.poll() is None and "lipstick stopped" not in e.text(), "after the keys")
    e.key("home", hold=2.6)
    ok = e.wait(r"Home held for 2 seconds, restarting the iPod", 30)
    step("hold_home_restart", bool(ok), "kernel: %s" % ("'Home held for 2 seconds, restarting the iPod'" if ok else "no restart message"))
finally:
    txt = e.text()
    bad = [p for p in ("Illegal instruction", "SIGILL", "Out of memory", "oom-kill", "Kernel panic") if p in txt]
    try:
        e.cmd("quit")
    except Exception:
        pass
    try:
        e.p.wait(20)
    except Exception:
        e.p.kill()
    step("no_crash", not bad, "found: %s" % (bad or "none of SIGILL, OOM kill, kernel panic"))
    step("flash_unchanged", hashlib.sha256(open(store, "rb").read()).hexdigest() == sha_before, "")
    json.dump(R, open(os.path.join(W, "result.json"), "w"), indent=1)
    print("RESULT %s" % ("PASS" if not fails else "FAIL " + ",".join(fails)))
sys.exit(1 if fails else 0)
