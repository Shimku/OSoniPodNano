#!/usr/bin/env python3
"""cachesum.py CACHE_TXT DEBUG_BINARY [FIRST_WIN [LAST_WIN]] [--miss N] [--walk N] [--kernel ELF]:
nanocache's windows (nanokern/tests/nanocache.c) as the iPod's time:
each instruction a clock, each cache miss N more (--miss, default 190: the
iPod's 279 ns at 684 MHz), each TLB miss a page-table walk of N more
(--walk, default 190). Prints the shares of QEMU's own code, its translated
code and the kernel, in instructions (what NanoEmu counts) and in the iPod's
time, then QEMU's functions by the iPod's time with their misses."""
import re, subprocess, sys
from collections import defaultdict

args = [a for a in sys.argv[1:]]
def opt(name, default):
    if name in args:
        i = args.index(name); v = float(args[i + 1]); del args[i:i + 2]; return v
    return default
miss = opt("--miss", 190.0); walk = opt("--walk", 190.0)
kelf = None
if "--kernel" in args:
    i = args.index("--kernel"); kelf = args[i + 1]; del args[i:i + 2]
path, dbg = args[0], args[1]
first = int(args[2]) if len(args) > 2 else 0
last = int(args[3]) if len(args) > 3 else 10 ** 9
lo = None; klo = None
win = -1
c = defaultdict(lambda: [0, 0, 0, 0])
nwin = 0
for l in open(path):
    if l.startswith("nanocache"):
        f = l.split()
        lo = int(f[2], 16)
        if f[5] == "klo": klo = int(f[6], 16)
        continue
    if l.startswith("w "):
        win = int(l.split()[1]) + 1	# the counts after "w N" are the window after N
        continue
    if (l.startswith("b ") or l.startswith("k ")) and first <= win <= last:
        f = l.split()
        k = int(f[1]) if f[0] == "b" else ("k", int(f[1]))
        v = c[k]
        for i in range(4):
            v[i] += int(f[2 + i])
wins = [w for w in range(first, last + 1)]
def cost(v): return v[0] + miss * (v[1] + v[2]) + walk * v[3]
tot_i = sum(v[0] for v in c.values()); tot_c = sum(cost(v) for v in c.values())
if not tot_i:
    sys.exit("no counts in windows %d-%d" % (first, last))
def share(sel):
    vs = [v for k, v in c.items() if sel(k)]
    return 100.0 * sum(v[0] for v in vs) / tot_i, 100.0 * sum(cost(v) for v in vs) / tot_c, sum(v[1] for v in vs), sum(v[2] for v in vs), sum(v[3] for v in vs)
print("windows %d-%d: %.2fG instructions, iPod time %.2fG clocks (%.1fx the instructions; miss %d, walk %d)" %
      (first, min(last, win), tot_i / 1e9, tot_c / 1e9, tot_c / tot_i, miss, walk))
isq = lambda k: isinstance(k, int) and k >= 0
isk = lambda k: isinstance(k, tuple)
for name, sel in (("QEMU's code", isq), ("translated code", lambda k: k == -1), ("kernel", isk)):
    a, b, dm, im, tm = share(sel)
    print("  %-16s %5.1f%% of instructions, %5.1f%% of iPod time (D misses %.1fM, I misses %.1fM, TLB %.1fM)" % (name, a, b, dm / 1e6, im / 1e6, tm / 1e6))
pieces = sorted(k for k in c if isq(k))
if not pieces or lo is None:
    sys.exit(0)
out = subprocess.run(["/opt/homebrew/opt/llvm/bin/llvm-symbolizer", "--obj=" + dbg, "--functions=linkage", "--no-inlines"] +
                     ["0x%x" % (lo + k * 256 + 128) for k in pieces], capture_output=True, text=True).stdout.split("\n\n")
fn = defaultdict(lambda: [0, 0, 0, 0])
for k, o in zip(pieces, out):
    name = o.strip().split("\n")[0] if o.strip() else "?"
    for i in range(4):
        fn[name][i] += c[k][i]
print("QEMU's functions by the iPod's time (share of all of it; instructions; D, I, TLB misses per 1000 instructions):")
for name, v in sorted(fn.items(), key=lambda kv: -cost(kv[1]))[:45]:
    print("  %5.1f%%  %5.1f%% insns  %6.1f %6.1f %6.1f  %s" % (100.0 * cost(v) / tot_c, 100.0 * v[0] / tot_i,
          1000.0 * v[1] / max(v[0], 1), 1000.0 * v[2] / max(v[0], 1), 1000.0 * v[3] / max(v[0], 1), name))
v = c.get(-1, [0, 0, 0, 0])
print("  %5.1f%%  %5.1f%% insns  %6.1f %6.1f %6.1f  (translated code)" % (100.0 * cost(v) / tot_c, 100.0 * v[0] / tot_i,
      1000.0 * v[1] / max(v[0], 1), 1000.0 * v[2] / max(v[0], 1), 1000.0 * v[3] / max(v[0], 1)))
kp = sorted(k[1] for k in c if isk(k))
if kp and kelf and klo is not None:
    out = subprocess.run(["/opt/homebrew/opt/llvm/bin/llvm-symbolizer", "--obj=" + kelf, "--functions=linkage", "--no-inlines"] +
                         ["0x%x" % (klo + k * 256 + 128) for k in kp], capture_output=True, text=True).stdout.split("\n\n")
    kf = defaultdict(lambda: [0, 0, 0, 0])
    for k, o in zip(kp, out):
        name = o.strip().split("\n")[0] if o.strip() else "?"
        for i in range(4):
            kf[name][i] += c[("k", k)][i]
    print("the kernel's functions:")
    for name, v in sorted(kf.items(), key=lambda kv: -cost(kv[1]))[:15]:
        print("  %5.1f%%  %5.1f%% insns  %6.1f %6.1f %6.1f  %s" % (100.0 * cost(v) / tot_c, 100.0 * v[0] / tot_i,
              1000.0 * v[1] / max(v[0], 1), 1000.0 * v[2] / max(v[0], 1), 1000.0 * v[3] / max(v[0], 1), name))
