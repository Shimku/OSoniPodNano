#!/usr/bin/env python3
"""The save driver (kernel/arch/arm/mach-nano7/nand_save.c) in NanoEmu:
writes to one save file go to the flash in the iOS kernel's format, into
the granted write pool only.

  tests/save_emu.py LINUX_BIN QEMU WORKDIR     (LINUX_BIN from make os-tiles SAVE=1)

The test volume (tests/nand_store.py --pool 4 --pool-stale 2) has
Android/save.img (24 MB), Android/pattern.bin (4 MB of random bytes) and
savetest.sh; the test types "sh /mnt/ipod/savetest.sh" in the Linux tile.
The script registers save.img with nanosave, writes pattern.bin into it
five times (20 MB: more than one 16 MB band, so a band is closed and the
next one erased first), changes 1.5 KB inside a block (read, change,
write), reads it all back and compares, and puts its findings in the
kernel log. Then the flash itself is checked, page by page:
 - pages outside the four granted bands are exactly as before;
 - the stale pages put in the two "needs erase" bands are gone;
 - every new data page carries one of save.img's FTL blocks and a sequence
   number from the grant's start on; the first band ends in index pages;
 - the newest copy of each FTL block of save.img holds the bytes the
   script wrote (what the iPod's translation layer would take on).
"""
import hashlib, json, os, re, socket, struct, subprocess, sys, time

BIN, Q, W = (os.path.abspath(a) for a in sys.argv[1:4])
T = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, T)
os.makedirs(W, exist_ok=True)
src = open(os.path.join(T, "linux_tile_emu.py")).read()
src = src[:src.index("\ne = Emu()")]
d = os.path.join(W, "vol")
os.makedirs(d, exist_ok=True)

SAVE_MB, PAT_MB = 24, 4
pat = b"".join(hashlib.sha256(b"nano7 save %d" % i).digest() * 128 for i in range(PAT_MB * 256))
open(os.path.join(W, "pattern.bin"), "wb").write(pat)
# not zeros: tests/nand_store.py leaves some all-zero runs out of the map
# (a real map gives every block of the volume its FTL block)
save0 = b"".join(hashlib.sha256(b"nano7 old %d" % i).digest() * 128 for i in range(SAVE_MB * 256))
open(os.path.join(W, "save.img"), "wb").write(save0)
# what save.img must hold afterwards
want = bytearray(save0)
for i in range(5):
    want[i * len(pat):(i + 1) * len(pat)] = pat
want[3000 * 512:3003 * 512] = pat[:1536]
script = r"""#!/bin/sh
k() { echo "savetest: $*" > /dev/kmsg; }
k start
nanosave /mnt/ipod/Android/save.img > /tmp/ns.out 2>&1
while read -r l; do k "nanosave: $l"; done < /tmp/ns.out
dmesg | grep -i "save file\|nandsave" | while read -r l; do k "dmesg: $l"; done
for i in 0 1 2 3 4; do
  dd if=/mnt/ipod/Android/pattern.bin of=/dev/nandsave bs=65536 seek=$((i * 64)) conv=fsync 2>/tmp/dd.err || k "dd $i failed: $(cat /tmp/dd.err)"
done
dd if=/mnt/ipod/Android/pattern.bin of=/dev/nandsave bs=512 seek=3000 count=3 conv=fsync,notrunc 2>/dev/null || k "partial dd failed"
sync
k "stats: $(cat /sys/block/nandsave/save_stats)"
echo 3 > /proc/sys/vm/drop_caches
k "readback: $(dd if=/dev/nandsave bs=65536 2>/dev/null | md5sum | cut -c1-32)"
k "first4m: $(dd if=/dev/nandsave bs=65536 count=64 2>/dev/null | md5sum | cut -c1-32)"
k "tail4m: $(dd if=/dev/nandsave bs=65536 skip=320 2>/dev/null | md5sum | cut -c1-32)"
k "volume file unchanged: $(md5sum /mnt/ipod/Android/save.img | cut -c1-32)"
k done
"""
open(os.path.join(W, "savetest.sh"), "w").write(script)
args = [sys.executable, os.path.join(T, "nand_store.py"), d, "--mb", "64", "--pool", "4", "--pool-stale", "2",
        "--add", os.path.join(W, "save.img") + "=Android/save.img",
        "--add", os.path.join(W, "pattern.bin") + "=Android/pattern.bin",
        "--add", os.path.join(W, "savetest.sh") + "=savetest.sh"]
src = src.replace('[sys.executable, os.path.join(T, "nand_store.py"), d, "--mb", "48"]', repr(args))
src = src.replace('d = os.path.join(W, "vol")\n', "")
g = {"__file__": os.path.join(T, "linux_tile_emu.py"), "__name__": "save", "d": d}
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
pool_lines = open(os.path.join(d, "pool.txt")).read().split("\n")
start_seq = int(pool_lines[0].split()[0])
pool = [tuple(map(int, l.split())) for l in pool_lines[1:] if l.strip()]
pool_bands = {b for b, _ in pool}
truth = [l.split() for l in open(os.path.join(d, "truth.txt")).read().splitlines()]
ftl_base, nblk = int(truth[0][0]), int(truth[0][1])

e = g["Emu"]()
res, fails = {}, []


def step(k, ok, note=""):
    res[k] = bool(ok)
    print("  %s %s %s" % ("PASS" if ok else "FAIL", k, note))
    if not ok:
        fails.append(k)


try:
    ok = e.wait(r"nano7-boot: linux: a shell on the screen", 90)
    step("shell", ok)
    step("pool_seen", re.search(r"write pool: 4 free superblocks", e.text()), "nand.c read the grant")
    step("saving_on", re.search(r"saving on: 4 granted bands", e.text()))
    time.sleep(6)
    for ch in "sh /mnt/ipod/savetest.sh":
        e.tap(*g["KEYS"][ch])
    e.tap(*g["KEYS"]["enter"])
    done = e.wait(r"savetest: done", 900)
    step("script", done, "the script ran to the end")
    t = e.text()
    for l in t.splitlines():
        if "savetest:" in l or "nandsave" in l or "band " in l or "nano7-nand" in l and "erase" in l:
            print("   ", l[l.find("]") + 1:].strip()[:200])
    md5 = lambda b: hashlib.md5(b).hexdigest()
    m = re.search(r"savetest: readback: ([0-9a-f]{32})", t)
    step("readback", m and m.group(1) == md5(bytes(want)), "whole file read back as written")
    m = re.search(r"savetest: volume file unchanged: ([0-9a-f]{32})", t)
    step("volume_view", m and m.group(1) == md5(save0), "/mnt/ipod still shows the start's version (no write through FAT)")
    step("nanosave_ok", re.search(r"savetest: nanosave: NANOSAVE_OK", t))
    m = re.search(r"savetest: first4m: ([0-9a-f]{32})", t)
    step("first_4mb", m and m.group(1) == md5(bytes(want[:4 << 20])))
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
# 1. nothing outside the pool changed
outside_changed = [k for k in set(before) | set(after)
                   if (k[1] >> 8 & 0x7ff) not in pool_bands and before.get(k) != after.get(k)]
step("outside_pool_untouched", not outside_changed, "%d pages outside the pool differ" % len(outside_changed))
# 2. stale pages gone from the erased bands (unless written again)
stale = [k for k in before if (k[1] >> 8 & 0x7ff) in pool_bands]
stale_left = [k for k in stale if k in after and after[k][1] == before[k][1]]
step("erased", stale and not stale_left, "%d stale pages planted, %d left" % (len(stale), len(stale_left)))
# 3. every new page in the pool: data with save.img's FTL blocks, or pad, or index
files = {}
vol_ftl = {}
for l in truth[1:]:
    f0, cnt, vpn = map(int, l)
    for i in range(cnt):
        vol_ftl[f0 - ftl_base + i] = f0 + i
new = {k: v for k, v in after.items() if (k[1] >> 8 & 0x7ff) in pool_bands}
types = {}
bad, newest = [], {}
for (ce, row), (valid, metas, data) in new.items():
    for s in range(4):
        if not valid >> s & 1:
            continue
        m = metas[s]
        typ = m[0] & 0xff
        types[typ] = types.get(typ, 0) + 1
        if typ == 0x01:
            seqv = (m[0] >> 16) | (m[1] << 16)
            if seqv < start_seq:
                bad.append(("seq", ce, row, s))
            if m[2] != 0xffff0000:
                if not (ftl_base <= m[2] < ftl_base + nblk):
                    bad.append(("lba", ce, row, s, hex(m[2])))
                elif m[2] not in newest or newest[m[2]][0] < seqv:
                    newest[m[2]] = (seqv, data[s * 4096:(s + 1) * 4096])
        elif typ != 0x1c:
            bad.append(("type", ce, row, s, typ))
step("page_format", not bad, "pages by type %s; problems %s" % (
    {hex(k): v for k, v in types.items()}, bad[:4]))
step("band_index", types.get(0x1c, 0) >= 16, "%d index sectors" % types.get(0x1c, 0))
# 4. the newest copy of each FTL block of save.img = what the script wrote
# (save.img's FTL blocks: find them by its volume blocks in the FAT; here,
# every FTL block that got a new copy must hold the matching 4 KB of want,
# and there must be one for every block of want that differs from zeros)
# save.img's first block: the FTL block whose newest copy is pattern block 0
# (a new volume, so the file is in one piece; checked by nanosave as well)
first = [lba for lba, (sq, data) in newest.items() if data == pat[:4096]]
v0 = min(first) if first else None
right = sum(1 for lba, (sq, data) in newest.items()
            if v0 is not None and data == bytes(want[(lba - v0) * 4096:(lba - v0 + 1) * 4096]))
written = 5 * len(pat) // 4096
step("newest_copies", v0 is not None and right == len(newest) == written,
     "%d FTL blocks rewritten (%d expected), %d hold exactly what was written at their place" % (len(newest), written, right))
print("RESULT", "PASS" if not fails else "FAIL " + " ".join(fails))
