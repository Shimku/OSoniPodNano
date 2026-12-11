#!/usr/bin/env python3
"""The saving test's second step (save-test-2) in NanoEmu: what opening the
Save Test tile does the first time.

  tests/save2_emu.py LINUX_BIN QEMU WORKDIR [nopool]
      (LINUX_BIN: make os-tiles SAVE=1 TILE_ARGS="nano7.savetest=2")

The test volume has iOS/savetest2.img and iOS/savetest2-new.bin (1 MB
each, different bytes), and the test flash grants two bands
(tests/nand_store.py --pool 2 --pool-stale 1). The Linux shell's hello runs
/etc/savetest2.sh by itself: nanosave registers savetest2.img, the new
bytes go to /dev/nandsave and are read back. Checked: the hello says
"written and read back"; no page outside the pool changed; every new data
page carries one of savetest2.img's FTL blocks; the newest copy of each of
those blocks holds savetest2-new.bin's bytes for that place (what the
iPod's translation layer takes on at its next start). With "nopool" the map
grants nothing: the hello says so and no page changes at all.
"""
import hashlib, os, re, struct, sys, time

BIN, Q, W = (os.path.abspath(a) for a in sys.argv[1:4])
NOPOOL = sys.argv[4:5] == ["nopool"]
T = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, T)
os.makedirs(W, exist_ok=True)
src = open(os.path.join(T, "linux_tile_emu.py")).read()
src = src[:src.index("\ne = Emu()")]
d = os.path.join(W, "vol")
os.makedirs(d, exist_ok=True)

MB = 1 << 20
old = b"".join(hashlib.sha256(b"save-test-2 old %d" % i).digest() * 128 for i in range(MB // 4096))
new = b"".join(hashlib.sha256(b"save-test-2 new %d" % i).digest() * 128 for i in range(MB // 4096))
open(os.path.join(W, "savetest2.img"), "wb").write(old)
open(os.path.join(W, "savetest2-new.bin"), "wb").write(new)
args = [sys.executable, os.path.join(T, "nand_store.py"), d, "--mb", "48",
        "--add", os.path.join(W, "savetest2.img") + "=iOS/savetest2.img",
        "--add", os.path.join(W, "savetest2-new.bin") + "=iOS/savetest2-new.bin"]
if not NOPOOL:
    args += ["--pool", "2", "--pool-stale", "1"]
src = src.replace('[sys.executable, os.path.join(T, "nand_store.py"), d, "--mb", "48"]', repr(args))
src = src.replace('d = os.path.join(W, "vol")\n', "")
g = {"__file__": os.path.join(T, "linux_tile_emu.py"), "__name__": "save2", "d": d}
sys.argv = [g["__file__"], BIN, Q, W]
exec(compile(src, g["__file__"], "exec"), g)

REC, HDR = 0x80 + 4 * 4096, 0x80


def records(path):
    out = {}
    b = open(path, "rb").read()
    for i in range(len(b) // REC):
        h = struct.unpack_from("<4I16I", b, i * REC)
        if h[0] == 0x4750374E:
            out[(h[1], h[2])] = (h[3], [list(h[4 + 4 * s:8 + 4 * s]) for s in range(4)],
                                 b[i * REC + HDR:(i + 1) * REC])
    return out


store = os.path.join(d, "store.bin")
before = records(store)
pool_bands = set()
if not NOPOOL:
    pool_lines = open(os.path.join(d, "pool.txt")).read().split("\n")
    start_seq = int(pool_lines[0].split()[0])
    pool_bands = {int(l.split()[0]) for l in pool_lines[1:] if l.strip()}
fails = []


def step(k, ok, note=""):
    print("  %s %s %s" % ("PASS" if ok else "FAIL", k, note), flush=True)
    if not ok:
        fails.append(k)


e = g["Emu"]()
try:
    step("shell", e.wait(r"nano7-boot: linux: a shell on the screen", 120))
    m = e.wait(r"savetest2: (written and read back|FAILED|no write pool|nanosave refused|the kit's files|the two test)[^\n]*", 300)
    time.sleep(4)
    e.shot("01-hello")      # the hello with its "Save test 2:" lines, for a person to look at
    for l in e.text().splitlines():
        if "savetest2:" in l:
            print("   ", l[l.find("savetest2:"):].strip()[:200])
    if NOPOOL:
        step("said_no_pool", m and m.group(1) == "no write pool", m.group(0)[:120] if m else "nothing said")
    else:
        step("written", m and m.group(1) == "written and read back", m.group(0)[:120] if m else "nothing said")
        step("nanosave_ok", "NANOSAVE_FAIL" not in e.text())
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
if NOPOOL:
    changed = [k for k in set(before) | set(after) if before.get(k) != after.get(k)]
    step("nothing_changed", not changed, "%d pages differ" % len(changed))
    print("RESULT", "PASS" if not fails else "FAIL " + " ".join(fails))
    sys.exit(1 if fails else 0)
outside = [k for k in set(before) | set(after) if band(k) not in pool_bands and before.get(k) != after.get(k)]
step("outside_pool_untouched", not outside, "%d pages outside the pool differ" % len(outside))
truth = [l.split() for l in open(os.path.join(d, "truth.txt")).read().splitlines()]
ftl_base, nblk = int(truth[0][0]), int(truth[0][1])
bad, newest = [], {}
for k, (valid, metas, data) in after.items():
    if band(k) not in pool_bands or before.get(k) == after.get(k):
        continue
    for s in range(4):
        if not valid >> s & 1:
            continue
        mt = metas[s]
        typ = mt[0] & 0xff
        if typ == 0x01:
            seqv = (mt[0] >> 16) | (mt[1] << 16)
            if seqv < start_seq:
                bad.append(("seq", k, s))
            if mt[2] != 0xffff0000:
                if not (ftl_base <= mt[2] < ftl_base + nblk):
                    bad.append(("lba", k, s, hex(mt[2])))
                elif mt[2] not in newest or newest[mt[2]][0] < seqv:
                    newest[mt[2]] = (seqv, data[s * 4096:(s + 1) * 4096])
        elif typ != 0x1c:
            bad.append(("type", k, s, typ))
step("page_format", not bad, "problems %s" % bad[:4])
first = [lba for lba, (sq, data) in newest.items() if data == new[:4096]]
v0 = min(first) if first else None
right = sum(1 for lba, (sq, data) in newest.items()
            if v0 is not None and data == new[(lba - v0) * 4096:(lba - v0 + 1) * 4096])
step("newest_copies", v0 is not None and right == len(newest) == MB // 4096,
     "%d FTL blocks with a new copy (%d expected), %d hold the new bytes for their place" % (len(newest), MB // 4096, right))
print("RESULT", "PASS" if not fails else "FAIL " + " ".join(fails))
sys.exit(1 if fails else 0)
