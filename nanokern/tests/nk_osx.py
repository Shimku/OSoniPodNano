#!/usr/bin/env python3
"""Mac OS X under nanokern in NanoEmu, used by touch: the volume of an
nk_emu.py run in OUT (NK_REUSE_VOL), wait for the restored desktop, then
each tap in TAPS ("x,y" in the sideways 432 x 240 view, ";"-separated):
the tap ("d:x,y" a double tap), screenshots every second, and how long
until the picture settled.

  nanokern/tests/nk_osx.py BUNDLE QEMU OUT "290,66;d:100,90;s:50,100,150,100,1000;h:200,120,800;k:home;k:minus:1500" [SECONDS_EACH]
"""
import os, re, sys, time
BIN, Q, W = (os.path.abspath(a) for a in sys.argv[1:4])
# "x,y" a tap, "d:x,y" a double tap, in the sideways 432 x 240 view
# "s:x0,y0,x1,y1,ms" a finger slid (the trackpad), "h:x,y,ms" a press held
# still, then let go, "g:x0,y0,x1,y1,hold,ms" held still, then slid
# ("...@SEC" after any of them: watch it SEC seconds instead of SECONDS_EACH)
# "w:REGEX@SEC" waits (up to SEC seconds) for REGEX in the log, then a shot
TAPS = []
WAITS = []
for t in sys.argv[4].split(";"):
    if not t:
        continue
    WAITS.append(float(t.split("@")[1]) if "@" in t else None)
    t = t.split("@")[0]
    if t.startswith("w:"):
        TAPS.append((t[2:], 0, "wait"))
        continue
    if t.startswith("k:"):			# "k:minus" a button (NanoEmu's keys: minus, equal, home), "k:minus:1500" held 1.5 s, "k:minus+equal:2000" both
        k = t[2:].split(":")
        TAPS.append((k[0], int(k[1]) if len(k) > 1 else 200, "key"))
        continue
    if t[:2] in ("s:", "h:", "g:"):
        v = [int(a) for a in t[2:].split(",")]
        TAPS.append((v[0], v[1], (t[0], v)))
        continue
    dbl = t.startswith("d:")
    x, y = (int(v) for v in t[2 if dbl else 0:].split(","))
    TAPS.append((x, y, dbl))
EACH = float(sys.argv[5]) if len(sys.argv) > 5 else 40
# NK_UNTIL_IDLE=PCT: a step ends early once two of the kernel's 10 s stats
# lines after it say the iPod's CPU was PCT % idle or more (the Mac done:
# for slow runs, such as with the nanocache plugin; @SEC stays the most)
UNTIL_IDLE = float(os.environ.get("NK_UNTIL_IDLE", "0"))
H = os.path.dirname(os.path.abspath(__file__))
R = os.path.dirname(os.path.dirname(H))
T = os.path.join(R, "tests")
sys.path.insert(0, T)
sys.path.insert(0, H)
import nk_run
EXTRA = os.environ.get("QEMU_EXTRA", "").split()	# "-icount shift=2": about the iPod's speed
if os.environ.get("NK_RUN"):
    EXTRA += nk_run.blob(os.environ["NK_RUN"], os.path.join(W, "run.bin"))
src = open(os.path.join(T, "linux_tile_emu.py")).read()
src = src[:src.index("\ne = Emu()")]
src = src.replace('[sys.executable, os.path.join(T, "nand_store.py"), d, "--mb", "48"]', '["true"]')
src = src.replace('"-display", "none",', '"-display", "none"] + EXTRA + [')
# the CPU: the iPod's (MVFR 10110222 11111111 on its start screen: NEON,
# VFPv4, 32 D registers) is QEMU's cortex-a7; the Linux tiles' stand-in
# (no NEON, 16 D registers) is wrong for it. NK_CPU: another
cpu = 'CPU = "cortex-a7,neon=off,vfp-d32=off"'
assert cpu in src, "linux_tile_emu.py: no CPU line"
src = src.replace(cpu, "CPU = %r" % os.environ.get("NK_CPU", "cortex-a7"))
# the boot slot as the tile writes it ("macosx" from the Mac OS X tile)
src = src.replace('n7slot.write_target(bytearray(open(BIN, "rb").read()), "linux")',
                  'n7slot.write_target(bytearray(open(BIN, "rb").read()), %r)' % os.environ.get("NK_SLOT", "macosx"))
g = {"__file__": os.path.join(T, "linux_tile_emu.py"), "__name__": "nk", "EXTRA": EXTRA}
sys.argv = [g["__file__"], BIN, Q, W]
exec(compile(src, g["__file__"], "exec"), g)
from PIL import Image, ImageChops
e = g["Emu"]()
SH = os.path.join(W, "shots")
def grab(name):
    e.shot(name)
    p = os.path.join(SH, name + ".png")
    im = Image.open(p).rotate(90, expand=True)
    im.save(p)
    return im
try:
    t0 = time.time()
    if not e.wait(r"Mac OS X runs|the program runs on from", 300):
        print("no desktop in 300 s"); sys.exit(1)
    print("desktop at %.0f s" % (time.time() - t0), flush=True)
    time.sleep(8)
    prev = grab("00-desktop")
    for i, (x, y, dbl) in enumerate(TAPS, 1):
        ts = time.time()
        each = WAITS[i - 1] or EACH
        if isinstance(dbl, tuple) and dbl[0] == "s":
            x0, y0, x1, y1, ms = dbl[1]
            n = max(1, ms // 10)
            e.touch(x0, y0, True)
            for k in range(1, n + 1):
                time.sleep(0.01)
                e.touch(x0 + (x1 - x0) * k // n, y0 + (y1 - y0) * k // n, None)
            time.sleep(0.03); e.touch(x1, y1, False)
        elif isinstance(dbl, tuple) and dbl[0] == "g":
            x0, y0, x1, y1, hold, ms = dbl[1]	# held still, then slid: a drag
            n = max(1, ms // 10)
            e.touch(x0, y0, True); time.sleep(hold / 1000.0)
            for k in range(1, n + 1):
                time.sleep(0.01)
                e.touch(x0 + (x1 - x0) * k // n, y0 + (y1 - y0) * k // n, None)
            time.sleep(0.03); e.touch(x1, y1, False)
        elif isinstance(dbl, tuple) and dbl[0] == "h":
            e.touch(x, y, True); time.sleep(dbl[1][2] / 1000.0); e.touch(x, y, False)
        elif dbl == "wait":
            m = e.wait(x, each)
            print("wait %d (%s): %s after %.1f s" % (i, x, m.group(0) if m else "not seen", time.time() - ts), flush=True)
            prev = grab("%02d-wait" % i)
            continue
        elif dbl == "key" and "+" in x:	# "k:minus+equal:5000": buttons held together
            ev = lambda down: [{"type": "key", "data": {"down": down, "key": {"type": "qcode", "data": k}}} for k in x.split("+")]
            e.cmd("input-send-event", events=ev(True)); time.sleep(max(0, y / 1000.0 - 0.5))
            grab("%02d-held" % i)			# the screen while they are still held
            time.sleep(min(0.5, y / 1000.0)); e.cmd("input-send-event", events=ev(False))
        elif dbl == "key":
            e.key(x, hold=y / 1000.0)
        elif dbl:
            e.touch(x, y, True); time.sleep(0.08); e.touch(x, y, False); time.sleep(0.12)
            e.touch(x, y, True); time.sleep(0.08); e.touch(x, y, False)
        else:
            e.tap(x, y)
        last_change, n = None, 0
        log_at = len(e.text())
        while time.time() - ts < each:
            if UNTIL_IDLE:
                idle = [int(v) for v in re.findall(r"^stats \d+s .*?idle (\d+)%", e.text()[log_at:], re.M)]
                if len(idle) >= 2 and min(idle[-2:]) >= UNTIL_IDLE:
                    break
            time.sleep(1); n += 1
            im = grab("%02d-%02d" % (i, n))
            if ImageChops.difference(im.convert("RGB"), prev.convert("RGB")).getbbox():
                if last_change is None:
                    print("tap %d (%s,%s): first change %.1f s" % (i, x, y, time.time() - ts), flush=True)
                last_change = time.time() - ts
            prev = im
        print("tap %d (%s,%s): settled %s" % (i, x, y, "%.1f s" % last_change if last_change else "(no change)"), flush=True)
finally:
    # QEMU told to quit first, so plugins (nanocache) write their last
    # counts; killed if it has not in 20 s
    try:
        e.cmd("quit")
        e.p.wait(20)
    except Exception:
        pass
    e.p.kill()
print("log:", e.log)
