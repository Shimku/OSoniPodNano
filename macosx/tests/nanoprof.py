#!/usr/bin/env python3
"""Turn the kernel log's last nanoprof block (macosx/qemu/nano-prof.c)
into function names and shares, against the unstripped QEMU binary.

  macosx/tests/nanoprof.py LOG UNSTRIPPED_QEMU
"""
import collections, re, subprocess, sys

log, binary = sys.argv[1], sys.argv[2]
txt = open(log, errors="replace").read()
blocks = re.split(r"nanoprof: samples ", txt)
if len(blocks) < 2:
    sys.exit("no nanoprof block in " + log)
last = blocks[-1]
m = re.match(r"(\d+), in translated code (\d+)", last)
total, jit = int(m.group(1)), int(m.group(2))
rows = re.findall(r"nanoprof: 0x([0-9a-f]+) (\d+)", last.split("nanoprof: samples")[0])
addrs = [int(a, 16) for a, _ in rows]
sym = subprocess.run(["/opt/homebrew/opt/llvm/bin/llvm-symbolizer", "--obj=" + binary, "--functions=short", "--no-inlines"],
                     input="\n".join(hex(a) for a in addrs), capture_output=True, text=True).stdout.split("\n\n")
by = collections.Counter()
for (a, c), s in zip(rows, sym):
    by[s.strip().split("\n")[0] or "?"] += int(c)
print("samples %d, translated guest code %d (%.1f%%)" % (total, jit, 100.0 * jit / total))
for f, c in by.most_common(25):
    print("  %5.1f%%  %s" % (100.0 * c / total, f))
