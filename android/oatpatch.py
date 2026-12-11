#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Make a void method of a class return at once, in the compiled code of an
Android 5.0 (ART, OAT version 039) .odex such as system/framework/arm/
services.odex. The 5.0 SDK images keep their code only in these files (the
jars are stripped), so dexpatch.py has nothing to patch there.

  oatpatch.py FILE 'Lcom/android/server/am/ActivityManagerService;' appNotResponding [--check]
  oatpatch.py FILE 'Lcom/android/server/pm/PackageManagerService;' performBootDexOpt@VLII

NAME@SHORTY picks one of several methods with the same name by its dex
shorty (return type, then one letter per parameter: V void, L object, I int,
Z boolean...).

  oatpatch.py FILE CLASS NAME[@SHORTY] --long OLD NEW [--check]

changes a 64-bit constant in the method's literal pool instead (a Java
"long" such as a timeout in milliseconds), only when exactly one 8-byte
literal of the method holds OLD and exactly one LDRD (literal) of the
method reads it.

Only for files outside ART's boot image (services.odex, an app's .odex):
boot.oat's code is tied to boot.art, which a change would make useless.
The method's first instruction becomes "bx lr" (Thumb-2), so a call
returns before the method sets up its frame; for a void method that is
exactly "return". The dex code inside the file is left as it is (the
interpreter would still run the original), and the patch is refused when
the method has no compiled code, when another method shares its code
(dex2oat merges identical code), when the file is not Thumb-2, or when the
method is not void.

OAT 039 (art/runtime/oat.h, oat_file.cc in 5.0): the header (84 bytes)
and its key-value store, then per dex file: location length and name,
location checksum, dex offset, one class offset per class definition.
A class: status (2 bytes), type (2: 0 all methods compiled, 1 some, with a
bitmap of which, 2 none), then per compiled method its code offset (bit 0
set for Thumb-2) and GC map offset. All offsets count from "oatdata",
where the "oat\\n039" magic is. Before each method's code: mapping table,
vmap table, frame size, spill masks (3) and the code size, 24 bytes."""
import struct
import sys

THUMB2 = 3
BX_LR = b"\x70\x47"


def uleb(b, o):
    r = s = 0
    while True:
        x = b[o]
        o += 1
        r |= (x & 0x7f) << s
        s += 7
        if x < 0x80:
            return r, o


class Oat:
    def __init__(self, b):
        self.b = b
        self.od = b.find(b"oat\n039\0")
        if self.od < 0:
            raise ValueError("not an OAT 039 file (Android 5.0)")
        h = struct.unpack_from("<19I", b, self.od + 8)
        self.isa, self.ndex, kv = h[1], h[3], h[18]
        o = self.od + 8 + 19 * 4 + kv
        self.dexes = []
        for _ in range(self.ndex):
            n = struct.unpack_from("<I", b, o)[0]
            loc = b[o + 4:o + 4 + n].decode()
            o += 4 + n
            _, dex_off = struct.unpack_from("<II", b, o)
            o += 8
            base = self.od + dex_off
            ncls = struct.unpack_from("<I", b, base + 0x60)[0]
            cls_offs = struct.unpack_from("<%dI" % ncls, b, o)
            o += 4 * ncls
            self.dexes.append((loc, base, cls_offs))

    def u32(self, o):
        return struct.unpack_from("<I", self.b, o)[0]

    def methods(self, base, cls_off, c):
        """[(method_idx, code offset from oatdata or None)] in class order"""
        b = self.b
        cdata = self.u32(base + self.u32(base + 0x64) + 32 * c + 24)
        idx = []
        if cdata:
            p = base + cdata
            ns, p = uleb(b, p)
            ni, p = uleb(b, p)
            nd, p = uleb(b, p)
            nv, p = uleb(b, p)
            for _ in range(ns + ni):
                _, p = uleb(b, p)
                _, p = uleb(b, p)
            for group in (nd, nv):
                m = 0
                for _ in range(group):
                    d, p = uleb(b, p)
                    _, p = uleb(b, p)
                    _, p = uleb(b, p)
                    m += d
                    idx.append(m)
        o = self.od + cls_off
        _, typ = struct.unpack_from("<hH", b, o)
        o += 4
        if typ == 2:
            return [(m, None) for m in idx]
        if typ == 1:
            nbm = self.u32(o)
            bm = b[o + 4:o + 4 + nbm]
            o += 4 + nbm
            has = [bool(bm[i // 8] >> (i % 8) & 1) for i in range(len(idx))]
        else:
            has = [True] * len(idx)
        out = []
        for m, h in zip(idx, has):
            if h:
                out.append((m, self.u32(o) or None))
                o += 8
            else:
                out.append((m, None))
        return out


def dex_names(b, base):
    u32 = lambda o: struct.unpack_from("<I", b, base + o)[0]

    def string(i):
        o = base + u32(u32(0x3c) + 4 * i)
        _, o = uleb(b, o)
        return bytes(b[o:b.index(0, o)]).decode("utf-8", "replace")
    tname = lambda t: string(u32(u32(0x44) + 4 * t))
    mid = u32(0x5c)
    pid = u32(0x4c)

    def method(m):
        cl, proto, name = struct.unpack_from("<HHI", b, base + mid + 8 * m)
        shorty, rtype = struct.unpack_from("<II", b, base + pid + 12 * proto)
        return tname(cl), string(name), tname(rtype), string(shorty)
    return tname, method


def find(path, cls, name):
    name, _, shorty = name.partition("@")
    b = bytearray(open(path, "rb").read())
    oat = Oat(b)
    hits, users = [], {}
    for loc, base, cls_offs in oat.dexes:
        tname, method = dex_names(b, base)
        cdef = struct.unpack_from("<I", b, base + 0x64)[0]
        for c, co in enumerate(cls_offs):
            cn = tname(struct.unpack_from("<I", b, base + cdef + 32 * c)[0])
            for m, code in oat.methods(base, co, c):
                if code:
                    users[code & ~1] = users.get(code & ~1, 0) + 1
                if cn == cls:
                    mc, mn, ret, sh = method(m)
                    if mn == name and (not shorty or sh == shorty):
                        hits.append((m, code, ret))
    return b, oat, hits, users


def patch(path, cls, name, check=False):
    b, oat, hits, users = find(path, cls, name)
    name = name.partition("@")[0]
    if oat.isa != THUMB2:
        raise SystemExit("oatpatch: %s is not Thumb-2 code (instruction set %d)" % (path, oat.isa))
    if len(hits) != 1:
        raise SystemExit("oatpatch: %d methods named %s in %s" % (len(hits), name, cls))
    m, code, ret = hits[0]
    if ret != "V":
        raise SystemExit("oatpatch: %s.%s returns %s, not void" % (cls, name, ret))
    if not code:
        raise SystemExit("oatpatch: %s.%s has no compiled code" % (cls, name))
    at = oat.od + (code & ~1)
    size = struct.unpack_from("<I", b, at - 4)[0]
    if users[code & ~1] != 1:
        raise SystemExit("oatpatch: %s.%s shares its code with %d other methods" % (cls, name, users[code & ~1] - 1))
    if not 4 <= size < 1 << 20:
        raise SystemExit("oatpatch: odd code size %d" % size)
    was = bytes(b[at:at + 4])
    if not check:
        b[at:at + 2] = BX_LR
        open(path, "wb").write(b)
    return "%s.%s: code at 0x%x (%d bytes), first instruction %s -> bx lr%s" % (
        cls.strip("L;").replace("/", "."), name, at, size, was.hex(), " (check only)" if check else "")


def patch_long(path, cls, name, old, new, check=False):
    b, oat, hits, users = find(path, cls, name)
    name = name.partition("@")[0]
    if oat.isa != THUMB2:
        raise SystemExit("oatpatch: %s is not Thumb-2 code (instruction set %d)" % (path, oat.isa))
    if len(hits) != 1 or not hits[0][1]:
        raise SystemExit("oatpatch: %d compiled methods named %s in %s" % (len(hits), name, cls))
    code = hits[0][1]
    at = oat.od + (code & ~1)
    size = struct.unpack_from("<I", b, at - 4)[0]
    lits = [o for o in range(at, at + size - 7, 4)
            if (o - oat.od) % 8 == 0 and struct.unpack_from("<q", b, o)[0] == old]
    if len(lits) != 1:
        raise SystemExit("oatpatch: %d literals %d in %s.%s" % (len(lits), old, cls, name))
    lit = lits[0]
    refs = []
    for i in range(at, at + size - 3, 2):
        h1, h2 = struct.unpack_from("<HH", b, i)
        if h1 & 0xFF7F in (0xE95F, 0xE9DF):          # LDRD Rt, Rt2, [PC, #+/-imm8*4]
            pc = (i + 4) & ~3
            t = pc + (h2 & 0xFF) * 4 if h1 & 0x80 else pc - (h2 & 0xFF) * 4
            if t == lit:
                refs.append(i)
    if len(refs) != 1:
        raise SystemExit("oatpatch: %d LDRD reads of the literal in %s.%s" % (len(refs), cls, name))
    if not check:
        struct.pack_into("<q", b, lit, new)
        open(path, "wb").write(b)
    return "%s.%s: the long %d at 0x%x (read at 0x%x) -> %d%s" % (
        cls.strip("L;").replace("/", "."), name, old, lit, refs[0], new, " (check only)" if check else "")


if __name__ == "__main__":
    if len(sys.argv) < 4:
        sys.exit(__doc__)
    if "--long" in sys.argv:
        k = sys.argv.index("--long")
        print(patch_long(sys.argv[1], sys.argv[2], sys.argv[3], int(sys.argv[k + 1]), int(sys.argv[k + 2]),
                         "--check" in sys.argv))
    else:
        print(patch(sys.argv[1], sys.argv[2], sys.argv[3], "--check" in sys.argv))
