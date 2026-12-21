/*
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * TempleOS's screen work done by QEMU (included by hw/display/vga.c).
 *
 * Each frame TempleOS draws its 80 x 60 text layer into an 8-bit 640 x 480
 * picture (gr.dc2: GrUpdateTextBG, GrUpdateTextFG), draws its windows'
 * graphics over it, merges its graphics layer (gr.dc: DCBlotColor8), draws
 * the pointer and menus, then turns the picture into the VGA's four planes
 * and writes the changed ones (DCBlotColor4, GrUpdateVGAGraphics;
 * Adam/Gr/GrScrn.HC: GrUpdateScrn). On the iPod, that x86 code translated
 * for a 32-bit ARM was nearly all of each frame (TempleOS's own profiler:
 * the copy 79%, the text layer most of the rest). Here the text layer, the
 * merge and the copy are native code with the same result, asked for by
 * TempleOS's patch (templeos/nano-patch.hc) through these ports; its
 * windows, graphics, pointer and menus are still TempleOS's own code, in
 * between. The VGA memory ends up as TempleOS's own code would have left
 * it, and QEMU's VGA shows it as before.
 *
 * Ports 0x5f0-0x5ff:
 *   read32 0x5f0    "NANO" (0x4f4e414e): this is here (NANO_PV=0 in the
 *                   environment: it says nothing, TempleOS does it all)
 *   write32 0x5f0   gr.dc2's body, 0x5f4 gr.dc's body, 0x5f8 gr.text_base,
 *                   0x5fc text.font (guest addresses)
 *   write8 0x5fe    4, 5: the text layer into gr.dc2 (5: blinking text in
 *                      its other phase, TempleOS's Blink),
 *                   1: gr.dc merged into gr.dc2,
 *                   2: gr.dc2 into the VGA's planes, changed 8-pixel
 *                      groups only,
 *                   3: start again (the next 2 writes the VGA whole, the
 *                      next 4 draws every cell)
 *
 * gr.dc2 is written with nano_ram_write_nocode (system/physmem.c): a
 * picture, never code, so TCG's translated code sharing its first and last
 * pages is left alone (address_space_write would throw it away every
 * frame: on the iPod that cost a third of the time). Only what needs it is
 * written: the cells whose text changed, and the 8-pixel groups that held
 * something else at the end of the last frame (the pointer, scroll bars,
 * menus, the graphics layer), which 2 finds as it compares.
 */
#define NANO_PV_PORT  0x5f0
#define NANO_PV_MAGIC 0x4f4e414eu
#define NANO_PV_W     640
#define NANO_PV_H     480
#define NANO_PV_PIX   (NANO_PV_W * NANO_PV_H)
#define NANO_PV_N     (NANO_PV_PIX / 8)
#define NANO_PV_COLS  80
#define NANO_PV_ROWS  60
#define NANO_PV_CELLS (NANO_PV_COLS * NANO_PV_ROWS)
/* Kernel/KernelA.HH */
#define NANO_ATTRF_BLINK     0x10000000u
#define NANO_ATTRF_INVERT    0x20000000u
#define NANO_ATTRF_SEL       0x40000000u
#define NANO_ATTRF_UNDERLINE 0x80000000u

typedef struct NanoPV {
    MemoryRegion io;
    VGACommonState *vga;
    uint32_t dc2, gdc, text, font;
    bool cache_valid, txt_valid;
    uint64_t cache[NANO_PV_N];          /* what the VGA has, 8 pixels a word */
    uint8_t txt[NANO_PV_PIX];           /* the text layer, as last drawn */
    uint32_t cell[NANO_PV_CELLS];       /* each cell as last drawn */
    uint64_t font_was[256];
    uint64_t buf[NANO_PV_N];            /* a picture read when not mappable */
    uint8_t stale[NANO_PV_N];           /* gr.dc2's word differs from txt */
} NanoPV;

static NanoPV nano_pv;

/* the guest's memory at addr, len bytes, to read: mapped when it is RAM,
 * else copied into buf; NULL if neither */
static const uint8_t *nano_pv_get(hwaddr addr, hwaddr len, void *buf, void **mapped)
{
    hwaddr l = len;
    void *p = address_space_map(&address_space_memory, addr, &l, false, MEMTXATTRS_UNSPECIFIED);

    *mapped = NULL;
    if (p && l == len) {
        *mapped = p;
        return p;
    }
    if (p) {
        address_space_unmap(&address_space_memory, p, l, false, 0);
    }
    if (address_space_read(&address_space_memory, addr, MEMTXATTRS_UNSPECIFIED, buf, len) != MEMTX_OK) {
        return NULL;
    }
    return buf;
}

static void nano_pv_put(void *mapped, hwaddr len)
{
    if (mapped) {
        address_space_unmap(&address_space_memory, mapped, len, false, 0);
    }
}

/* a cell's colour byte after its flags (selected: inverted; INVERT, and
 * BLINK in Blink's other phase: its two colours swapped) */
static inline uint8_t nano_pv_attr(uint32_t ch, bool blink)
{
    uint8_t a = ch >> 8;

    if (ch & NANO_ATTRF_SEL) {
        a ^= 0xff;
    }
    if (ch & NANO_ATTRF_INVERT) {
        a = (uint8_t)(a << 4 | a >> 4);
    }
    if ((ch & NANO_ATTRF_BLINK) && blink) {
        a = (uint8_t)(a << 4 | a >> 4);
    }
    return a;
}

/* a character's 8 x 8 (row r in byte r, the leftmost pixel bit 0) in its
 * foreground colour at d: GrRopEquU8NoClipping */
static inline void nano_pv_glyph(uint8_t *d, uint64_t g, uint8_t fg)
{
    for (int y = 0; y < 8; y++, g >>= 8) {
        uint8_t bits = g;

        for (int x = 0; bits; x++, bits >>= 1) {
            if (bits & 1) {
                d[y * NANO_PV_W + x] = fg;
            }
        }
    }
}

/* GrUpdateTextBG, then GrUpdateTextFG, with no panning (TempleOS's own code
 * draws those frames): each cell's 8 x 8 in its background colour, then its
 * character in its foreground colour (underlined: the last row whole),
 * shifted by the cell's own offset if it has one. Cells drawn as before are
 * not drawn again unless a cell has an offset (it reaches into others) */
static void nano_pv_text(NanoPV *p, bool blink)
{
    static uint32_t tbb[NANO_PV_CELLS];
    static uint64_t fontb[256];
    void *mt, *mf;
    const uint8_t *tb, *fontp;
    uint8_t *end = p->txt + NANO_PV_PIX - 7 * NANO_PV_W - 8;
    bool all = !p->txt_valid;

    if (!p->dc2 || !p->text || !p->font) {
        return;
    }
    tb = nano_pv_get(p->text, sizeof(tbb), tbb, &mt);
    fontp = nano_pv_get(p->font, sizeof(fontb), fontb, &mf);
    if (!tb || !fontp) {
        nano_pv_put(mt, sizeof(tbb));
        nano_pv_put(mf, sizeof(fontb));
        return;
    }
    for (int c = 0; c < 256; c++) {
        uint64_t g = ldq_le_p(fontp + c * 8);

        if (g != p->font_was[c]) {
            p->font_was[c] = g;
            all = true;
        }
    }
    for (int i = 0; i < NANO_PV_CELLS && !all; i++) {
        if (ldl_le_p(tb + i * 4) & 0x03ff0000) {
            all = true;
        }
    }
    /* background, then foreground (an offset character may reach a cell
     * drawn after it) */
    for (int i = 0; i < NANO_PV_CELLS; i++) {
        uint32_t ch = ldl_le_p(tb + i * 4);
        uint8_t a = nano_pv_attr(ch, blink);
        uint32_t key = (ch & (0x03ff00ff | NANO_ATTRF_UNDERLINE)) | (uint32_t)a << 8;
        uint8_t *d = p->txt + (i / NANO_PV_COLS) * 8 * NANO_PV_W + (i % NANO_PV_COLS) * 8;

        if (!all && key == p->cell[i]) {
            continue;
        }
        p->cell[i] = key;
        for (int y = 0; y < 8; y++) {
            memset(d + y * NANO_PV_W, a >> 4, 8);
            p->stale[(d - p->txt) / 8 + y * (NANO_PV_W / 8)] = 1;
        }
        if (!all) {
            uint64_t g = p->font_was[ch & 0xff];

            if (ch & NANO_ATTRF_UNDERLINE) {
                g |= 0xff00000000000000ull;
            }
            nano_pv_glyph(d, g, a & 0x0f);
        }
    }
    for (int i = 0; i < NANO_PV_CELLS && all; i++) {
        uint32_t ch = ldl_le_p(tb + i * 4);
        uint64_t g = p->font_was[ch & 0xff];
        uint8_t *d = p->txt + (i / NANO_PV_COLS) * 8 * NANO_PV_W + (i % NANO_PV_COLS) * 8;
        unsigned off = (ch >> 16) & 0x3ff;

        if (ch & NANO_ATTRF_UNDERLINE) {
            g |= 0xff00000000000000ull;
        }
        if (off) {
            int x = off & 0x1f, y = off >> 5;

            if (x & 0x10) {
                x -= 0x20;
            }
            if (y & 0x10) {
                y -= 0x20;
            }
            d += y * NANO_PV_W + x;
            if (d < p->txt || d >= end) {
                continue;
            }
        }
        if (g) {
            nano_pv_glyph(d, g, nano_pv_attr(ch, blink) & 0x0f);
        }
    }
    p->txt_valid = true;
    nano_pv_put(mt, sizeof(tbb));
    nano_pv_put(mf, sizeof(fontb));
    /* the stale words, a run at a time */
    for (int i = 0; i < NANO_PV_N;) {
        const uint8_t *a = memchr(p->stale + i, 1, NANO_PV_N - i);
        int j;

        if (!a) {
            break;
        }
        i = a - p->stale;
        for (j = i; j < NANO_PV_N && p->stale[j]; j++) {
            p->stale[j] = 0;
        }
        nano_ram_write_nocode(p->dc2 + i * 8, p->txt + i * 8, (j - i) * 8);
        i = j;
    }
}

/* gr.dc over gr.dc2, byte by byte where gr.dc is not TRANSPARENT (0xff):
 * DCBlotColor8. Only the words that have any of gr.dc are written */
static void nano_pv_merge(NanoPV *p)
{
    void *mg;
    const uint8_t *g;

    if (!p->dc2 || !p->gdc || !(g = nano_pv_get(p->gdc, NANO_PV_PIX, p->buf, &mg))) {
        return;
    }
    for (int i = 0; i < NANO_PV_N; i++) {
        uint64_t s, d;
        uint8_t w[8];

        /* four words at a time while they are all transparent */
        while (!((uintptr_t)g & 3) && i + 4 <= NANO_PV_N) {
            const uint32_t *q = (const uint32_t *)(g + i * 8);

            if ((q[0] & q[1] & q[2] & q[3] & q[4] & q[5] & q[6] & q[7]) != 0xffffffffu) {
                break;
            }
            i += 4;
        }
        if (i >= NANO_PV_N) {
            break;
        }
        s = ldq_le_p(g + i * 8);
        if (s == ~0ull) {
            continue;
        }
        if (address_space_read(&address_space_memory, p->dc2 + i * 8, MEMTXATTRS_UNSPECIFIED,
                               w, 8) != MEMTX_OK) {
            break;
        }
        d = ldq_le_p(w);
        for (int j = 0; j < 64; j += 8) {
            uint64_t b = (s >> j) & 0xff;

            if (b != 0xff) {
                d = (d & ~(0xffull << j)) | (b << j);
            }
        }
        stq_le_p(w, d);
        nano_ram_write_nocode(p->dc2 + i * 8, w, 8);
    }
    nano_pv_put(mg, NANO_PV_PIX);
}

/* gr.dc2 into the VGA's four planes: 8 pixels a byte, the leftmost in the
 * byte's top bit, plane k the pixels' bit k (DCBlotColor4, then
 * GrUpdateVGAGraphics' bit reversal). QEMU's VGA keeps the planes of each
 * byte together in one 32-bit word, plane 0 lowest (vga_mem_writeb) */
static void nano_pv_show(NanoPV *p)
{
    VGACommonState *s = p->vga;
    void *md;
    const uint8_t *d;
    int lo = -1, hi = -1;

    if (!p->dc2 || s->vram_size < NANO_PV_N * 4 || !(d = nano_pv_get(p->dc2, NANO_PV_PIX, p->buf, &md))) {
        return;
    }
    for (int i = 0; i < NANO_PV_N; i++) {
        uint64_t v;
        uint32_t w = 0;

#if !HOST_BIG_ENDIAN
        /* the usual case, on the iPod's 32-bit ARM: 32-bit words, no
         * 64-bit arithmetic, until a word differs from what the VGA has */
        if (!((uintptr_t)d & 3)) {
            const uint32_t *a = (const uint32_t *)d + 2 * i;
            const uint32_t *t = (const uint32_t *)p->txt + 2 * i;
            const uint32_t *c = (const uint32_t *)p->cache + 2 * i;

            if ((a[0] ^ t[0]) | (a[1] ^ t[1])) {
                p->stale[i] = 1;
            }
            if (p->cache_valid && a[0] == c[0] && a[1] == c[1]) {
                continue;
            }
            v = (uint64_t)a[1] << 32 | a[0];
        } else
#endif
        {
            v = ldq_le_p(d + i * 8);
            if (v != ldq_le_p(p->txt + i * 8)) {
                p->stale[i] = 1;
            }
            if (p->cache_valid && v == p->cache[i]) {
                continue;
            }
        }
        p->cache[i] = v;
        for (int k = 0; k < 4; k++) {
            uint32_t b = 0;

            for (int j = 0; j < 8; j++) {
                b |= (uint32_t)((v >> (8 * j + k)) & 1) << (7 - j);
            }
            w |= b << (8 * k);
        }
        stl_le_p(s->vram_ptr + i * 4, w);
        if (lo < 0) {
            lo = i;
        }
        hi = i;
    }
    nano_pv_put(md, NANO_PV_PIX);
    p->cache_valid = true;
    if (lo >= 0) {
        memory_region_set_dirty(&s->vram, (hwaddr)lo * 4, (hwaddr)(hi - lo + 1) * 4);
    }
    /* a TempleOS frame, as its own copy counts them (plane 1 chosen) */
    qatomic_inc(&vga_plane1_selects);
}

static uint64_t nano_pv_io_read(void *opaque, hwaddr addr, unsigned size)
{
    static int off = -1;

    if (off < 0) {
        const char *e = getenv("NANO_PV");

        off = e && !strcmp(e, "0");
    }
    return addr == 0 && !off ? NANO_PV_MAGIC : 0;
}

static void nano_pv_io_write(void *opaque, hwaddr addr, uint64_t val, unsigned size)
{
    NanoPV *p = opaque;

    switch (addr) {
    case 0:
        p->dc2 = val;
        break;
    case 4:
        p->gdc = val;
        break;
    case 8:
        p->text = val;
        break;
    case 12:
        p->font = val;
        break;
    case 14:
        if (val == 4 || val == 5) {
            nano_pv_text(p, val == 5);
        } else if (val == 1) {
            nano_pv_merge(p);
        } else if (val == 2) {
            nano_pv_show(p);
        } else if (val == 3) {
            p->cache_valid = false;
            p->txt_valid = false;
        }
        break;
    }
}

static const MemoryRegionOps nano_pv_ops = {
    .read = nano_pv_io_read,
    .write = nano_pv_io_write,
    .valid = { .min_access_size = 1, .max_access_size = 4 },
    .impl = { .min_access_size = 1, .max_access_size = 4 },
    .endianness = DEVICE_LITTLE_ENDIAN,
};

static void nano_pv_init(VGACommonState *s, Object *obj, MemoryRegion *address_space_io)
{
    nano_pv.vga = s;
    memory_region_init_io(&nano_pv.io, obj, &nano_pv_ops, &nano_pv, "nano-pv", 16);
    memory_region_add_subregion(address_space_io, NANO_PV_PORT, &nano_pv.io);
}
