#!/usr/bin/env python3
"""hotorder.py CACHE_TXT DEBUG_BINARY OUT [COVER]: QEMU's functions in the order
of the instructions they ran in a nanocache run (each 256-byte piece's count
given to every function in it), hottest first, until COVER (default 0.995)
of the instructions of QEMU's own code: a --symbol-ordering-file for lld, so
the hot code lies together (fewer instruction cache and TLB misses on the
iPod, whose L1 is 32 KB and has no L2 behind it)."""
import subprocess, sys
from collections import defaultdict
path, dbg, out = sys.argv[1], sys.argv[2], sys.argv[3]
cover = float(sys.argv[4]) if len(sys.argv) > 4 else 0.995
lo = None
pc = defaultdict(int)
for l in open(path):
    if l.startswith("nanocache"):
        lo = int(l.split()[2], 16)
    elif l.startswith("b "):
        f = l.split()
        k = int(f[1])
        if k >= 0:
            pc[k] += int(f[2])
syms = []
for l in subprocess.run(["/opt/homebrew/opt/llvm/bin/llvm-nm", "-n", "-S", "--defined-only", dbg], capture_output=True, text=True).stdout.splitlines():
    f = l.split()
    if len(f) == 4 and f[2] in "tT" and int(f[1], 16) > 0:
        syms.append((int(f[0], 16), int(f[1], 16), f[3]))
syms.sort()
heat = defaultdict(int)
pieces_of = defaultdict(list)
j = 0
for k in sorted(pc):
    a, b = lo + k * 256, lo + k * 256 + 256
    while j < len(syms) and syms[j][0] + syms[j][1] <= a:
        j += 1
    i = j
    while i < len(syms) and syms[i][0] < b:
        heat[syms[i][2]] += pc[k]
        pieces_of[syms[i][2]].append(k)
        i += 1
tot = sum(pc.values())
names, covered, acc = [], set(), 0
for name, n in sorted(heat.items(), key=lambda kv: -kv[1]):
    names.append(name)
    for k in pieces_of[name]:
        if k not in covered:
            covered.add(k)
            acc += pc[k]
    if acc >= cover * tot:
        break
open(out, "w").write("\n".join(names) + "\n")
size = sum(s for a, s, n in syms if n in set(names))
print("%d functions, %d KB, of %d instructions" % (len(names), size // 1024, tot))
