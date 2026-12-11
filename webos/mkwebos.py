#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""mkwebos.py CACHE OUT.sqfs [WALLPAPER.png]: webOS 1.4.5's own system, as
Palm shipped it for the Pixi Plus, made into one squashfs image for the iPod;
and, when asked, its wallpaper made 320 x 576 (the screen webOS draws on the
iPod: webOS/webos.sh puts it in place of Palm's 320 x 480 one, in RAM).

The system comes from Palm's webOS Doctor for the Pixi Plus (the tool that
reinstalled a phone), kept by the Internet Archive:
  https://archive.org/download/webOSDoctors/webosdoctorp121ewweu-wr.jar
It is downloaded into CACHE once and checked (SHA-256 and size). Inside it:
resources/webOS.tar, and in that nova-cust-image-pixie.rootfs.tar.gz, the
phone's root file system. That tar goes into the image unchanged: every
file, owner and mode as Palm made them; only the times are fixed (and the
image's own), so the same download gives the same image on any computer
(a Mac or Linux: only the standard library, curl when there is one, and
mksquashfs). What
the iPod needs differently (screen size, battery, no phone) is done in RAM
when it starts (webos.sh), never to these files.

Needs: python3 (3.8+), mksquashfs 4.6 or later with lz4 (MKSQUASHFS=path
to pick one); curl if it is there (it can go on after a break), else
Python's own urllib. Run it as python3 -I.
"""
import gzip, hashlib, os, shutil, struct, subprocess, sys, tarfile, zipfile, zlib

URL = "https://archive.org/download/webOSDoctors/webosdoctorp121ewweu-wr.jar"
SHA256 = "311e36b3f47d1de897322f994438f1bb1fbb46331137d902f8c9e69a334b5a5d"
SIZE = 215973855
INNER = "resources/webOS.tar"
ROOTFS = "./nova-cust-image-pixie.rootfs.tar.gz"
MTIME = 1276473600   # 2010-06-14, the day Palm made this build
WALLPAPER = "./usr/lib/luna/system/luna-systemui/images/flowers.png"
SCREEN = (320, 576)  # what LunaSysMgr draws on the iPod (webos.sh, fbshim)


def log(m):
    print("mkwebos: " + m, flush=True)


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for b in iter(lambda: f.read(1 << 20), b""):
            h.update(b)
    return h.hexdigest()


def fetch(cache):
    os.makedirs(cache, exist_ok=True)
    path = os.path.join(cache, os.path.basename(URL))
    for attempt in (1, 2):
        if not os.path.exists(path) or os.path.getsize(path) != SIZE:
            log("downloading %s (%.0f MB, from the Internet Archive)" % (os.path.basename(URL), SIZE / 1e6))
            if shutil.which("curl"):
                subprocess.run(["curl", "-fSL", "--retry", "3", "-C", "-", "-o", path + ".part", URL], check=True)
            else:
                import urllib.request
                with urllib.request.urlopen(URL, timeout=120) as r, open(path + ".part", "wb") as f:
                    shutil.copyfileobj(r, f, 1 << 20)
            os.replace(path + ".part", path)
        if sha256(path) == SHA256:
            return path
        log("checksum differs, downloading again")
        os.unlink(path)
    sys.exit("mkwebos: the download does not match its SHA-256 (%s); stopping" % SHA256)


# ---- the wallpaper: PNG in and out with the standard library only (no
# image tools needed, on a Mac or on Linux); Palm's is 8-bit RGBA or RGB,
# not interlaced
def png_read(data):
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("not a PNG")
    i, idat = 8, []
    while i < len(data):
        n, kind = struct.unpack(">I4s", data[i:i + 8])
        body = data[i + 8:i + 8 + n]
        if kind == b"IHDR":
            w, h, depth, ctype, _, _, inter = struct.unpack(">IIBBBBB", body)
            if depth != 8 or ctype not in (2, 6) or inter:
                raise ValueError("PNG kind not handled (depth %d, colour type %d)" % (depth, ctype))
        elif kind == b"IDAT":
            idat.append(body)
        i += 12 + n
    bpp = 4 if ctype == 6 else 3
    raw, stride = zlib.decompress(b"".join(idat)), w * bpp
    rows, prev = [], bytearray(stride)
    for y in range(h):
        o = y * (stride + 1)
        f, line = raw[o], bytearray(raw[o + 1:o + 1 + stride])
        for x in range(stride):
            a = line[x - bpp] if x >= bpp else 0
            b = prev[x]
            c = prev[x - bpp] if x >= bpp else 0
            if f == 1:
                line[x] = (line[x] + a) & 255
            elif f == 2:
                line[x] = (line[x] + b) & 255
            elif f == 3:
                line[x] = (line[x] + (a + b) // 2) & 255
            elif f == 4:
                pa, pb, pc = abs(b - c), abs(a - c), abs(a + b - 2 * c)
                line[x] = (line[x] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        prev = line
        if bpp == 3:
            rgba = bytearray(w * 4)
            for k in range(w):
                rgba[4 * k:4 * k + 3] = line[3 * k:3 * k + 3]
                rgba[4 * k + 3] = 255
            rows.append(rgba)
        else:
            rows.append(line)
    return w, h, rows


def png_write(w, h, rows):
    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body) & 0xffffffff)
    raw = b"".join(b"\0" + bytes(r) for r in rows)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))


def fill(w, h, rows, W, H):
    """scaled to cover W x H (bilinear), the middle kept"""
    k = max(W / w, H / h)
    ox, oy = (w * k - W) / 2, (h * k - H) / 2
    out = []
    for Y in range(H):
        sy = min(max((Y + 0.5 + oy) / k - 0.5, 0), h - 1)
        y0 = int(sy); y1 = min(y0 + 1, h - 1); fy = sy - y0
        r0, r1, line = rows[y0], rows[y1], bytearray(W * 4)
        for X in range(W):
            sx = min(max((X + 0.5 + ox) / k - 0.5, 0), w - 1)
            x0 = int(sx); x1 = min(x0 + 1, w - 1); fx = sx - x0
            for c in range(4):
                top = r0[4 * x0 + c] * (1 - fx) + r0[4 * x1 + c] * fx
                bot = r1[4 * x0 + c] * (1 - fx) + r1[4 * x1 + c] * fx
                line[4 * X + c] = int(top * (1 - fy) + bot * fy + 0.5)
        out.append(line)
    return out


def wallpaper(jar, out):
    with zipfile.ZipFile(jar) as z, z.open(INNER) as inner:
        with tarfile.open(fileobj=inner, mode="r|") as t:
            for m in t:
                if m.name == ROOTFS:
                    break
            with tarfile.open(fileobj=gzip.GzipFile(fileobj=t.extractfile(m)), mode="r|") as r:
                for f in r:
                    if f.name == WALLPAPER:
                        data = r.extractfile(f).read()
                        break
                else:
                    sys.exit("mkwebos: no %s in the system" % WALLPAPER)
    w, h, rows = png_read(data)
    open(out + ".part", "wb").write(png_write(SCREEN[0], SCREEN[1], fill(w, h, rows, *SCREEN)))
    os.replace(out + ".part", out)
    log("%s: Palm's %d x %d wallpaper made %d x %d" % (out, w, h, SCREEN[0], SCREEN[1]))


def without_devices(src, dst):
    """Copy a tar stream to dst block by block, as it is, but without its
    device files (/dev's nodes). mksquashfs built on macOS stores their
    numbers wrongly (major 29 became 29 << 12), so a Mac and Linux made
    different images; webos.sh binds the Linux tile's /dev over the image's,
    so the image's nodes were never used. Returns how many it left out."""
    def get(n):
        b = b""
        while len(b) < n:
            c = src.read(n - len(b))
            if not c:
                break
            b += c
        return b
    left = 0
    while True:
        h = get(512)
        if len(h) < 512 or h == bytes(512):
            dst.write(h)
            for b in iter(lambda: src.read(1 << 20), b""):
                dst.write(b)
            return left
        f = h[124:136]
        size = int.from_bytes(f[1:], "big") if f[0] & 0x80 else int(f.strip(b"\0 ") or b"0", 8)
        body = get((size + 511) // 512 * 512)
        if h[156:157] in (b"3", b"4"):
            left += 1
            continue
        dst.write(h)
        dst.write(body)


def main():
    if len(sys.argv) not in (3, 4):
        sys.exit(__doc__)
    cache, out = (os.path.abspath(a) for a in sys.argv[1:3])
    jar = fetch(cache)
    log("%s: checked" % os.path.basename(jar))
    mk = os.environ.get("MKSQUASHFS", "mksquashfs")
    if os.path.exists(out):
        os.unlink(out)
    with zipfile.ZipFile(jar) as z, z.open(INNER) as inner:
        with tarfile.open(fileobj=inner, mode="r|") as t:
            for m in t:
                if m.name == ROOTFS:
                    break
            else:
                sys.exit("mkwebos: %s has no %s" % (INNER, ROOTFS))
            src = gzip.GzipFile(fileobj=t.extractfile(m))
            log("making the image (about 200 MB; a few minutes)")
            # the tar has no entry for the top folder: without -root-*,
            # mksquashfs gave it the builder's own uid, gid and 0777, so
            # each computer (and user) made a different image
            p = subprocess.Popen([mk, "-", out, "-tar", "-comp", "lz4", "-b", "16384", "-noappend", "-quiet",
                                  "-no-progress", "-mkfs-time", str(MTIME), "-all-time", str(MTIME),
                                  "-root-uid", "0", "-root-gid", "0", "-root-mode", "0755"],
                                 stdin=subprocess.PIPE)
            left = without_devices(src, p.stdin)
            p.stdin.close()
            if p.wait():
                sys.exit("mkwebos: mksquashfs failed")
            n = src.tell()
    log("%s: %.1f MB (from %.0f MB of files; %d device files left out, webOS gets the tile's /dev), SHA-256 %s"
        % (out, os.path.getsize(out) / 1e6, n / 1e6, left, sha256(out)))
    if len(sys.argv) == 4:
        wallpaper(jar, os.path.abspath(sys.argv[3]))


if __name__ == "__main__":
    main()
