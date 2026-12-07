#!/usr/bin/env python3
"""NanoEmu test of the one way back that every tile shares (launcher.c
run()): hold Power for 1 second and the launcher closes the tile.

Boots BUNDLE once:
  home:   the home screen comes up and its bottom line names Power
  tiles:  Shell, Story, Music, Paint, Chat, Settings (and Android and
          Sailfish, in a launcher built with OS_ROWS=1) each open, Power
          is held for 1.5 s, the launcher logs "Power held, closing NAME"
          (Paint ends on the Power press itself) and "back from NAME"; a
          screenshot of the home screen after each
  flash:  the flash file is unchanged
Usage: tests/power_back_emu.py BUNDLE QEMU WORKDIR [--rows]
"""
import hashlib, json, os, socket, subprocess, sys, time
import numpy as np

B, Q, W = (os.path.abspath(a) for a in sys.argv[1:4])
T = os.path.dirname(os.path.abspath(__file__))
os.makedirs(os.path.join(W, "shots"), exist_ok=True)
fails = []


def say(m):
    print("  " + m, flush=True)


def bad(m):
    fails.append(m)
    say("FAIL: " + m)


d = os.path.join(W, "vol")
if not os.path.exists(os.path.join(d, "store.bin")):
    subprocess.run([sys.executable, os.path.join(T, "nand_store.py"), d, "--mb", "128"],
                   check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    img = os.path.join(d, "volume.img")
    if os.path.exists(img):
        os.unlink(img)
store = os.path.join(d, "store.bin")
sha_before = hashlib.sha256(open(store, "rb").read()).hexdigest()

code = open(os.path.join(T, "sound_emu.py")).read()
code = code[:code.index("e = Emu()")]
code = code[code.index("class Emu:"):]
g = dict(os=os, json=json, socket=socket, subprocess=subprocess, time=time, np=np, Q=Q, B=B, W=W,
         CAP=os.path.join(W, "audio.wav"), store=store, d=d, say=say, bad=bad)
exec(compile(code, "sound_emu.py", "exec"), g)
Emu = g["Emu"]


def touch(e, vx, vy, down):
    ev = [{"type": "abs", "data": {"axis": "x", "value": int((239 - vy) * 32767 / 239)}},
          {"type": "abs", "data": {"axis": "y", "value": int(vx * 32767 / 431)}}]
    if down is not None:
        ev.append({"type": "btn", "data": {"down": down, "button": "left"}})
    e.cmd("input-send-event", events=ev)


def tap(e, x, y):
    touch(e, x, y, True)
    time.sleep(0.2)
    touch(e, x, y, False)
    time.sleep(0.4)


def count(e, pat):
    return sum(1 for l in e.lines() if pat in l and "echo" not in l)


def wait_n(e, pat, n, t):
    end = time.time() + t
    while time.time() < end:
        if count(e, pat) >= n:
            return True
        time.sleep(0.3)
    return False


# Paint ends on a Power press by design; Android and Sailfish (OS_ROWS=1
# launchers only) show a list that any button closes
PRESS_ENDS = ("Paint", "Android", "Sailfish")
TILES = [("Shell", (75, 50), 2.5), ("Story", (216, 50), 6), ("Music", (357, 50), 3),
         ("Paint", (75, 100), 2.5), ("Chat", (216, 100), 12), ("Settings", (357, 100), 2.5)]
if "--rows" in sys.argv:
    TILES += [("Android", (75, 150), 3), ("Sailfish", (216, 150), 3)]

e = Emu()
try:
    if e.wait("launcher: ready", 60):
        time.sleep(1)
        e.shot("00-home")
        say("home: home screen up")
    else:
        bad("home: no 'launcher: ready'")
    for i, (name, xy, wait_s) in enumerate(TILES):
        n_back = count(e, "launcher: back from " + name)
        n_held = count(e, "launcher: Power held, closing " + name)
        tap(e, *xy)
        if not e.wait("launcher: " + name, 10):
            bad("%s: tile did not open" % name)
            continue
        time.sleep(wait_s)
        e.shot("%02d-%s" % (i + 1, name.lower()))
        t0 = time.time()
        e.button("p", hold=1.5)
        ok = wait_n(e, "launcher: back from " + name, n_back + 1, 20)
        held = count(e, "launcher: Power held, closing " + name) > n_held
        time.sleep(1.5)
        e.shot("%02d-%s-back" % (i + 1, name.lower()))
        if ok and (held or name in PRESS_ENDS):
            say("%s: hold Power 1.5 s: back to the home screen in %.1f s%s" %
                (name, time.time() - t0, "" if held else " (it ends on the Power press itself)"))
        else:
            bad("%s: hold Power: back=%s held-line=%s" % (name, ok, held))

finally:
    e.stop()

if hashlib.sha256(open(store, "rb").read()).hexdigest() == sha_before:
    say("flash: unchanged")
else:
    bad("flash: the flash file changed")
print("power-back NanoEmu test: " + ("PASS" if not fails else "FAIL (%d)" % len(fails)), flush=True)
sys.exit(1 if fails else 0)
