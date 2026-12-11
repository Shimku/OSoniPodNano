#!/usr/bin/env python3
"""webOS 1.4.5 in the Linux tile, in NanoEmu: the webOS kit's iPod/webOS
folder on the test volume, started the way a person starts it.

  webos/tests/webos_emu.py LINUX_BIN QEMU OUT WEBOS_SQFS KIT_IPOD_WEBOS_DIR

LINUX_BIN: the os-tiles linux.bin (with System V IPC); WEBOS_SQFS: made by
webos/mkwebos.py; the folder has webos.sh, touchhid, fbshim.so, fbscale.
Steps (screenshots in OUT/shots for a person to look at):
  start     "webos" typed in the Linux tile's shell (the nano-shrc command)
  logo      the Palm logo, then the first screen (the dock): the screen is
            no longer black or the logo by 6 minutes
  dock      a tap on the dock's middle icon (Email) changes the screen
  back      Play/Pause (Back, the gesture event) changes the screen
  launcher  a tap on the dock's right end (the launcher) changes the screen
  power     Power twice: the lock screen
  always    no STOPPED from webos.sh, no Oops, segfault or OOM kill, and
            LunaSysMgr still running at the end
"""
import os, re, sys, time

BIN, Q, W, SQFS, KD = (os.path.abspath(a) for a in sys.argv[1:6])
R = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
T = os.path.join(R, "tests")
sys.path.insert(0, T)
os.makedirs(W, exist_ok=True)
src = open(os.path.join(T, "linux_tile_emu.py")).read()
src = src[:src.index("\ne = Emu()")]
d = os.path.join(W, "vol")
args = [sys.executable, os.path.join(T, "nand_store.py"), d, "--mb", "280", "--add", SQFS + "=webOS/webos.sqfs"]
for f in ("webos.sh", "touchhid", "fbshim.so", "fbscale"):
    args += ["--add", os.path.join(KD, f) + "=webOS/" + f]
src = src.replace('[sys.executable, os.path.join(T, "nand_store.py"), d, "--mb", "48"]', repr(args))
g = {"__file__": os.path.join(T, "linux_tile_emu.py"), "__name__": "webos"}
sys.argv = [g["__file__"], BIN, Q, W]
exec(compile(src, g["__file__"], "exec"), g)
from PIL import Image, ImageChops, ImageStat  # noqa: E402

fails = []


def step(k, ok, note=""):
    print("  %s %s %s" % ("PASS" if ok else "FAIL", k, note), flush=True)
    if not ok:
        fails.append(k)


def diff(a, b):
    return ImageStat.Stat(ImageChops.difference(Image.open(a).convert("RGB"), Image.open(b).convert("RGB"))).mean[0]


def mean(a):
    return ImageStat.Stat(Image.open(a).convert("L")).mean[0]


def shot(name):
    e.shot(name)
    return os.path.join(g["SHOTS"], name + ".png")


e = g["Emu"]()
try:
    step("shell", e.wait(r"nano7-boot: linux: a shell on the screen", 120))
    time.sleep(6)
    for ch in "webos":
        e.tap(*g["KEYS"][ch])
    e.tap(*g["KEYS"]["enter"])
    tap = lambda px, py: e.tap(py, 239 - px)   # webOS is upright; the view helper is landscape
    step("start", e.wait(r"webos: start", 60), "webos.sh began")
    logo = None
    first = None
    t0 = time.time()
    while time.time() - t0 < 360 and "webos: STOPPED" not in e.text():
        time.sleep(20)
        s = shot("t%03d" % (time.time() - t0))
        m = mean(s)
        # the Palm logo: dark, a little light (it glows: 1.6 to 5.5 seen, 8 Dec)
        if logo is None and 0.5 < m < 40:
            logo = s
        if logo is not None and m > 60 and diff(logo, s) > 20:
            first = s
            break
    step("first_screen", first is not None, "%.0f s after webos" % (time.time() - t0) if first else "not by 6 minutes")
    if first:
        time.sleep(20)
        a = shot("01-dock")
        tap(120, 404)
        time.sleep(15)
        b = shot("02-after-dock-tap")
        step("dock", diff(a, b) > 8, "the dock's middle icon (Email): difference %.1f" % diff(a, b))
        time.sleep(20)
        c = shot("03-app")
        e.key("spc")
        time.sleep(15)
        dd = shot("04-after-back")
        step("back", diff(c, dd) > 4, "Play/Pause (Back): difference %.1f" % diff(c, dd))
        tap(220, 404)
        time.sleep(15)
        f = shot("05-after-launcher-tap")
        step("launcher", diff(dd, f) > 4, "the dock's right end: difference %.1f" % diff(dd, f))
        e.key("p")
        time.sleep(8)
        e.key("p")
        time.sleep(10)
        h = shot("06-after-power-twice")
        step("power", diff(f, h) > 4, "Power twice (the lock screen): difference %.1f" % diff(f, h))
    t = e.text()
    step("no_stop", "webos: STOPPED" not in t and "LunaSysMgr ended" not in t,
         ([l for l in t.splitlines() if "webos: STOPPED" in l or "LunaSysMgr ended" in l] or [""])[0][-120:])
    bad = [l for l in t.splitlines() if re.search(r"Oops|segfault|Out of memory|oom-kill|Kernel panic", l)]
    step("no_crash", not bad, bad[0][-120:] if bad else "none of Oops, segfault, OOM kill, kernel panic")
    for l in t.splitlines():
        if "webos:" in l:
            print("   ", l[l.find("]") + 1:].strip()[:160])
finally:
    try:
        e.cmd("quit")
    except Exception:
        pass
    try:
        e.p.wait(30)
    except Exception:
        e.p.kill()
print("RESULT", "PASS" if not fails else "FAIL " + " ".join(fails))
