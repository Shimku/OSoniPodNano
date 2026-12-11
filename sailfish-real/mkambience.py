#!/usr/bin/env python3
"""mkambience.py: the Sailfish tile's wallpaper and colours (an ambience),
made on this computer from one of Jolla's ambiences.

  python3 -I mkambience.py CACHE_DIR OUT_DIR [NAME]
  python3 -I mkambience.py --list

NAME: origami (the default: the Jolla Tablet's swan), salamander, silent,
sailing (the tablet's too), flow, sailfish3 (Sailfish OS 3's) or redtrain
(the Jolla phone's default). Its package (Jolla's own pictures, never in a
kit) comes from Jolla's public repository, releases.jolla.com, into
CACHE_DIR (once; checked by its SHA-256): Sailfish OS 3.4.0.24's own
package for each of the first six (1-3 MB, 2048 x 2048 pictures), Sailfish
OS 1.1.6.27's jolla-preload-ambiences for redtrain (3.7 MB, 540 x 1600).

Writes, for the iPod's Sailfish/ folder (the Sailfish start script uses
them):
  OUT_DIR/ambience.png  the picture as wide as the iPod's panel (240):
        Sailfish 1.1's home screen moves its wallpaper by offsets meant
        for a picture as wide as the screen, and shows its top on the lock
        screen, its middle on home, its bottom in the app grid; apps show
        its lower three quarters behind them. So: 711 high at most (the
        Jolla phone's 540 x 1600 shape), 576 at least (shorter, an app's
        background would run past its bottom). A square picture keeps its
        full height and loses its sides (kept around the swan's head for
        origami and salamander); it is read at half size (the JPEG's own
        lower frequencies), which is quicker and still twice the detail
        needed.
  OUT_DIR/ambience.txt  its name and colours (Silica's keys)

Only the Python standard library (its own JPEG decoder, the cosines as
fixed numbers) and curl: the same files on any computer (macOS or Linux),
PNG stored without compression so no zlib version changes it.
"""
import gzip, hashlib, json, lzma, os, struct, subprocess, sys, zlib

WIDTH = 240          # the panel
TALL = 711           # the Jolla phone's 540 x 1600 at the panel's width
SHORT = 576          # the shortest an app's background still fits (Silica's -Screen.height / 3 offset)
DEFAULT = "origami"

R11 = "https://releases.jolla.com/releases/1.1.6.27/jolla/armv7hl/non-oss/noarch/"
R34 = "https://releases.jolla.com/releases/3.4.0.24/jolla/armv7hl/non-oss/noarch/"
P34 = "sailfish-content-ambiences-default-%s-1.0.4-1.9.1.jolla.noarch.rpm"
# package: (URL, SHA-256, size)
PKGS = {
    "1.1": (R11 + "jolla-preload-ambiences-0.1.0-10.9.1.jolla.noarch.rpm",
            "54a5bd7890698957a5745cb19e4c637ab9a17220b0ccd50f7c061ec2d7548f41", 3704709),
    "origami": (R34 + P34 % "origami", "508e3434e6482b6a8d5ec1d947d44dbc7156afd183501106530c077524c7c21f", 938420),
    "salamander": (R34 + P34 % "salamander", "b970773b9e323219d0531054d661f18c9cd6de76440dfa7d4e2e70f509717867", 842272),
    "silent": (R34 + P34 % "silent", "2c74fcaeb0779ced92e08f44118af8af5e5abbccb448dd45545778cf7fdea387", 2742080),
    "sailing": (R34 + P34 % "sailing", "1d1c22bf46c8d18e90942ab093ecdc39c0cd7bc99f975c9a8f519791d8c09846", 1763616),
    "flow": (R34 + P34 % "flow", "b8338e1c24e27baca7bb2fe3b4d9d6b44d72c4020453c1f8c9c5f3e173dc9cbc", 1618680),
    "sailfish3": (R34 + P34 % "sailfish3", "6852ce76b7e4ed54176525be3a8e839e0812fd66dae310ffd873e0adc04734a9", 1780656),
}
# name: (package, what it is)
NAMES = {
    "origami": ("origami", "the Jolla Tablet's swan"),
    "salamander": ("salamander", "the Jolla Tablet's"),
    "silent": ("silent", "the Jolla Tablet's"),
    "sailing": ("sailing", "the Jolla Tablet's"),
    "flow": ("flow", "Sailfish OS 3's"),
    "sailfish3": ("sailfish3", "Sailfish OS 3's"),
    "redtrain": ("1.1", "the Jolla phone's default"),
}
# where across a wide picture the part kept is centred (0.5: the middle)
FOCUS = {"origami": 0.40, "salamander": 0.40}


def die(m):
    print("mkambience: STOPPED: " + m, flush=True)
    sys.exit(1)


def fetch(cache, pkg):
    url, sha, size = PKGS[pkg]
    path = os.path.join(cache, os.path.basename(url))
    for _ in (1, 2):
        if not os.path.exists(path) or os.path.getsize(path) != size:
            r = subprocess.run(["curl", "-fsSL", "--retry", "3", "-o", path + ".part", url])
            if r.returncode:
                die("the download from releases.jolla.com failed (curl %d)" % r.returncode)
            os.replace(path + ".part", path)
        if hashlib.sha256(open(path, "rb").read()).hexdigest() == sha:
            return path
        os.unlink(path)
    die("%s does not match its SHA-256" % os.path.basename(url))


def rpm_files(path):
    """the RPM's files: {name: data} (newc cpio in xz, gzip or lzma)"""
    b = open(path, "rb").read()

    def hdr(o):
        if b[o:o + 3] != b"\x8e\xad\xe8":
            die("not an RPM: " + path)
        n, s = struct.unpack(">II", b[o + 8:o + 16])
        return o + 16 + n * 16 + s
    o = hdr(96)
    o = hdr((o + 7) & ~7)
    p = b[o:]
    d = lzma.decompress(p) if p[:6] == b"\xfd7zXZ\x00" else gzip.decompress(p) if p[:2] == b"\x1f\x8b" \
        else lzma.decompress(p, format=lzma.FORMAT_ALONE)
    out, o = {}, 0
    while True:
        h = d[o:o + 110]
        if h[:6] not in (b"070701", b"070702"):
            die("bad cpio in " + path)
        f = [int(h[6 + 8 * i:14 + 8 * i], 16) for i in range(13)]
        fsize, nsize = f[6], f[11]
        name = d[o + 110:o + 110 + nsize - 1].decode()
        o = (o + 110 + nsize + 3) & ~3
        if name == "TRAILER!!!":
            return out
        out[name.lstrip("./")] = d[o:o + fsize]
        o = (o + fsize + 3) & ~3


# ---- baseline JPEG (sequential, Huffman, 8-bit) ----
ZZ = [0, 1, 8, 16, 9, 2, 3, 10, 17, 24, 32, 25, 18, 11, 4, 5, 12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13, 6, 7, 14, 21,
      28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54,
      47, 55, 62, 63]

# IDCT[n][x][u] = C(u) cos((2x + 1) u pi / 2n) / 2, C(0) = sqrt(1/2), else 1:
# the 8-point inverse DCT, and the 4-, 2- and 1-point ones that make a
# block 1/2, 1/4 or 1/8 as large from its lowest frequencies (the full one
# sampled at the middle of each group of pixels; the same DC level). Fixed
# numbers rather than math.cos, so no system's maths library changes a
# pixel (the 8-point ones are the values math.cos gave the earlier
# mkambience, which made redtrain's tested files).
IDCT = {
    8: (
        (0.3535533905932738, 0.4903926402016152, 0.46193976625564337, 0.4157348061512726, 0.3535533905932738, 0.27778511650980114, 0.19134171618254492, 0.09754516100806417),
        (0.3535533905932738, 0.4157348061512726, 0.19134171618254492, -0.0975451610080641, -0.35355339059327373, -0.4903926402016152, -0.4619397662556434, -0.2777851165098011),
        (0.3535533905932738, 0.27778511650980114, -0.19134171618254486, -0.4903926402016152, -0.35355339059327384, 0.09754516100806415, 0.46193976625564326, 0.41573480615127273),
        (0.3535533905932738, 0.09754516100806417, -0.46193976625564337, -0.2777851165098011, 0.3535533905932737, 0.41573480615127273, -0.19134171618254495, -0.4903926402016153),
        (0.3535533905932738, -0.0975451610080641, -0.4619397662556434, 0.2777851165098009, 0.35355339059327384, -0.41573480615127256, -0.19134171618254528, 0.4903926402016152),
        (0.3535533905932738, -0.277785116509801, -0.19134171618254517, 0.4903926402016152, -0.35355339059327334, -0.09754516100806401, 0.46193976625564337, -0.4157348061512725),
        (0.3535533905932738, -0.4157348061512727, 0.191341716182545, 0.09754516100806439, -0.3535533905932736, 0.4903926402016153, -0.4619397662556432, 0.27778511650980076),
        (0.3535533905932738, -0.4903926402016152, 0.46193976625564326, -0.41573480615127256, 0.3535533905932733, -0.27778511650980076, 0.19134171618254478, -0.09754516100806429),
    ),
    4: (
        (0.3535533905932738, 0.46193976625564337, 0.3535533905932738, 0.19134171618254492),
        (0.3535533905932738, 0.19134171618254492, -0.35355339059327373, -0.4619397662556434),
        (0.3535533905932738, -0.19134171618254486, -0.35355339059327384, 0.46193976625564326),
        (0.3535533905932738, -0.46193976625564337, 0.3535533905932737, -0.19134171618254495),
    ),
    2: (
        (0.3535533905932738, 0.3535533905932738),
        (0.3535533905932738, -0.35355339059327373),
    ),
    1: (
        (0.3535533905932738,),
    ),
}


def total(xs):
    """numbers added left to right, one rounding each, as sum() did before
    Python 3.12 (whose sum() of floats compensates the roundings: other
    last bits, so now and then another pixel value on another computer)"""
    t = 0
    for x in xs:
        t += x
    return t


def idct(blk, n):
    """8x8 coefficients (row-major) -> n x n samples, level-shifted, clamped"""
    t = IDCT[n]
    tmp = [0.0] * (n * n)
    for u in range(n):                      # columns: rows of coefficients first
        col = blk[u::8][:n]
        if not any(col):
            continue
        for y in range(n):
            r = t[y]
            tmp[y * n + u] = total(r[v] * col[v] for v in range(n) if col[v])
    out = [0] * (n * n)
    for y in range(n):
        row = tmp[y * n:y * n + n]
        for x in range(n):
            r = t[x]
            v = int(round(total(r[u] * row[u] for u in range(n)) + 128))
            out[y * n + x] = 0 if v < 0 else 255 if v > 255 else v
    return out


class Bits:
    def __init__(self, d, o):
        self.d, self.o, self.acc, self.n = d, o, 0, 0

    def bit(self):
        if self.n == 0:
            b = self.d[self.o]
            self.o += 1
            if b == 0xFF:
                nxt = self.d[self.o]
                if nxt == 0:
                    self.o += 1
                elif 0xD0 <= nxt <= 0xD7:
                    die("restart marker inside a segment")
            self.acc, self.n = b, 8
        self.n -= 1
        return (self.acc >> self.n) & 1

    def get(self, k):
        v = 0
        for _ in range(k):
            v = (v << 1) | self.bit()
        return v

    def restart(self):
        self.n = 0
        if self.d[self.o] == 0xFF and 0xD0 <= self.d[self.o + 1] <= 0xD7:
            self.o += 2
        else:
            die("restart marker missing")


def huff_table(counts, syms):
    codes, code, k = {}, 0, 0
    for ln in range(1, 17):
        for _ in range(counts[ln - 1]):
            codes[(ln, code)] = syms[k]
            k += 1
            code += 1
        code <<= 1
    return codes


def decode(bits, table):
    code = 0
    for ln in range(1, 17):
        code = (code << 1) | bits.bit()
        s = table.get((ln, code))
        if s is not None:
            return s
    die("bad Huffman code")


def extend(v, t):
    return v if v >= (1 << (t - 1)) else v - (1 << t) + 1


def jpeg_decode(d, plan):
    """-> (width, height, RGB rows as bytearrays). plan(w, h)
    gives (s, x0, x1): decode at 1/s size (s 1, 2, 4 or 8) and only the
    columns x0 to x1 of that (the rest left black)"""
    if d[:2] != b"\xff\xd8":
        die("not a JPEG")
    q, dc, ac, comps, ri, o = {}, {}, {}, [], 0, 2
    w = h = 0
    while True:
        while d[o] != 0xFF:
            o += 1
        m = d[o + 1]
        o += 2
        if m in (0xD8, 0x01, 0xFF) or 0xD0 <= m <= 0xD7:
            if m == 0xFF:
                o -= 1
            continue
        ln = struct.unpack(">H", d[o:o + 2])[0]
        seg = d[o + 2:o + ln]
        if m == 0xDB:
            k = 0
            while k < len(seg):
                pq, tq = seg[k] >> 4, seg[k] & 15
                n = 128 if pq else 64
                vals = struct.unpack(">64H", seg[k + 1:k + 129]) if pq else list(seg[k + 1:k + 65])
                q[tq] = [0] * 64
                for i in range(64):
                    q[tq][ZZ[i]] = vals[i]
                k += 1 + n
        elif m == 0xC4:
            k = 0
            while k < len(seg):
                tc, th = seg[k] >> 4, seg[k] & 15
                counts = list(seg[k + 1:k + 17])
                n = sum(counts)
                (ac if tc else dc)[th] = huff_table(counts, list(seg[k + 17:k + 17 + n]))
                k += 17 + n
        elif m == 0xC0 or m == 0xC1:
            if seg[0] != 8:
                die("not an 8-bit JPEG")
            h, w = struct.unpack(">HH", seg[1:5])
            for i in range(seg[5]):
                c, s, tq = seg[6 + 3 * i:9 + 3 * i]
                comps.append({"id": c, "h": s >> 4, "v": s & 15, "tq": tq})
        elif 0xC2 <= m <= 0xCF and m not in (0xC4, 0xC8, 0xCC):
            die("not a baseline JPEG (marker %02X)" % m)
        elif m == 0xDD:
            ri = struct.unpack(">H", seg[:2])[0]
        elif m == 0xDA:
            ns = seg[0]
            sel = {}
            for i in range(ns):
                sel[seg[1 + 2 * i]] = (seg[2 + 2 * i] >> 4, seg[2 + 2 * i] & 15)
            o += ln
            break
        o += ln
    if len(comps) != 3 or ns != 3:
        die("expected a 3-component (YCbCr) picture")
    s, x0, x1 = plan(w, h)
    n = 8 // s                               # each 8x8 block gives n x n
    W, H = (w + s - 1) // s, (h + s - 1) // s
    hmax = max(c["h"] for c in comps)
    vmax = max(c["v"] for c in comps)
    mw, mh = 8 * hmax, 8 * vmax
    mx, my = (w + mw - 1) // mw, (h + mh - 1) // mh
    for c in comps:
        c["pw"], c["ph"] = mx * c["h"] * n, my * c["v"] * n
        c["plane"] = bytearray(c["pw"] * c["ph"])
        c["pred"] = 0
        c["dc"], c["ac"] = dc[sel[c["id"]][0]], ac[sel[c["id"]][1]]
    bits = Bits(d, o)
    k_ = 0
    for my_ in range(my):
        for mx_ in range(mx):
            if ri and k_ and k_ % ri == 0:
                bits.restart()
                for c in comps:
                    c["pred"] = 0
            k_ += 1
            for c in comps:
                qt = q[c["tq"]]
                for by in range(c["v"]):
                    for bx in range(c["h"]):
                        blk = [0] * 64
                        t = decode(bits, c["dc"])
                        diff = extend(bits.get(t), t) if t else 0
                        c["pred"] += diff
                        blk[0] = c["pred"] * qt[0]
                        k = 1
                        while k < 64:
                            rs = decode(bits, c["ac"])
                            r, sz = rs >> 4, rs & 15
                            if sz == 0:
                                if r != 15:
                                    break
                                k += 16
                                continue
                            k += r
                            blk[ZZ[k]] = extend(bits.get(sz), sz) * qt[ZZ[k]]
                            k += 1
                        px0 = (mx_ * c["h"] + bx) * n
                        # the picture's columns this block covers: outside x0-x1, not needed
                        if (px0 + n) * hmax <= x0 * c["h"] or px0 * hmax >= x1 * c["h"]:
                            continue
                        px = idct(blk, n)
                        y0 = (my_ * c["v"] + by) * n
                        pl, pw = c["plane"], c["pw"]
                        for y in range(n):
                            o2 = (y0 + y) * pw + px0
                            pl[o2:o2 + n] = bytes(px[y * n:y * n + n])
    # YCbCr -> RGB, chroma upsampled by pixel replication
    rows = []
    Y, Cb, Cr = comps
    for y in range(H):
        row = bytearray(W * 3)
        ly = y * Y["pw"]
        by_ = (y * Cb["v"] // vmax) * Cb["pw"]
        ry = (y * Cr["v"] // vmax) * Cr["pw"]
        for x in range(x0, x1):
            yy = Y["plane"][ly + x * Y["h"] // hmax]
            cb = Cb["plane"][by_ + x * Cb["h"] // hmax] - 128
            cr = Cr["plane"][ry + x * Cr["h"] // hmax] - 128
            for i, v in enumerate((yy + 1.402 * cr, yy - 0.344136 * cb - 0.714136 * cr, yy + 1.772 * cb)):
                v = int(round(v))
                row[x * 3 + i] = 0 if v < 0 else 255 if v > 255 else v
        rows.append(row)
    return W, H, rows


# ---- the iPod's shape ----
def crop_box(w, h, focus):
    """(x0, x1, y0, y1, height): the part kept and its height at WIDTH"""
    nh = round(h * WIDTH / w)
    if nh > TALL:
        ch = round(w * TALL / WIDTH)
        y0 = (h - ch) // 2
        return 0, w, y0, y0 + ch, TALL
    if nh < SHORT:
        cw = round(h * WIDTH / SHORT)
        x0 = min(max(round(focus * w - cw / 2), 0), w - cw)
        return x0, x0 + cw, 0, h, SHORT
    return 0, w, 0, h, nh


def scaled(w, h, rows, nw, nh):
    """area average (box filter) to nw x nh"""
    def weights(n, m):
        s, out = n / m, []
        for i in range(m):
            a, b = i * s, (i + 1) * s
            taps, j = [], int(a)
            while j < b and j < n:
                lo, hi = max(a, j), min(b, j + 1)
                if hi > lo:
                    taps.append((j, (hi - lo) / s))
                j += 1
            out.append(taps)
        return out
    wx, wy = weights(w, nw), weights(h, nh)
    across = []
    for r in rows:
        nr = [0.0] * (nw * 3)
        for i, taps in enumerate(wx):
            for c in range(3):
                nr[i * 3 + c] = total(r[j * 3 + c] * f for j, f in taps)
        across.append(nr)
    out = []
    for taps in wy:
        row = bytearray(nw * 3)
        for k in range(nw * 3):
            v = int(round(total(across[j][k] * f for j, f in taps)))
            row[k] = 0 if v < 0 else 255 if v > 255 else v
        out.append(row)
    return out


def fitted(w, h, rows, focus):
    x0, x1, y0, y1, nh = crop_box(w, h, focus)
    if (x0, x1, y0, y1) != (0, w, 0, h):
        rows = [r[x0 * 3:x1 * 3] for r in rows[y0:y1]]
    return nh, scaled(x1 - x0, y1 - y0, rows, WIDTH, nh)


def jpeg_plan(focus):
    def plan(w, h):
        x0, x1, y0, y1, nh = crop_box(w, h, focus)
        s = 8
        while s > 1 and ((x1 - x0) / s < 1.5 * WIDTH or (y1 - y0) / s < 1.5 * nh):
            s //= 2
        W, H = (w + s - 1) // s, (h + s - 1) // s
        x0, x1, _, _, _ = crop_box(W, H, focus)
        return s, x0, x1
    return plan


def write(out, name, nh, rows, a, what):
    data = png(WIDTH, nh, rows)
    tmp = os.path.join(out, "ambience.png.part")
    open(tmp, "wb").write(data)
    os.replace(tmp, os.path.join(out, "ambience.png"))
    lines = ["name=%s" % name]
    for key, k in (("highlightColor", "highlight"), ("secondaryHighlightColor", "secondaryHighlight"),
                   ("primaryColor", "primary")):
        v = str(a.get(key, ""))
        if v.startswith("#") and all(ch in "0123456789abcdefABCDEF" for ch in v[1:]) and len(v) in (7, 9):
            lines.append("%s=%s" % (k, v))
    open(os.path.join(out, "ambience.txt"), "w").write("\n".join(lines) + "\n")
    print("mkambience: %s/ambience.png: %d x %d from %s, SHA-256 %s" %
          (out, WIDTH, nh, what, hashlib.sha256(data).hexdigest()), flush=True)
    print("mkambience: %s/ambience.txt: %s" % (out, ", ".join(lines)), flush=True)


def png(w, h, rows):
    raw = b"".join(b"\x00" + bytes(r) for r in rows)
    # stored deflate blocks (no compression): the same bytes from every zlib
    z, k = bytearray(b"\x78\x01"), 0
    while True:
        part = raw[k:k + 65535]
        k += len(part)
        last = k >= len(raw)
        z += bytes([1 if last else 0]) + struct.pack("<HH", len(part), len(part) ^ 0xFFFF) + part
        if last:
            break
    z += struct.pack(">I", zlib.adler32(raw) & 0xFFFFFFFF)

    def chunk(t, b):
        return struct.pack(">I", len(b)) + t + b + struct.pack(">I", zlib.crc32(t + b) & 0xFFFFFFFF)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + \
        chunk(b"IDAT", bytes(z)) + chunk(b"IEND", b"")


def listing():
    for n, (p, what) in NAMES.items():
        print("  %-11s %s%s" % (n, what, " (the default)" if n == DEFAULT else ""))


def main():
    if sys.argv[1:] == ["--list"]:
        listing()
        return
    if len(sys.argv) not in (3, 4):
        sys.exit(__doc__)
    cache, out = sys.argv[1], sys.argv[2]
    pick = sys.argv[3] if len(sys.argv) == 4 else DEFAULT
    if pick not in NAMES:
        print("mkambience: no ambience %r. The ones here:" % pick, flush=True)
        listing()
        die("pick one of those names")
    os.makedirs(out, exist_ok=True)
    os.makedirs(cache, exist_ok=True)
    pkg, what = NAMES[pick]
    files = rpm_files(fetch(cache, pkg))
    meta = files.get("usr/share/ambience/%s/%s.ambience" % (pick, pick))
    if meta is None:
        die("no ambience %r in %s" % (pick, os.path.basename(PKGS[pkg][0])))
    a = json.loads(meta.decode("utf-8"))
    pic = files.get("usr/share/ambience/%s/images/%s" % (pick, a["wallpaper"]))
    if pic is None:
        die("the ambience's picture is not in the package")
    print("mkambience: %s (%s): decoding Jolla's %d KB picture (pure Python)" % (pick, what, len(pic) // 1024),
          flush=True)
    focus = FOCUS.get(pick, 0.5)
    size = []

    def plan(w, h):
        size[:] = [w, h]
        return jpeg_plan(focus)(w, h)
    w, h, rows = jpeg_decode(pic, plan)
    nh, rows = fitted(w, h, rows, focus)
    write(out, pick, nh, rows, a, "Jolla's %d x %d" % tuple(size))


if __name__ == "__main__":
    main()
