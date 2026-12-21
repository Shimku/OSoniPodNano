#!/usr/bin/env python3
"""profsum.py LOG DEBUG_BINARY [FIRST_DUMP [LAST_DUMP]]: nanokern's profiler
dumps ("prof: N samples ..." then "prof: 0xADDR N" lines, one dump a minute)
summed over dumps FIRST..LAST (1-based, default all), named by function with
llvm-symbolizer against QEMU's unstripped binary. Prints each function's
share of the program's samples, and the share outside its code (translated
code)."""
import re, subprocess, sys
from collections import Counter

log, dbg = sys.argv[1], sys.argv[2]
first = int(sys.argv[3]) if len(sys.argv) > 3 else 1
last = int(sys.argv[4]) if len(sys.argv) > 4 else 10 ** 9
dumps, cur = [], None
for l in open(log, errors="replace"):
    m = re.match(r"prof: (\d+) samples in the program \((\d+)% outside its code\), (\d+) idle", l)
    if m:
        cur = {"total": int(m.group(1)), "jit": int(m.group(1)) * int(m.group(2)) // 100, "idle": int(m.group(3)), "b": Counter()}
        dumps.append(cur)
        continue
    m = re.match(r"prof: 0x([0-9a-f]+) (\d+)$", l.strip())
    if m and cur is not None:
        cur["b"][int(m.group(1), 16)] += int(m.group(2))
sel = dumps[first - 1:last]
tot = sum(d["total"] for d in sel)
jit = sum(d["jit"] for d in sel)
idle = sum(d["idle"] for d in sel)
b = Counter()
for d in sel:
    b.update(d["b"])
addrs = sorted(b)
out = subprocess.run(["/opt/homebrew/opt/llvm/bin/llvm-symbolizer", "--obj=" + dbg, "--functions=linkage", "--no-inlines"] + ["0x%x" % a for a in addrs],
                     capture_output=True, text=True).stdout.split("\n\n")
fn = Counter()
for a, o in zip(addrs, out):
    name = o.strip().split("\n")[0] if o.strip() else "?"
    fn[name] += b[a]
print("dumps %d-%d of %d: %d samples in the program, %.0f%% in translated code, %d idle" % (first, min(last, len(dumps)), len(dumps), tot, 100.0 * jit / max(tot, 1), idle))
print("listed buckets cover %.0f%% of the samples" % (100.0 * sum(b.values()) / max(tot, 1)))
for name, n in fn.most_common(40):
    print("%5.1f%%  %s" % (100.0 * n / max(tot, 1), name))
