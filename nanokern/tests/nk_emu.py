#!/usr/bin/env python3
"""nanokern in NanoEmu: its bundle in the Home tiles' boot slot (as Linux's
is), a test volume (tests/nand_store.py, files added with --add), the serial
console in OUT/log.txt, screenshots (turned to the sideways view) in
OUT/shots.

  nanokern/tests/nk_emu.py BUNDLE QEMU OUT SECONDS [--add SRC=DEST]...
NK_VOL_MB: the volume's size (48); NK_VOL_ARGS: more for nand_store.py
(--no-holes for big files: holes would land in them); NK_REUSE_VOL=1: the
volume already in OUT (a big one takes long to make); NK_RUN=FILE: run.txt
from FILE (in RAM, tests/nk_run.py) instead of the volume's. NK_CPU: QEMU's
-cpu (default cortex-a7, the iPod's FPU; another for a resume elsewhere).
"""
import os, sys, time
BIN, Q, W = (os.path.abspath(a) for a in sys.argv[1:4])
SECS = float(sys.argv[4])
ADDS = [sys.argv[i + 1] for i, a in enumerate(sys.argv) if a == "--add"]
R = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
T = os.path.join(R, "tests")
sys.path.insert(0, T)
os.makedirs(W, exist_ok=True)
src = open(os.path.join(T, "linux_tile_emu.py")).read()
src = src[:src.index("\ne = Emu()")]
d = os.path.join(W, "vol")
args = [sys.executable, os.path.join(T, "nand_store.py"), d, "--mb", os.environ.get("NK_VOL_MB", "48")] + os.environ.get("NK_VOL_ARGS", "").split()
for a in ADDS:
    args += ["--add", a]
if os.environ.get("NK_REUSE_VOL") and os.path.exists(os.path.join(d, "store.bin")):
    args = ["true"]		# the volume of the last run in OUT (the same files)
src = src.replace('[sys.executable, os.path.join(T, "nand_store.py"), d, "--mb", "48"]', repr(args))
# the CPU: the iPod's (MVFR 10110222 11111111 on its start screen: NEON,
# VFPv4, 32 D registers) is QEMU's cortex-a7; the Linux tiles' stand-in
# (no NEON, 16 D registers) is wrong for it. NK_CPU: another
cpu = 'CPU = "cortex-a7,neon=off,vfp-d32=off"'
assert cpu in src, "linux_tile_emu.py: no CPU line"
src = src.replace(cpu, "CPU = %r" % os.environ.get("NK_CPU", "cortex-a7"))
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import nk_run
EXTRA = os.environ.get("QEMU_EXTRA", "").split()
if os.environ.get("NK_RUN"):
    EXTRA += nk_run.blob(os.environ["NK_RUN"], os.path.join(W, "run.bin"))
src = src.replace('"-display", "none",', '"-display", "none"] + EXTRA + [')
# the boot slot as the tile writes it ("macosx" from the Mac OS X tile)
src = src.replace('n7slot.write_target(bytearray(open(BIN, "rb").read()), "linux")',
                  'n7slot.write_target(bytearray(open(BIN, "rb").read()), %r)' % os.environ.get("NK_SLOT", "macosx"))
g = {"__file__": os.path.join(T, "linux_tile_emu.py"), "__name__": "nk", "EXTRA": EXTRA}
sys.argv = [g["__file__"], BIN, Q, W]
exec(compile(src, g["__file__"], "exec"), g)
from PIL import Image
e = g["Emu"]()
t0 = time.time(); n = 0
try:
    while time.time() - t0 < SECS and e.p.poll() is None:
        time.sleep(float(os.environ.get("NK_SHOT_EVERY", min(5, SECS)))); n += 1
        ts = time.time()
        e.shot("%03d" % n)
        print("shot %03d at %.0f s (took %.1f s)" % (n, ts - t0, time.time() - ts), flush=True)
        p = os.path.join(W, "shots", "%03d.png" % n)
        Image.open(p).rotate(90, expand=True).save(p)
finally:
    e.p.kill()
print("log:", e.log)
