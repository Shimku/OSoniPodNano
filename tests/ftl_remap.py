#!/usr/bin/env python3
"""The iPod's restart for the emulator's test flash: what the iPod's own
translation layer does at its next start with the pages the save driver
wrote, and the map and write pool the tile then hands to Linux.

  tests/ftl_remap.py DIR [--pool N]

DIR is a test volume made by tests/nand_store.py (store.bin, map.bin,
bm.bin, truth.txt, pool.txt) after a session that saved. For every FTL block
of the volume the newest copy wins: a data page the save driver wrote
(in a band it was granted, sequence number above the grant's start) over
the one the map had. map.bin is written again with those runs, and a new
pool of N bands (default: as many as before) that hold nothing the new map
points at (bands holding only old pages are marked "needs erase"), with a
start sequence above every page on the flash. Each session's grant is kept
in pool-history.txt, so a later restart still knows which pages are newer.
Prints how many FTL blocks moved."""
import os, struct, sys, zlib

D = sys.argv[1]
opt = lambda k, d: int(sys.argv[sys.argv.index(k) + 1]) if k in sys.argv else d
DIE_BLOCKS, VBLK_PAGES, PAGES_PER_BLOCK = 1088, 1024, 256
REC, HDR = 0x80 + 4 * 4096, 0x80
bm = open(os.path.join(D, "bm.bin"), "rb").read()
t = open(os.path.join(D, "truth.txt")).read().split("\n")
FTL_BASE, NBLK, UNMAPPED = (int(x) for x in t[0].split())

# the map as it was
m = open(os.path.join(D, "map.bin"), "rb").read()
h = struct.unpack_from("<12I", m, 0)
assert h[0] == 0x4E31334E, "not an N31N map"
next_ = 48 + DIE_BLOCKS
ext = [struct.unpack_from("<4I", m, next_ + 16 * i) for i in range(h[3])]
lba_vpn = {}
for blk, run, vpn, ftl in ext:
    for i in range(run):
        lba_vpn[ftl + i] = vpn + i if vpn != UNMAPPED else UNMAPPED

# the sessions' grants: this one (pool.txt) and the ones before
hist_p = os.path.join(D, "pool-history.txt")
hist = [l.split() for l in open(hist_p).read().splitlines()] if os.path.exists(hist_p) else []
pl = open(os.path.join(D, "pool.txt")).read().splitlines()
start_seq = int(pl[0].split()[0])
bands = [int(l.split()[0]) for l in pl[1:] if l.strip()]
hist.append([str(start_seq)] + [str(b) for b in bands])
granted = {}                        # band -> start seq of the grant it was in
for row in hist:
    for b in row[1:]:
        granted[int(b)] = max(granted.get(int(b), 0), int(row[0]))


def phys_to_vpn(ce, row, sect):
    bank = (ce << 1) | (row >> 19 & 1)
    vblk, pg = row >> 8 & 0x7ff, row & 0xff
    banks = [b for b in range(4) if bm[vblk] >> b & 1]
    if bank not in banks:
        return None
    rem = pg * len(banks) + banks.index(bank)
    return (vblk * VBLK_PAGES + rem) * 4 + sect


store = open(os.path.join(D, "store.bin"), "rb").read()
newest, top, used_bands = {}, 0, set()
for i in range(len(store) // REC):
    hd = struct.unpack_from("<4I16I", store, i * REC)
    if hd[0] != 0x4750374E:
        continue
    ce, row, valid = hd[1], hd[2], hd[3]
    vblk = row >> 8 & 0x7ff
    used_bands.add(vblk)
    for s in range(4):
        if not valid >> s & 1:
            continue
        mt = hd[4 + 4 * s:8 + 4 * s]
        if mt[0] & 0xff != 0x01 or mt[2] == 0xffff0000:
            continue
        seqv = (mt[0] >> 16) | (mt[1] << 16)
        # the save driver's pages carry the whole sequence number in both
        # words; the test volume's own pages (tests/nand_store.py) only in meta[1]
        top = max(top, seqv if vblk in granted else mt[1])
        if vblk not in granted or seqv < granted[vblk]:
            continue                # the volume's own pages (as made), not a save
        lba = mt[2]
        if FTL_BASE <= lba < FTL_BASE + NBLK and (lba not in newest or newest[lba][0] < seqv):
            v = phys_to_vpn(ce, row, s)
            if v is not None:
                newest[lba] = (seqv, v)
moved = 0
for lba, (sq, v) in newest.items():
    if lba_vpn.get(lba) != v:
        lba_vpn[lba] = v
        moved += 1

# runs again: consecutive FTL blocks on consecutive virtual pages
runs = []
for lba in sorted(lba_vpn):
    v = lba_vpn[lba]
    if runs:
        b0, n, v0, f0 = runs[-1]
        if f0 + n == lba and ((v == UNMAPPED and v0 == UNMAPPED) or (v != UNMAPPED and v0 != UNMAPPED and v0 + n == v)):
            runs[-1] = (b0, n + 1, v0, f0)
            continue
    runs.append((lba - FTL_BASE, 1, v, lba))

# a new grant: bands the new map does not use, all banks good, not below 4
live = {v // (VBLK_PAGES * 4) for v in lba_vpn.values() if v != UNMAPPED}
n_pool = opt("--pool", len(bands))
cand = [vb for vb in range(4, DIE_BLOCKS) if bm[vb] == 0x0f and vb not in live]
cand.sort(key=lambda vb: (vb in used_bands, vb))     # empty ones first
pool = [(vb, 1 if vb in used_bands else 0) for vb in cand[:n_pool]]
new_start = (top + 0x10000) & 0xffffffffffff

ext_b = b"".join(struct.pack("<4I", *e) for e in runs)
crc = zlib.crc32(bm + ext_b) & 0xffffffff
test = next(e for e in runs if e[2] != UNMAPPED)
hdr = struct.pack("<12I", 0x4E31334E, 1, NBLK * 8, len(runs), VBLK_PAGES, 8,
                  DIE_BLOCKS, UNMAPPED, crc, test[2], test[3], 3 if pool else 1) + bm
wpool = b""
if pool:
    ent = b"".join(struct.pack("<HBB", vb, st, 0x0f) for vb, st in pool)
    body = struct.pack("<4I", new_start & 0xffffffff, new_start >> 32, FTL_BASE + NBLK + 0x1000, len(pool))
    wcrc = zlib.crc32(body + ent) & 0xffffffff
    wpool = struct.pack("<2I", 0x5731334E, 1) + body + struct.pack("<2I", wcrc, 0) + ent
open(os.path.join(D, "map.bin"), "wb").write(hdr + ext_b + wpool)
with open(os.path.join(D, "pool.txt"), "w") as f:
    f.write("%d %d\n" % (new_start, FTL_BASE + NBLK + 0x1000))
    for vb, st in pool:
        f.write("%d %d\n" % (vb, st))
with open(hist_p, "w") as f:
    for row in hist:
        f.write(" ".join(row) + "\n")
with open(os.path.join(D, "truth.txt"), "w") as f:
    f.write("%d %d %d\n" % (FTL_BASE, NBLK, UNMAPPED))
    for b0, n, v0, f0 in runs:
        if v0 != UNMAPPED:
            f.write("%d %d %d\n" % (f0, n, v0))
print("ftl_remap: %d FTL blocks now at the saved pages; %d map runs; new pool %d bands (%d need erase), start seq %d"
      % (moved, len(runs), len(pool), sum(st for _, st in pool), new_start))
