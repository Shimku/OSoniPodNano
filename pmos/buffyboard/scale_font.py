#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""scale_font.py FONT_32_C PX OUT_C: buffybox's own font (shared/fonts/
font_32.c, LVGL's format from lv_font_conv: 4 bits a pixel, no compression,
no kerning) at PX pixels instead of 32, for the iPod nano's 240 x 432
screen. Each glyph is resampled from the 32-pixel one (area-weighted: every
source pixel's coverage spread over the new pixels it overlaps), so the
glyphs, the character ranges and the names (glyph_bitmap, bbx_font_32) stay
the same; the advance widths, line height and baseline scale with them."""
import math, re, sys


def nibbles(data, n):
    out = []
    for b in data:
        out += [b >> 4, b & 15]
    return out[:n]


def pack(px):
    if len(px) % 2:
        px = px + [0]
    return [(px[i] << 4) | px[i + 1] for i in range(0, len(px), 2)]


def scale_glyph(bits, w, h, ox, oy, s):
    """bits: w*h values 0..15, rows top to bottom; ox, oy: the box's left
    and bottom (from the baseline, up). Returns the new box and values."""
    if w == 0 or h == 0:
        return 0, 0, 0, 0, []
    nx0, nx1 = math.floor(ox * s), math.ceil((ox + w) * s)
    ny0, ny1 = math.floor(oy * s), math.ceil((oy + h) * s)
    nw, nh = nx1 - nx0, ny1 - ny0
    acc = [0.0] * (nw * nh)
    for r in range(h):
        Y = oy + h - 1 - r                      # this row, from the baseline up
        ya, yb = Y * s, (Y + 1) * s
        for c in range(w):
            v = bits[r * w + c]
            if not v:
                continue
            X = ox + c
            xa, xb = X * s, (X + 1) * s
            for NY in range(math.floor(ya), math.ceil(yb)):
                oyl = min(yb, NY + 1) - max(ya, NY)
                if oyl <= 0:
                    continue
                for NX in range(math.floor(xa), math.ceil(xb)):
                    oxl = min(xb, NX + 1) - max(xa, NX)
                    if oxl > 0:
                        acc[(ny1 - 1 - NY) * nw + (NX - nx0)] += v * oxl * oyl
    return nw, nh, nx0, ny0, [min(15, int(a + 0.5)) for a in acc]


def main():
    src, px, out = sys.argv[1], int(sys.argv[2]), sys.argv[3]
    t = open(src).read()
    s = px / 32.0
    m = re.search(r"(glyph_bitmap\[\] = \{)(.*?)(\n\};)", t, re.S)
    data = bytes(int(x, 16) for x in re.findall(r"0x([0-9a-fA-F]{1,2})\b", re.sub(r"/\*.*?\*/", "", m.group(2), flags=re.S)))
    d = re.search(r"(glyph_dsc\[\] = \{)(.*?)(\n\};)", t, re.S)
    dsc = [dict((k, int(v)) for k, v in re.findall(r"\.(\w+) = (-?\d+)", e))
           for e in re.findall(r"\{([^{}]*)\}", d.group(2))]
    new_bytes, new_dsc = [], []
    for g in dsc:
        w, h = g["box_w"], g["box_h"]
        bits = nibbles(data[g["bitmap_index"]:g["bitmap_index"] + (w * h + 1) // 2], w * h)
        nw, nh, nox, noy, nb = scale_glyph(bits, w, h, g["ofs_x"], g["ofs_y"], s)
        new_dsc.append(dict(bitmap_index=len(new_bytes), adv_w=int(g["adv_w"] * s + 0.5),
                            box_w=nw, box_h=nh, ofs_x=nox, ofs_y=noy))
        new_bytes += pack(nb)
    if not new_bytes:
        new_bytes = [0]
    lines = ["    " + ", ".join("0x%02x" % b for b in new_bytes[i:i + 16]) + "," for i in range(0, len(new_bytes), 16)]
    t = t[:m.start(2)] + "\n" + "\n".join(lines) + t[m.end(2):]
    d = re.search(r"(glyph_dsc\[\] = \{)(.*?)(\n\};)", t, re.S)
    body = ",\n".join("    {.bitmap_index = %(bitmap_index)d, .adv_w = %(adv_w)d, .box_w = %(box_w)d, "
                      ".box_h = %(box_h)d, .ofs_x = %(ofs_x)d, .ofs_y = %(ofs_y)d}" % g for g in new_dsc)
    t = t[:d.start(2)] + "\n" + body + t[d.end(2):]
    def num(name, f):
        global_t = re.search(r"\.%s = (-?\d+)," % name, t)
        return t[:global_t.start(1)] + str(f(int(global_t.group(1)))) + t[global_t.end(1):]
    t = num("line_height", lambda v: math.ceil(v * s))
    t = num("base_line", lambda v: math.ceil(v * s))
    t = num("underline_position", lambda v: int(math.floor(v * s)))
    t = re.sub(r" \* Size: 32 px", " * Size: %d px (scale_font.py: font_32.c's 32 px glyphs resampled)" % px, t, count=1)
    open(out, "w").write(t)
    print("scale_font: %d glyphs, %d px, bitmaps %d -> %d bytes" % (len(dsc), px, len(data), len(new_bytes)))


if __name__ == "__main__":
    main()
