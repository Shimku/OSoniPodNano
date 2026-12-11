// SPDX-License-Identifier: MIT
/*
 * n7gl's GPU side: /dev/mbx, texture memory and the scene's words.
 *
 * The words are the S5L8740's tile accelerator format as the iPod's own GL
 * driver writes it (initramfs/mbxtest.c draws the same way; NanoEmu's
 * nano7_mbxr.c documents every field): per draw a header with all its state
 * blocks (ISP/TSP word, alpha test, texture layer 0, tile region, vertex
 * format), the primitive word (a triangle list), the control word for
 * pixel coordinates (no vertex program) and the vertices: x, y, z, colour
 * 0xAABBGGRR and, when textured, u, v. Each draw is one segment.
 *
 * Textures are twiddled (Morton order, y in the low bit, the rest of the
 * longer side on top, as nano7_mbxr.c twiddle()), in power-of-two sizes,
 * in GPU memory that this process maps write-combined: they are written
 * in the GPU's order, 8 x 8 texels at a time, so the writes are sequential.
 */
#include "n7gl.h"

static int g_fd = -1;
#define MAX_WORDS 60000
#define MAX_SEGS 4000
static uint32_t g_words[MAX_WORDS], g_segs[MAX_SEGS];
static uint32_t g_nw, g_ns, g_draws;
/* each draw's vertices: first word, how many, words apart (for frames
 * drawn in strips, n7_scene_run_big) */
static uint32_t g_vpos[MAX_SEGS], g_vn[MAX_SEGS], g_vst[MAX_SEGS];
static int g_overflow;
static uint32_t g_fail0;	/* the kernel's failed frames when this process started */

static int gpu_info(struct nano7_mbx_info *i)
{
	memset(i, 0, sizeof(*i));
	return ioctl(g_fd, NANO7_MBX_INFO, i);
}

int n7_gpu_open(void)
{
	struct nano7_mbx_bo b = { 4096, 0, 0, 0, 0 };
	struct nano7_mbx_info i;

	if (g_fd >= 0)
		return 0;
	g_fd = open("/dev/mbx", O_RDWR);
	if (g_fd < 0) {
		n7_log(LOG_WARN, "no /dev/mbx");
		return -1;
	}
	/* the second interface must be there (an older linux.bin has none) */
	if (ioctl(g_fd, NANO7_MBX_BO_NEW, &b) != 0) {
		n7_log(LOG_WARN, "this /dev/mbx has no buffer objects (an older linux.bin)");
		goto no;
	}
	ioctl(g_fd, NANO7_MBX_BO_FREE, &b.handle);
	if (gpu_info(&i) != 0) {
		n7_log(LOG_WARN, "the GPU does not say how it is");
		goto no;
	}
	if (i.scenes_fail >= N7_GIVE_UP) {
		n7_log(LOG_WARN, "the GPU failed %u frames since the iPod started (%u drawn, last error %d)",
		       i.scenes_fail, i.scenes_ok, (int)i.last_err);
		goto no;
	}
	g_fail0 = i.scenes_fail;
	return 0;
no:
	close(g_fd);
	g_fd = -1;
	return -1;
}

/* GPU memory this process holds (textures, frames), for the log */
uint32_t n7_gpu_bytes;

int n7_gtex_alloc(struct n7_gtex *t, int lw, int lh, int bpp)
{
	struct nano7_mbx_bo b;
	uint32_t bytes = (uint32_t)bpp << (lw + lh);
	void *p;

	if (t->bo && t->lw == lw && t->lh == lh && t->bytes == bytes)
		return 0;
	n7_gtex_free(t);
	memset(&b, 0, sizeof(b));
	b.size = bytes < 4096 ? 4096 : bytes;
	if (ioctl(g_fd, NANO7_MBX_BO_NEW, &b) != 0) {
		n7_log(LOG_WARN, "no GPU memory for a %dx%d texture", 1 << lw, 1 << lh);
		return -1;
	}
	p = mmap(NULL, b.size, PROT_READ | PROT_WRITE, MAP_SHARED, g_fd, (off_t)b.mmap_off);
	if (p == MAP_FAILED) {
		ioctl(g_fd, NANO7_MBX_BO_FREE, &b.handle);
		return -1;
	}
	t->bo = b.handle;
	t->va = b.gpu_va;
	t->bytes = b.size;
	t->map = p;
	n7_gpu_bytes += b.size;
	t->lw = lw;
	t->lh = lh;
	t->fmt = bpp == 4 ? 0x19 : 0x05;
	return 0;
}

/* the same in the GPU's 16-bit ARGB4444 (layer format 0x09: GL's 4_4_4_4
 * textures in half the memory of ARGB8888; a game's are large) */
int n7_gtex_alloc4444(struct n7_gtex *t, int lw, int lh)
{
	if (t->bo && t->fmt == 0x09 && t->lw == lw && t->lh == lh)
		return 0;
	n7_gtex_free(t);
	if (n7_gtex_alloc(t, lw, lh, 2))
		return -1;
	t->fmt = 0x09;
	return 0;
}

/* 0xAARRGGBB, or GL's R G B A nibbles, as A R G B nibbles */
static inline uint16_t to4444(uint32_t p)
{
	return (uint16_t)((p >> 16 & 0xf000u) | (p >> 12 & 0x0f00u) | (p >> 8 & 0x00f0u) | (p >> 4 & 0x000fu));
}
static inline uint16_t gl4444(uint16_t s)
{
	return (uint16_t)(s >> 4 | (s & 0xfu) << 12);
}

int n7_bo_alloc(struct n7_gtex *t, uint32_t bytes)
{
	struct nano7_mbx_bo b;
	void *p;

	n7_gtex_free(t);
	memset(&b, 0, sizeof(b));
	b.size = (bytes + 4095) & ~4095u;
	if (ioctl(g_fd, NANO7_MBX_BO_NEW, &b) != 0)
		return -1;
	p = mmap(NULL, b.size, PROT_READ | PROT_WRITE, MAP_SHARED, g_fd, (off_t)b.mmap_off);
	if (p == MAP_FAILED) {
		ioctl(g_fd, NANO7_MBX_BO_FREE, &b.handle);
		return -1;
	}
	t->bo = b.handle;
	t->va = b.gpu_va;
	t->bytes = b.size;
	t->map = p;
	n7_gpu_bytes += b.size;
	return 0;
}

void n7_gtex_free(struct n7_gtex *t)
{
	if (t->bo) {
		munmap(t->map, t->bytes);
		ioctl(g_fd, NANO7_MBX_BO_FREE, &t->bo);
		n7_gpu_bytes -= t->bytes;
	}
	memset(t, 0, sizeof(*t));
}

/* ---- twiddling ---- */
static uint8_t g_dxy[64][2];	/* texel k of an 8 x 8 block: x, y */
static int g_dxy_ready;

static void dxy_init(void)
{
	int k, b;

	for (k = 0; k < 64; k++) {
		int x = 0, y = 0;

		for (b = 0; b < 3; b++) {
			y |= ((k >> (2 * b)) & 1) << b;
			x |= ((k >> (2 * b + 1)) & 1) << b;
		}
		g_dxy[k][0] = (uint8_t)x;
		g_dxy[k][1] = (uint8_t)y;
	}
	g_dxy_ready = 1;
}

/* A block wholly inside the picture (nearly all of them), 2 x 2 texels at
 * a time: in the GPU's order texels 4q to 4q+3 of a block are (x, y),
 * (x, y+1), (x+1, y), (x+1, y+1) of the quad that starts at g_dxy[4q], so
 * one lookup and two row pointers serve four texels. Each frame of every
 * window goes through here in SurfaceFlinger (4.x); the texel by texel
 * loop below stays for the blocks at the picture's edge. */
#define QUADS(T, CONV) do {								\
	for (q = 0; q < 16; q++) {							\
		const uint8_t *r0 = b0 + g_dxy[4 * q][1] * sbytes, *r1 = r0 + sbytes;	\
		const T *a = (const T *)r0 + g_dxy[4 * q][0], *c = (const T *)r1 + g_dxy[4 * q][0]; \
		d[4 * q] = CONV(a[0]);							\
		d[4 * q + 1] = CONV(c[0]);						\
		d[4 * q + 2] = CONV(a[1]);						\
		d[4 * q + 3] = CONV(c[1]);						\
	}										\
} while (0)
#define SAME(p) (p)
#define RGBA_ARGB(p) (((p) & 0xff00ff00u) | (((p) & 0xffu) << 16) | (((p) >> 16) & 0xffu))
#define RGBX_ARGB(p) (0xff000000u | (((p) & 0xffu) << 16) | ((p) & 0xff00u) | (((p) >> 16) & 0xffu))
#define RGBX_565(p) ((uint16_t)(((p) & 0xf8u) << 8 | ((p) & 0xfc00u) >> 5 | ((p) & 0xf80000u) >> 19))
#define GL4444(p) ((uint16_t)((p) >> 4 | ((p) & 0xfu) << 12))

/* the fast path: 1 if this block was done */
static int twiddle_quads(struct n7_gtex *t, const uint8_t *b0, int sbytes, int hal, int B)
{
	int q;

	if (t->fmt == 0x05) {
		uint16_t *d = (uint16_t *)t->map + (B << 6);

		if (hal == HAL_PIXEL_FORMAT_RGB_565)
			QUADS(uint16_t, SAME);
		else if (hal == HAL_PIXEL_FORMAT_RGBX_8888 || hal == HAL_PIXEL_FORMAT_RGBA_8888)
			QUADS(uint32_t, RGBX_565);
		else
			return 0;
		return 1;
	}
	if (t->fmt == 0x09) {
		uint16_t *d = (uint16_t *)t->map + (B << 6);

		if (hal != HAL_PIXEL_FORMAT_RGBA_4444)
			return 0;
		QUADS(uint16_t, GL4444);
		return 1;
	}
	if (t->fmt == 0x19) {
		uint32_t *d = (uint32_t *)t->map + (B << 6);

		if (hal == HAL_PIXEL_FORMAT_RGBA_8888)
			QUADS(uint32_t, RGBA_ARGB);
		else if (hal == HAL_PIXEL_FORMAT_RGBX_8888)
			QUADS(uint32_t, RGBX_ARGB);
		else if (hal == HAL_PIXEL_FORMAT_BGRA_8888)
			QUADS(uint32_t, SAME);
		else
			return 0;
		return 1;
	}
	return 0;
}

/* one source pixel as the texture's format: ARGB8888 or RGB565 */
static inline uint32_t px32(const uint8_t *row, int x, int hal)
{
	uint32_t p;
	uint16_t s;

	switch (hal) {
	case HAL_PIXEL_FORMAT_RGBA_8888:
		p = ((const uint32_t *)row)[x];
		return (p & 0xff00ff00u) | ((p & 0xffu) << 16) | ((p >> 16) & 0xffu);
	case HAL_PIXEL_FORMAT_RGBX_8888:
		p = ((const uint32_t *)row)[x];
		return 0xff000000u | ((p & 0xffu) << 16) | (p & 0xff00u) | ((p >> 16) & 0xffu);
	case HAL_PIXEL_FORMAT_BGRA_8888:
		return ((const uint32_t *)row)[x];
	case HAL_PIXEL_FORMAT_RGB_888:
		row += 3 * x;
		return 0xff000000u | (uint32_t)row[0] << 16 | (uint32_t)row[1] << 8 | row[2];
	case HAL_PIXEL_FORMAT_RGBA_4444:	/* R G B A nibbles, R on top (GL's 4_4_4_4) */
		s = ((const uint16_t *)row)[x];
		return (uint32_t)((s & 0xf) * 17) << 24 | (uint32_t)((s >> 12) * 17) << 16 |
		       (uint32_t)(((s >> 8) & 0xf) * 17) << 8 | (uint32_t)(((s >> 4) & 0xf) * 17);
	case HAL_PIXEL_FORMAT_RGBA_5551:	/* GL's 5_5_5_1 */
		s = ((const uint16_t *)row)[x];
		return ((s & 1) ? 0xff000000u : 0) | (uint32_t)(((s >> 11) * 527 + 23) >> 6) << 16 |
		       (uint32_t)((((s >> 6) & 0x1f) * 527 + 23) >> 6) << 8 | (((s >> 1) & 0x1f) * 527 + 23) >> 6;
	case 0x101:	/* GL_LUMINANCE */
		return 0xff000000u | (uint32_t)row[x] * 0x010101u;
	case 0x102:	/* GL_ALPHA */
		return (uint32_t)row[x] << 24;
	case 0x103:	/* GL_LUMINANCE_ALPHA */
		return (uint32_t)row[2 * x + 1] << 24 | (uint32_t)row[2 * x] * 0x010101u;
	}
	return 0xffff00ffu;	/* an unknown format shows magenta */
}

uint32_t n7_px32(const uint8_t *row, int x, int hal)
{
	return px32(row, x, hal);
}

static int src_bpp(int hal)
{
	switch (hal) {
	case HAL_PIXEL_FORMAT_RGB_888: return 3;
	case HAL_PIXEL_FORMAT_RGB_565: case HAL_PIXEL_FORMAT_RGBA_4444:
	case HAL_PIXEL_FORMAT_RGBA_5551: case 0x103: return 2;
	case 0x101: case 0x102: return 1;
	}
	return 4;
}

int n7_src_bpp(int hal)
{
	return src_bpp(hal);
}

void n7_twiddle(struct n7_gtex *t, const void *src, int w, int h, int sbytes, int hal)
{
	int lw = t->lw, lh = t->lh, m = lw < lh ? lw : lh, nb = 1 << (lw + lh - 6), B, k;
	const uint8_t *s = src, *rows[8];
	int xs[8];

	if (!g_dxy_ready)
		dxy_init();
	for (B = 0; B < nb; B++) {
		int bx = 0, by = 0, b, x0, y0;

		/* block coordinates: the block index twiddled the same way */
		for (b = 0; b < m - 3; b++) {
			by |= ((B >> (2 * b)) & 1) << b;
			bx |= ((B >> (2 * b + 1)) & 1) << b;
		}
		if (lw > lh)
			bx |= (B >> (2 * (m - 3))) << (m - 3);
		else if (lh > lw)
			by |= (B >> (2 * (m - 3))) << (m - 3);
		x0 = bx * 8;
		y0 = by * 8;
		/* past the picture and the row and column next to it: never sampled
		 * (texture coordinates stay inside the picture; filtering at its
		 * edge reads one texel further) */
		if (x0 > w || y0 > h)
			continue;
		if (x0 + 8 <= w && y0 + 8 <= h &&
		    twiddle_quads(t, s + (size_t)y0 * sbytes + (size_t)x0 * src_bpp(hal), sbytes, hal, B))
			continue;
		/* the block's 8 rows and columns, clamped to the picture's edge
		 * (clamped filtering then sees the edge, not black) */
		for (k = 0; k < 8; k++) {
			int y = y0 + k < h ? y0 + k : h - 1, x = x0 + k < w ? x0 + k : w - 1;

			rows[k] = s + y * sbytes;
			xs[k] = x;
		}
		if (t->fmt == 0x09) {
			uint16_t *d = (uint16_t *)t->map + (B << 6);

			if (hal == HAL_PIXEL_FORMAT_RGBA_4444) {
				for (k = 0; k < 64; k++)
					d[k] = gl4444(((const uint16_t *)rows[g_dxy[k][1]])[xs[g_dxy[k][0]]]);
			} else {
				for (k = 0; k < 64; k++)
					d[k] = to4444(px32(rows[g_dxy[k][1]], xs[g_dxy[k][0]], hal));
			}
			continue;
		}
		if (t->fmt == 0x05) {
			uint16_t *d = (uint16_t *)t->map + (B << 6);
			uint32_t p;

			if (hal == HAL_PIXEL_FORMAT_RGB_565) {
				for (k = 0; k < 64; k++)
					d[k] = ((const uint16_t *)rows[g_dxy[k][1]])[xs[g_dxy[k][0]]];
			} else if (hal == HAL_PIXEL_FORMAT_RGBX_8888 || hal == HAL_PIXEL_FORMAT_RGBA_8888) {
				/* R G B X bytes (0xXXBBGGRR) -> RRRRRGGGGGGBBBBB */
				for (k = 0; k < 64; k++) {
					p = ((const uint32_t *)rows[g_dxy[k][1]])[xs[g_dxy[k][0]]];
					d[k] = (uint16_t)((p & 0xf8u) << 8 | (p & 0xfc00u) >> 5 | (p & 0xf80000u) >> 19);
				}
			} else {
				for (k = 0; k < 64; k++) {
					p = px32(rows[g_dxy[k][1]], xs[g_dxy[k][0]], hal);	/* 0xAARRGGBB */
					d[k] = (uint16_t)((p >> 8 & 0xf800u) | (p >> 5 & 0x07e0u) | (p >> 3 & 0x001fu));
				}
			}
			continue;
		}
		{
			uint32_t *d = (uint32_t *)t->map + (B << 6), p;

			switch (hal) {
			case HAL_PIXEL_FORMAT_RGBA_8888:
				for (k = 0; k < 64; k++) {
					p = ((const uint32_t *)rows[g_dxy[k][1]])[xs[g_dxy[k][0]]];
					d[k] = (p & 0xff00ff00u) | ((p & 0xffu) << 16) | ((p >> 16) & 0xffu);
				}
				break;
			case HAL_PIXEL_FORMAT_RGBX_8888:
				for (k = 0; k < 64; k++) {
					p = ((const uint32_t *)rows[g_dxy[k][1]])[xs[g_dxy[k][0]]];
					d[k] = 0xff000000u | ((p & 0xffu) << 16) | (p & 0xff00u) | ((p >> 16) & 0xffu);
				}
				break;
			case HAL_PIXEL_FORMAT_BGRA_8888:
				for (k = 0; k < 64; k++)
					d[k] = ((const uint32_t *)rows[g_dxy[k][1]])[xs[g_dxy[k][0]]];
				break;
			default:
				for (k = 0; k < 64; k++)
					d[k] = px32(rows[g_dxy[k][1]], xs[g_dxy[k][0]], hal);
			}
		}
	}
}

/* a part of the picture (x0, y0, w x h of src) into an existing texture,
 * texel by texel (glTexSubImage2D: small and rare) */
void n7_twiddle_sub(struct n7_gtex *t, const void *src, int x0, int y0, int w, int h, int sbytes, int hal)
{
	int lw = t->lw, lh = t->lh, m = lw < lh ? lw : lh, x, y, b;

	for (y = 0; y < h; y++) {
		const uint8_t *row = (const uint8_t *)src + y * sbytes;

		for (x = 0; x < w; x++) {
			unsigned X = (unsigned)(x0 + x), Y = (unsigned)(y0 + y), i = 0;

			if (X >= (1u << lw) || Y >= (1u << lh))
				continue;
			for (b = 0; b < m; b++)
				i |= ((Y >> b) & 1u) << (2 * b) | ((X >> b) & 1u) << (2 * b + 1);
			if (lw > m)
				i |= (X >> m) << (2 * m);
			else if (lh > m)
				i |= (Y >> m) << (2 * m);
			if (t->fmt == 0x09) {
				((uint16_t *)t->map)[i] = hal == HAL_PIXEL_FORMAT_RGBA_4444 ? gl4444(((const uint16_t *)row)[x])
										   : to4444(px32(row, x, hal));
			} else if (t->fmt == 0x05 && hal == HAL_PIXEL_FORMAT_RGB_565) {
				((uint16_t *)t->map)[i] = ((const uint16_t *)row)[x];
			} else if (t->fmt == 0x05) {
				uint32_t p = px32(row, x, hal);

				((uint16_t *)t->map)[i] = (uint16_t)((p >> 8 & 0xf800u) | (p >> 5 & 0x07e0u) | (p >> 3 & 0x001fu));
			} else
				((uint32_t *)t->map)[i] = px32(row, x, hal);
		}
	}
}

/* ---- the scene ---- */
/* the iPod GL driver's first draw of a frame, as captured (mbxtest.c) */
static const uint32_t first_draw[] = {
	0x10000073u, 0x22200e00u, 0xe0000000u, 0x2003801au, 0x00000503u, 0x00000000u,
	0x70020000u, 0xb00b0800u,
	0xc0000000u, 0, 0, 0, 0xc0000000u, 0x3f800000u, 0, 0, 0xbf800000u, 0, 0, 0,
};

void n7_scene_reset(void)
{
	memcpy(g_words, first_draw, sizeof(first_draw));
	g_nw = sizeof(first_draw) / 4;
	g_segs[0] = g_nw;
	g_ns = 1;
	g_draws = 0;
	g_overflow = 0;
}

int n7_scene_draws(void)
{
	return (int)g_draws;
}

/* GL blend factor -> the TSP's (0 zero, 1 one, 2 other colour, 3 1 - other
 * colour, 4 src alpha, 5 1 - src alpha, 6 dst alpha, 7 1 - dst alpha) */
static uint32_t bf(int f, int is_src)
{
	switch (f) {
	case GL_ZERO: return 0;
	case GL_ONE: return 1;
	case GL_SRC_ALPHA: return 4;
	case GL_ONE_MINUS_SRC_ALPHA: return 5;
	case GL_DST_ALPHA: return 6;
	case GL_ONE_MINUS_DST_ALPHA: return 7;
	case GL_DST_COLOR: return is_src ? 2 : 1;
	case GL_ONE_MINUS_DST_COLOR: return is_src ? 3 : 0;
	case GL_SRC_COLOR: return is_src ? 1 : 2;
	case GL_ONE_MINUS_SRC_COLOR: return is_src ? 0 : 3;
	}
	return 1;
}

/* ISP/TSP word: blend factors (31:29 source, 28:26 destination), bit 13
 * with GL_BLEND, depth test off (compare "always", no depth write: bit 7),
 * bit 17 textured, flat shading (bit 22 clear), and the driver's constant
 * bits 25 and 21 */
uint32_t n7_isp(int blend, int sf, int df, int textured)
{
	/* in app mode colours are interpolated across a triangle (bit 22,
	 * Gouraud: games' vertex colours); SurfaceFlinger's are one colour a
	 * window, as before */
	uint32_t w = 0x02200000u | (n7_gpu_mode == 2 ? 0x00400000u : 0u) | (7u << 9) | 0x80u;

	if (blend)
		w |= bf(sf, 1) << 29 | bf(df, 0) << 26 | 0x2000u;
	else
		w |= 1u << 29;
	if (textured)
		w |= 1u << 17;
	return w;
}

static inline uint32_t fbits(float v)
{
	union { float f; uint32_t u; } x = { v };
	return x.u;
}

static inline void put(uint32_t w)
{
	if (g_nw < MAX_WORDS)
		g_words[g_nw++] = w;
	else
		g_overflow = 1;
}

#define TRIS_PER_DRAW 32

void n7_scene_tris(const struct n7_draw *d, const struct n7_vtx *v, int ntri)
{
	while (ntri > 0) {
		int n = ntri > TRIS_PER_DRAW ? TRIS_PER_DRAW : ntri, i;
		uint32_t start = g_nw;

		if (g_nw + 12 + n * 18 > MAX_WORDS || g_ns + 1 >= MAX_SEGS) {
			g_overflow = 1;
			return;
		}
		if (d->tex) {
			const struct n7_gtex *t = d->tex;

			put(0x10000077u);	/* state blocks 0, 1, 2 (texture layer 0), 4, 5, 6 */
			put(d->isp);
			put(0xe0000000u);
			put((uint32_t)(t->lw - 3) << 24 | (uint32_t)(t->lh - 3) << 20 | (uint32_t)t->fmt << 12 | 0x600u |
			    (d->clamp_s ? 1u << 31 : 0) | (d->clamp_t ? 1u << 29 : 0));
			put((d->linear ? 0x92000000u : 0x12000000u) | ((t->va >> 7) & 0xffffffu));
			put(0x86084610u);	/* texture x vertex colour (GL_MODULATE) */
			put(0x2003801au);	/* tile region: 30 x 27 tiles */
			put(0x00002503u);	/* position (3), colour (1), uv (2) */
		} else {
			put(0x10000073u);	/* state blocks 0, 1, 4, 5, 6 */
			put(d->isp);
			put(0xe0000000u);
			put(0x2003801au);
			put(0x00000503u);	/* position (3), colour (1) */
		}
		put(0x00000000u);
		put(0x70000000u);		/* triangle list */
		put(0xb00b0800u);		/* pixel coordinates, no vertex program */
		g_vpos[g_ns] = g_nw;
		g_vn[g_ns] = (uint32_t)(3 * n);
		g_vst[g_ns] = d->tex ? 6u : 4u;
		for (i = 0; i < 3 * n; i++) {
			put(fbits(v[i].x));
			put(fbits(v[i].y));
			put(0x3f800000u);	/* z = 1 */
			put(v[i].abgr);
			if (d->tex) {
				put(fbits(v[i].u));
				put(fbits(v[i].v));
			}
		}
		g_segs[g_ns++] = g_nw - start;
		g_draws++;
		v += 3 * n;
		ntri -= n;
	}
}

static int run_once(uint32_t target, uint32_t offset, uint32_t stride, uint32_t fmt, int w, int h)
{
	struct nano7_mbx_scene2 sc;
	struct nano7_mbx_info i;
	static uint32_t in_row;
	int r;

	memset(&sc, 0, sizeof(sc));
	sc.nwords = g_nw;
	sc.nsegs = g_ns;
	sc.words = (uintptr_t)g_words;
	sc.segs = (uintptr_t)g_segs;
	sc.target = target;
	sc.offset = offset;
	sc.stride = stride;
	sc.fmt = fmt;
	sc.width = (uint32_t)w;
	sc.height = (uint32_t)h;
	r = ioctl(g_fd, NANO7_MBX_SCENE2, &sc);
	if (r != 0) {
		static int said;

		in_row++;
		if (said++ < 5)
			n7_log(LOG_ERROR, "the GPU did not draw a frame (%d)", r);
		/* the GPU itself failed (the kernel counted it) N7_GIVE_UP frames
		 * in a row: end SurfaceFlinger; init starts it again (and Android
		 * with it) and the new one sees the count and draws with software
		 * GL until the iPod restarts. Only the kernel's count decides, so
		 * this cannot repeat. */
		if (in_row >= N7_GIVE_UP && gpu_info(&i) == 0 && i.scenes_fail - g_fail0 >= N7_GIVE_UP) {
			n7_log(LOG_ERROR, "the GPU failed %u frames in a row (last error %d): SurfaceFlinger "
			       "starts again with software GL", in_row, (int)i.last_err);
			_exit(1);
		}
	} else {
		in_row = 0;
	}
	return r;
}

int n7_scene_run(uint32_t target, uint32_t offset, uint32_t stride, uint32_t fmt, int w, int h)
{
	int r;

	if (!g_draws) {
		/* nothing drawn (only the driver's first draw): the screen keeps
		 * its last frame */
		n7_scene_reset();
		return 0;
	}
	if (g_overflow)
		n7_log(LOG_WARN, "scene too big: some draws left out");
	r = run_once(target, offset, stride, fmt, w, h);
	n7_scene_reset();
	return r;
}

/* every vertex moved by (dx, dy) pixels */
static void shift(float dx, float dy)
{
	uint32_t s, k;

	for (s = 1; s < g_ns; s++)
		for (k = 0; k < g_vn[s]; k++) {
			uint32_t *p = &g_words[g_vpos[s] + k * g_vst[s]];
			union { uint32_t u; float f; } x = { p[0] }, y = { p[1] };

			x.f += dx;
			y.f += dy;
			p[0] = x.u;
			p[1] = y.u;
		}
}

/* a frame larger than the GPU's targets here (the screen's 240 x 432 tile
 * grid, as the iPod's own driver sets it): drawn in strips of at most that,
 * the same scene with its vertices moved, each into its place in the frame
 * (strips start 192 pixels apart: whole 128-byte steps in either format, as
 * the kernel asks). An app's window is larger when Android scales an old app
 * up (Angry Birds' port: 576 x 320). */
int n7_scene_run_big(uint32_t target, uint32_t stride, uint32_t fmt, int w, int h)
{
	int x, y, r = 0, bpp = fmt == 0xe ? 4 : 2;
	float sx = 0, sy = 0;

	if (w <= 240 && h <= 432)
		return n7_scene_run(target, 0, stride, fmt, w, h);
	if (!g_draws) {
		n7_scene_reset();
		return 0;
	}
	for (y = 0; y < h; y += 384) {
		int sh = h - y < 432 ? h - y : 432;

		for (x = 0; x < w; x += 192) {
			int sw = w - x < 240 ? w - x : 240;

			shift(sx - (float)x, sy - (float)y);
			sx = (float)x;
			sy = (float)y;
			if (run_once(target, (uint32_t)(y * (int)stride + x * bpp), stride, fmt, sw, sh))
				r = -1;
			if (x + sw >= w)
				break;
		}
		if (y + sh >= h)
			break;
	}
	n7_scene_reset();
	return r;
}
