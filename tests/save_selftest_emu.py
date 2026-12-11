#!/usr/bin/env python3
"""The save driver's self-test (nano7_save.selftest=1) in NanoEmu: what the
first iPod try of saving would do.

  tests/save_selftest_emu.py LINUX_BIN QEMU WORKDIR [live]
      (LINUX_BIN: make os-tiles SAVE=1 TILE_ARGS="logger_lite.min=4 nano7_save.selftest=1")

With "live" the second granted band is one that holds blocks of the volume
(a wrong grant): the driver must then say "saving off", run no self-test
and change no page at all.

The test flash grants two bands (tests/nand_store.py --pool 2 --pool-stale 1:
the first needs an erase and holds old pages). At start the driver erases the
first band, programs a test pattern into one 64 KB stripe, reads it back,
compares data and metadata, and erases the band again; /dev/nandsave is not
made. Checked: the kernel says "self-test PASSED"; afterwards the first band
holds no pages at all, the second band is as it was, and no page outside the
pool changed.
"""
import os, re, struct, sys, time

BIN, Q, W = (os.path.abspath(a) for a in sys.argv[1:4])
LIVE = sys.argv[4:5] == ["live"]
T = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, T)
os.makedirs(W, exist_ok=True)
src = open(os.path.join(T, "linux_tile_emu.py")).read()
src = src[:src.index("\ne = Emu()")]
d = os.path.join(W, "vol")
args = [sys.executable, os.path.join(T, "nand_store.py"), d, "--mb", "48", "--pool", "2", "--pool-stale", "1"]
if LIVE:
    args += ["--pool-live", "1"]
src = src.replace('[sys.executable, os.path.join(T, "nand_store.py"), d, "--mb", "48"]', repr(args))
g = {"__file__": os.path.join(T, "linux_tile_emu.py"), "__name__": "selftest", "d": d}
sys.argv = [g["__file__"], BIN, Q, W]
exec(compile(src, g["__file__"], "exec"), g)

REC = 0x80 + 4 * 4096


def records(path):
    out, b = {}, open(path, "rb").read()
    for i in range(len(b) // REC):
        h = struct.unpack_from("<4I16I", b, i * REC)
        if h[0] == 0x4750374E:
            out[(h[1], h[2])] = b[i * REC:(i + 1) * REC]
    return out


store = os.path.join(d, "store.bin")
before = records(store)
lines = open(os.path.join(d, "pool.txt")).read().split("\n")
pool = [int(l.split()[0]) for l in lines[1:] if l.strip()]
band0, band1 = pool[0], pool[1]
fails = []


def step(k, ok, note=""):
    print("  %s %s %s" % ("PASS" if ok else "FAIL", k, note))
    if not ok:
        fails.append(k)


e = g["Emu"]()
try:
    if LIVE:
        m = e.wait(r"saving off: granted band (\d+) holds data of the volume", 120)
        step("refused", m and int(m.group(1)) == band1, m.group(0) if m else "no refusal line")
        step("shell", e.wait(r"nano7-boot: linux: a shell on the screen", 60))
        time.sleep(4)
        e.shot("01-hello")      # the hello with its "Save test:" lines, for a person to look at
        step("no_selftest", not re.search(r"self-test (PASSED|FAILED)", e.text()))
        step("no_nandsave", not re.search(r"saving on:", e.text()))
    else:
        m = e.wait(r"self-test (PASSED|FAILED)[^\n]*", 120)
        step("selftest", m and m.group(1) == "PASSED", m.group(0)[:160] if m else "no self-test line")
        step("no_nandsave", not re.search(r"saving on:", e.text()), "/dev/nandsave not made in self-test mode")
        step("shell", e.wait(r"nano7-boot: linux: a shell on the screen", 60))
        time.sleep(4)
        e.shot("01-hello")      # the hello with its "Save test:" lines, for a person to look at
finally:
    try:
        e.cmd("quit")
    except Exception:
        pass
    try:
        e.p.wait(30)
    except Exception:
        e.p.kill()

after = records(store)
band = lambda k: (k[1] >> 8) & 0x7ff
outside = [k for k in set(before) | set(after) if band(k) not in pool and before.get(k) != after.get(k)]
step("outside_untouched", not outside, "%d pages outside the pool differ" % len(outside))
if LIVE:
    changed = [k for k in set(before) | set(after) if before.get(k) != after.get(k)]
    step("nothing_changed", not changed, "%d pages differ" % len(changed))
    print("RESULT", "PASS" if not fails else "FAIL " + " ".join(fails))
    sys.exit(0)
b0 = [k for k in after if band(k) == band0]
step("band_erased_again", not b0 and any(band(k) == band0 for k in before),
     "band %d: %d old pages before, %d pages after" % (band0, sum(band(k) == band0 for k in before), len(b0)))
step("other_band_untouched", all(before.get(k) == after.get(k) for k in set(before) | set(after) if band(k) == band1))
print("RESULT", "PASS" if not fails else "FAIL " + " ".join(fails))
