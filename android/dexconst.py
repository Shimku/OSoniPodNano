#!/usr/bin/env python3
"""Print a class's static int constants from a dex (plain .dex, an .odex or
the classes.dex in a jar), in the order the class declares them.

  dexconst.py FILE 'Landroid/view/IWindowManager$Stub;' TRANSACTION_setAnimationScale

Used by mkandroid.py to find binder transaction numbers (an AIDL Stub's
TRANSACTION_* fields), which differ between Android releases."""
import struct, sys, zipfile, io


def uleb(b, o):
    r = s = 0
    while True:
        x = b[o]; o += 1
        r |= (x & 0x7f) << s; s += 7
        if x < 0x80:
            return r, o


def dex_of(path):
    b = open(path, "rb").read()
    if b[:4] == b"PK\x03\x04":
        b = zipfile.ZipFile(io.BytesIO(b)).read("classes.dex")
    base = struct.unpack_from("<I", b, 8)[0] if b[:4] == b"dey\n" else 0
    return b, base


def constants(path, cls):
    b, base = dex_of(path)
    u32 = lambda o: struct.unpack_from("<I", b, base + o)[0]
    def string(i):
        o = base + u32(u32(0x3c) + 4 * i)
        _, o = uleb(b, o)
        return bytes(b[o:b.index(0, o)]).decode("utf-8", "replace")
    tname = lambda t: string(u32(u32(0x44) + 4 * t))
    fid = u32(0x54)
    fname = lambda f: string(struct.unpack_from("<I", b, base + fid + 8 * f + 4)[0])
    ncls, cdef = u32(0x60), u32(0x64)
    for c in range(ncls):
        o = cdef + 32 * c
        cl, _, _, _, _, _, cdata, svals = struct.unpack_from("<8I", b, base + o)
        if tname(cl) != cls or not cdata:
            continue
        p = base + cdata
        ns, p = uleb(b, p)
        _, p = uleb(b, p); _, p = uleb(b, p); _, p = uleb(b, p)
        fields, f = [], 0
        for _ in range(ns):
            d, p = uleb(b, p); _, p = uleb(b, p)
            f += d
            fields.append(fname(f))
        out = {}
        if svals:
            p = base + svals
            n, p = uleb(b, p)
            for i in range(n):
                vt = b[p]; p += 1
                typ, arg = vt & 0x1f, vt >> 5
                if typ == 0x1e or typ == 0x1f:      # null, boolean: no bytes
                    v = None if typ == 0x1e else arg
                elif typ in (0x1c, 0x1d):           # array, annotation: not expected here
                    raise ValueError("nested value")
                else:
                    raw = b[p:p + arg + 1]; p += arg + 1
                    v = int.from_bytes(raw, "little", signed=(typ in (0x00, 0x02, 0x04, 0x06)))
                    if typ == 0x04 and arg < 3 and raw[-1] & 0x80:   # sign-extended int
                        v = int.from_bytes(raw + b"\xff" * (3 - arg), "little", signed=True)
                if i < len(fields):
                    out[fields[i]] = v
        return out
    return None


if __name__ == "__main__":
    c = constants(sys.argv[1], sys.argv[2])
    if c is None:
        sys.exit("no class %s" % sys.argv[2])
    for k in sys.argv[3:] or sorted(c):
        print(k, c.get(k))
