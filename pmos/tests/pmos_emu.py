#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""postmarketOS on the iPod nano in NanoEmu, started the way the tile
starts it: the OS tiles' linux.bin with the boot target in its slot
(tests/n7slot.py), the image on a test flash volume.

  pmos_emu.py LINUX_BIN QEMU WORKDIR PMOS_SQFS [--target sailfish|pmos]

  start:    stage 1 starts the image, its /init runs (pmos: stage 2)
  openrc:   OpenRC's default runlevel is reached (pmos: OpenRC default ...)
  redraw:   stage 1's status lines leave, buffyboard draws its keys again
  console:  the console is not blank
  keyboard: buffyboard's keyboard is drawn at the bottom
  hello:    tty1's text (/dev/vcs1): fastfetch's lines, no ERROR
  type:     "uname" and enter on buffyboard's keys: "Linux" on tty1
Needs a test image (PMOS_TEST_SHELL=1 mkpmos.py image ...): a root shell on
the serial console reads tty1's text.
  back:     hold Home 2.5 s: the kernel restarts the iPod
  always:   no panic, nothing killed for memory, flash file unchanged
Screenshots in WORKDIR/shots, the panel's way up (portrait).
"""
import hashlib, json, os, re, socket, subprocess, sys, time

BIN, Q, W, IMG = (os.path.abspath(a) for a in sys.argv[1:5])
TARGET = sys.argv[sys.argv.index("--target") + 1] if "--target" in sys.argv else "pmos"
UI = sys.argv[sys.argv.index("--ui") + 1] if "--ui" in sys.argv else "console"
REPO = os.environ.get("NANO7_REPO", os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))
T = os.path.join(REPO, "tests")
sys.path.insert(0, T)
import n7slot  # noqa: E402
SHOTS = os.path.join(W, "shots")
os.makedirs(SHOTS, exist_ok=True)
CPU = "cortex-a7,neon=off,vfp-d32=off"
R = {"bin": BIN, "image": IMG, "steps": {}}
fails = []


def say(m):
    print("  [%s] %s" % (time.strftime("%H:%M:%S"), m), flush=True)


def step(k, ok, note=""):
    R["steps"][k] = {"ok": bool(ok), "note": note}
    say("%s %s %s" % ("PASS" if ok else "FAIL", k, note))
    if not ok:
        fails.append(k)


path = "Sailfish/sailfish.sqfs" if TARGET == "sailfish" else "postmarketOS/pmos.sqfs"
d = os.path.join(W, "vol")
mb = os.path.getsize(IMG) // (1 << 20) + 24
subprocess.run([sys.executable, os.path.join(T, "nand_store.py"), d, "--mb", str(mb), "--add", IMG + "=" + path],
               check=True, stdout=subprocess.DEVNULL)
os.path.exists(os.path.join(d, "volume.img")) and os.unlink(os.path.join(d, "volume.img"))
store = os.path.join(d, "store.bin")
sha_before = hashlib.sha256(open(store, "rb").read()).hexdigest()
bundle = os.path.join(W, "linux-slot.bin")
open(bundle, "wb").write(n7slot.write_target(bytearray(open(BIN, "rb").read()), TARGET))


class Emu:
    def __init__(self):
        self.log = os.path.join(W, "log.txt")
        self.qmp = "/tmp/n7qmp-%d.sock" % os.getpid()
        if os.path.exists(self.qmp):
            os.unlink(self.qmp)
        m = "nano7,entry=0x0a000000,cpsr=0xd3,nand-store=%s" % store
        self.inp = os.path.join(W, "console-in.txt")
        open(self.inp, "w").close()
        self.n = 0
        self.p = subprocess.Popen(
            [Q, "-M", m, "-cpu", CPU, "-device", "loader,file=%s,addr=0x0a000000,force-raw=on" % bundle,
             "-device", "loader,file=%s/map.bin,addr=0x0be80000,force-raw=on" % d,
             "-display", "none", "-qmp", "unix:%s,server,nowait" % self.qmp],
            cwd=W, env=dict(os.environ, NANO7_CTL_FILE=self.inp), stdout=open(self.log, "w"), stderr=subprocess.STDOUT)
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
        self.t0 = time.time()

    def cmd(self, ex, **a):
        self.f.write(json.dumps({"execute": ex, "arguments": a} if a else {"execute": ex}) + "\n")
        self.f.flush()
        while True:
            r = json.loads(self.f.readline())
            if "return" in r or "error" in r:
                return r

    def run(self, line, t=30):
        """a command on the test image's serial shell (PMOS_TEST_SHELL=1): its output lines"""
        self.n += 1
        mark = "ZZ%dQ" % self.n
        start = len(self.text())
        with open(self.inp, "a") as f:
            f.write("%s; echo %s\n" % (line, mark.replace("Q", "\"\"Q")))
        end = time.time() + t
        while time.time() < end:
            out = self.text()[start:]
            if re.search(r"^%s" % mark, out, re.M):
                return [l for l in out.splitlines() if mark not in l and "ZZ%d" % self.n not in l]
            time.sleep(0.5)
        return None

    def text(self):
        return open(self.log, errors="replace").read()

    def wait(self, pat, sec):
        end = time.time() + sec
        while time.time() < end and self.p.poll() is None:
            m = re.search(pat, self.text())
            if m:
                return m
            time.sleep(0.5)
        return None

    def shot(self, name):
        from PIL import Image
        ppm = os.path.join(W, "s.ppm")
        self.cmd("screendump", filename=ppm)
        im = Image.open(ppm).convert("RGB")
        if im.width > im.height:        # the screendump may be the panel turned to landscape
            im = im.rotate(-90, expand=True)
        im.save(os.path.join(SHOTS, name + ".png"))
        os.unlink(ppm)
        return im

    def touch(self, px, py, down):
        """px, py: the panel's pixel, portrait (240 x 432)"""
        ev = [{"type": "abs", "data": {"axis": "x", "value": int(px * 32767 / 239)}},
              {"type": "abs", "data": {"axis": "y", "value": int(py * 32767 / 431)}}]
        if down is not None:
            ev.append({"type": "btn", "data": {"down": down, "button": "left"}})
        self.cmd("input-send-event", events=ev)

    def tap(self, px, py):
        self.touch(px, py, True); time.sleep(0.12); self.touch(px, py, False); time.sleep(0.35)

    def ltap(self, vx, vy):
        """the console's view, turned (432 x 240, Home on the right)"""
        self.tap(239 - vy, vx)

    def key(self, k, hold=0.15):
        self.cmd("input-send-event", events=[{"type": "key", "data": {"down": True, "key": {"type": "qcode", "data": k}}}])
        time.sleep(hold)
        self.cmd("input-send-event", events=[{"type": "key", "data": {"down": False, "key": {"type": "qcode", "data": k}}}])
        time.sleep(0.6)


# buffyboard's keyboard as the image sets it (pmos/rootfs/init: 55% of the
# height, 48 dpi; --bb PCT:DPI for another), sideways: its keys' centres in
# the turned 432 x 240 view, worked out as LVGL lays out the terminal layout
# (rows fill the width, each key its share of units; border, margin and gap
# in LVGL's dpx)
BB = sys.argv[sys.argv.index("--bb") + 1] if "--bb" in sys.argv else "55:48"
ROWS = [["ctrl", 3, "alt", 3, "up", 3, "down", 3, "left", 3, "right", 3],
        [k for c in "qwertyuiop" for k in (c, 2)],
        [k for c in "asdfghjkl" for k in (c, 2)],
        ["shift", 3] + [k for c in "zxcvbnm" for k in (c, 2)] + ["bksp", 3],
        ["123", 3, "space", 7, "prompt", 3, "enter", 3]]


def bb_keys(spec):
    pct, dpi = (int(x) for x in spec.split(":"))
    dpx = lambda n: max(1, (dpi * n + 80) // 160)
    kb_h = 240 * pct // 100 if 20 <= pct <= 80 else 120
    m = dpx(2) + dpx(20)            # pmos-dark: border 2, pad 20, gap 10
    gap = dpx(10)
    x0, y0, w, h = m, 240 - kb_h + m, 432 - 2 * m, kb_h - 2 * m
    rh = (h - 4 * gap) / 5
    out = {}
    for r, row in enumerate(ROWS):
        names, units = row[0::2], row[1::2]
        uw = (w - gap * (len(names) - 1)) / sum(units)
        x = x0
        for n, u in zip(names, units):
            out[n] = (int(x + u * uw / 2), int(y0 + r * (rh + gap) + rh / 2))
            x += u * uw + gap
    return out


def mean(im, box=None):
    from PIL import ImageStat
    return ImageStat.Stat(im.convert("L").crop(box) if box else im.convert("L")).mean[0]


def diff(a, b, box=None):
    from PIL import ImageChops
    if box:
        a, b = a.crop(box), b.crop(box)
    return mean(ImageChops.difference(a, b))


e = Emu()
try:
    step("start", bool(e.wait(r"pmos: stage 2 at", 240)), "stage 2 ran")
    m = e.wait(r"pmos: OpenRC default runlevel reached at ([0-9.]+) s, (.*)", 600)
    step("openrc", bool(m), ("at %s s, %s" % (m.group(1), m.group(2).strip())) if m else "not in 10 minutes")
    # stage 1's status lines leave 15 s after OpenRC's default runlevel;
    # then buffyboard draws its keyboard again
    m = e.wait(r"pmos: status lines gone after (\d+) s", 90)
    step("redraw", bool(m), ("status lines gone, %s drawn again (%s s)" % ("X" if UI == "sxmo" else "buffyboard", m.group(1))) if m else "no line")
    if UI == "sxmo":
        # Sxmo: X and dwm up, something on the screen; then its log and memory
        time.sleep(15)
        a = e.shot("01-sxmo")
        # Sxmo's desktop is black: its bar at the top is what shows
        lit = sum(1 for v in a.convert("L").crop((0, 0, 240, 28)).getdata() if v > 128)
        step("screen", lit > 40, "%d lit pixels in the bar" % lit)
        ps = " ".join(e.run("ps -o args | grep -E 'Xorg|dwm|sxmo|svkbd|lisgd|dunst|conky' | grep -v grep") or [])
        step("x", "Xorg" in ps, ps[:200])
        step("dwm", "dwm" in ps, "")
        for c in ("free -m", "tail -n 15 /var/log/Xorg.0.log /home/user/.local/state/Xorg.0.log 2>/dev/null",
                  "tail -n 25 /home/user/.local/state/tinydm.log 2>/dev/null",
                  "ps -o rss,args | sort -rn | head -n 15") + tuple(
                      c for c in os.environ.get("PMOS_DEBUG_CMDS", "").split(";;") if c):
            out = e.run(c)
            say("$ %s\n      %s" % (c, "\n      ".join(out or ["(no answer)"])))
        # Sxmo's buttons: Volume Down shows the keyboard (svkbd), Volume Up
        # the menu; each once, a screenshot of each, then back
        # (NanoEmu's iPod buttons: the arrow keys up and down are Volume + and -)
        e.key("down"); time.sleep(4); e.shot("02-sxmo-keyboard")
        e.key("down"); time.sleep(2)
        e.key("up"); time.sleep(4); e.shot("03-sxmo-menu")
        out = e.run("ps -o args | grep -E 'svkbd|dmenu|lisgd' | grep -v grep")
        say("after the buttons: %s" % " | ".join(out or []))
        e.key("up"); time.sleep(2)
        time.sleep(20)
        e.shot("04-sxmo-a-minute-in")
        e.key("home", hold=2.6)
        step("back", bool(e.wait(r"Home held for 2 seconds", 20)), "Home held 2.6 s")
        raise SystemExit
    time.sleep(4)
    a = e.shot("01-console")
    for c in ("cat /sys/class/tty/tty0/active", "ps -o pid,stat,tty,args | grep -v ' \\[' | tail -n 25",
              "cat /sys/module/nano7_lcd/parameters/status | head -c 80") + tuple(
                  c for c in os.environ.get("PMOS_DEBUG_CMDS", "").split(";;") if c):
        out = e.run(c)
        say("$ %s\n      %s" % (c, "\n      ".join(out or ["(no answer: not a test image?)"])))
    step("console", mean(a) > 3, "mean brightness %.1f" % mean(a))
    kb = mean(a, (0, 300, 240, 432))
    step("keyboard", kb > 20, "bottom part's brightness %.1f (buffyboard's keys)" % kb)
    # fastfetch's first screen on tty1 (its text, from /dev/vcs1)
    vcs = " ".join(e.run("cat /dev/vcs1 | tr -s ' '; echo") or [])
    # (postmarketOS calls itself Nura since 26.12: its os-release and motd)
    step("hello", re.search(r"OS (Nura|postmarketOS) v26", vcs) and "Hold Home" in vcs and "ERROR" not in vcs,
         "tty1: " + vcs[vcs.find("OS "):][:110])
    # --bb-try PCT:DPI,...: the keyboard at each of those settings (the
    # service restarted with them), a screenshot each, then back to BB
    if "--bb-try" in sys.argv:
        for spec in sys.argv[sys.argv.index("--bb-try") + 1].split(",") + [BB]:
            pct, dpi = spec.split(":")
            e.run("printf 'BUFFYBOARD_ROTATE=1\\nBUFFYBOARD_KEYBOARD_PERCENT=%s\\nBUFFYBOARD_DPI=%s\\nBUFFYBOARD_CONSOLEFONT=default8x9\\n' > /etc/conf.d/buffyboard; "
                  "rc-service buffyboard restart >/dev/null 2>&1; sleep 4" % (pct, dpi), 60)
            e.shot("bb-%s-%s" % (pct, dpi))
            say("bb %s: %s" % (spec, " ".join(e.run("ps -o args | grep '[b]uffyboard'") or [])))
    # "uname" and enter on buffyboard's keys (turned with the console: their
    # centres in the 432 x 240 view, bb_keys)
    before = e.shot("02-before-typing")
    keys = bb_keys(BB)
    for k in ("u", "n", "a", "m", "e", "enter"):
        e.ltap(*keys[k])
    time.sleep(3)
    after = e.shot("03-after-typing")
    vcs = " ".join(e.run("cat /dev/vcs1 | tr -s ' '; echo") or [])
    tail = vcs[vcs.rfind("uname"):] if "uname" in vcs else ""
    step("type", "Linux" in tail, "tty1 after typing: ..." + tail[:120])
    time.sleep(30)
    late = e.shot("04-a-minute-in")
    t = e.text()
    bad = [l for l in t.splitlines() if re.search(r"Kernel panic|Out of memory: Killed|Oops", l)]
    step("always", not bad, (bad or [""])[0][-120:])
    at = len(t)
    e.key("home", hold=2.6)
    step("back", bool(e.wait(r"Home held for 2 seconds", 20)), "Home held 2.6 s")
except SystemExit:
    pass
finally:
    e.p.kill()
    e.p.wait()
sha_after = hashlib.sha256(open(store, "rb").read()).hexdigest()
step("flash", sha_after == sha_before, "flash file unchanged")
json.dump(R, open(os.path.join(W, "result.json"), "w"), indent=1)
print("pmos NanoEmu test:", "PASS" if not fails else "FAIL " + " ".join(fails))
sys.exit(1 if fails else 0)
