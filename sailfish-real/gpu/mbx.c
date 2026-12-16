// SPDX-License-Identifier: MIT
/*
 * sfgl's GPU side: /dev/mbx, GPU memory, twiddled textures and the scene's
 * words (as android/gpu/mbxs.c, n7gl's, which runs on the iPod's GPU; here
 * with depth, a texture combiner word and a colour mask per draw).
 *
 * Words: per draw a header with its state blocks (ISP/TSP word, alpha test,
 * texture layer 0 when textured, tile region, vertex format, one more
 * word), the primitive word (a triangle list), the control word for pixel
 * coordinates (no vertex program) and the vertices: x, y, z (depth 0..1),
 * colour 0xAABBGGRR and, when textured, u, v. Each draw is one segment.
 * Field meanings: NanoEmu's nano7_mbxr.c (from the iPod's own GL driver).
 */
#include "sfgl.h"

/* the GPU's calls: a host test (tests/sfgl_host_test.c) swaps in a fake /dev/mbx */
#ifdef MBX_OPEN
int MBX_OPEN(const char *path, int flags, ...);
int MBX_IOCTL(int fd, unsigned long req, ...);
void *MBX_MMAP(void *addr, size_t len, int prot, int flags, int fd, off_t off);
int MBX_MUNMAP(void *addr, size_t len);
#else
#define MBX_OPEN open
#define MBX_IOCTL ioctl
#define MBX_MMAP mmap
#define MBX_MUNMAP munmap
#endif

static int g_fd = -1;
static uint32_t g_fail0;
int sf_gpu_failed;

#define MAX_WORDS 60000
#define MAX_SEGS 4000
/* two scenes: the window's, and an FBO's built while the window's waits */
struct scene {
	uint32_t words[MAX_WORDS], segs[MAX_SEGS];
	uint32_t nw, ns, draws;
	int overflow;
	float scale;		/* positions times this: an FBO drawn smaller (sf_scene_scale) */
};
static struct scene g_sc[2];
static int g_cur, g_saved = -1;
#define g_words (g_sc[g_cur].words)
#define g_segs (g_sc[g_cur].segs)
#define g_nw (g_sc[g_cur].nw)
#define g_ns (g_sc[g_cur].ns)
#define g_draws (g_sc[g_cur].draws)
#define g_overflow (g_sc[g_cur].overflow)
#define g_scale (g_sc[g_cur].scale)

/* GPU memory freed while a scene not yet drawn may read it: freed after */
#define MAX_LATER 64
static struct sf_gmem g_later[MAX_LATER];
static int g_nlater;

static int scene_pending(void)
{
	return g_sc[0].draws || g_sc[1].draws;
}

void sf_log(const char *fmt, ...)
{
	char b[300];
	va_list ap;
	int fd;

	va_start(ap, fmt);
	vsnprintf(b, sizeof(b), fmt, ap);
	va_end(ap);
#ifdef SF_ANDROID
	__android_log_print(4 /* INFO */, "sfgl", "%s", b);
	fd = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);
	if (fd >= 0) {
		char k[320];
		int n = snprintf(k, sizeof(k), "sfgl: %s\n", b);

		if (write(fd, k, n < (int)sizeof(k) ? (size_t)n : sizeof(k) - 1) < 0)
			n = 0;
		close(fd);
	}
#else
	fprintf(stderr, "sfgl: %s\n", b);
	fd = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);
	if (fd >= 0) {
		dprintf(fd, "sfgl: %s\n", b);
		close(fd);
	}
#endif
}

static int gpu_info(struct nano7_mbx_info *i)
{
	memset(i, 0, sizeof(*i));
	return MBX_IOCTL(g_fd, NANO7_MBX_INFO, i);
}

int sf_gpu_open(void)
{
	struct nano7_mbx_bo b = { 4096, 0, 0, 0, 0 };
	struct nano7_mbx_info i;

	if (g_fd >= 0)
		return 0;
	g_fd = MBX_OPEN("/dev/mbx", O_RDWR | O_CLOEXEC);
	if (g_fd < 0) {
		sf_log("no /dev/mbx");
		return -1;
	}
	if (MBX_IOCTL(g_fd, NANO7_MBX_BO_NEW, &b) != 0) {
		sf_log("this /dev/mbx has no buffer objects (an older linux.bin)");
		goto no;
	}
	MBX_IOCTL(g_fd, NANO7_MBX_BO_FREE, &b.handle);
	if (gpu_info(&i) != 0) {
		sf_log("the GPU does not say how it is");
		goto no;
	}
	if (i.scenes_fail >= SF_GIVE_UP) {
		sf_log("the GPU failed %u frames since the iPod started (%u drawn)", i.scenes_fail, i.scenes_ok);
		goto no;
	}
	g_fail0 = i.scenes_fail;
	return 0;
no:
	close(g_fd);
	g_fd = -1;
	return -1;
}

int sf_gmem_alloc(struct sf_gmem *g, uint32_t bytes)
{
	struct nano7_mbx_bo b;
	void *p;

	memset(&b, 0, sizeof(b));
	b.size = (bytes + 4095u) & ~4095u;
	if (MBX_IOCTL(g_fd, NANO7_MBX_BO_NEW, &b) != 0) {
		sf_log("no GPU memory for %u bytes", bytes);
		return -1;
	}
	p = MBX_MMAP(NULL, b.size, PROT_READ | PROT_WRITE, MAP_SHARED, g_fd, (off_t)b.mmap_off);
	if (p == MAP_FAILED) {
		MBX_IOCTL(g_fd, NANO7_MBX_BO_FREE, &b.handle);
		return -1;
	}
	g->bo = b.handle;
	g->va = b.gpu_va;
	g->bytes = b.size;
	g->map = p;
	return 0;
}

static void gmem_release(struct sf_gmem *g)
{
	MBX_MUNMAP(g->map, g->bytes);
	MBX_IOCTL(g_fd, NANO7_MBX_BO_FREE, &g->bo);
}

void sf_gmem_free(struct sf_gmem *g)
{
	if (g->bo) {
		if (scene_pending() && g_nlater < MAX_LATER)
			g_later[g_nlater++] = *g;
		else
			gmem_release(g);
	}
	memset(g, 0, sizeof(*g));
}

static void free_later(void)
{
	int i;

	if (scene_pending())
		return;
	for (i = 0; i < g_nlater; i++)
		gmem_release(&g_later[i]);
	g_nlater = 0;
}

/* an FBO's scene begins while the window's is kept (and back) */
void sf_scene_save(void)
{
	if (g_saved >= 0)
		return;
	g_saved = g_cur;
	g_cur = 1 - g_cur;
	sf_scene_begin();
}

void sf_scene_restore(void)
{
	if (g_saved < 0)
		return;
	g_draws = 0;		/* the FBO scene was sent (or is dropped) */
	g_cur = g_saved;
	g_saved = -1;
	free_later();
}

int sf_gtex_alloc(struct sf_gtex *t, int w, int h, int bpp)
{
	int lw, lh;

	for (lw = 3; (1 << lw) < w; lw++)
		;
	for (lh = 3; (1 << lh) < h; lh++)
		;
	if (t->m.bo && t->lw == lw && t->lh == lh && t->fmt == (bpp == 4 ? 0x19 : 0x05))
		return 0;
	sf_gtex_free(t);
	if (sf_gmem_alloc(&t->m, (uint32_t)bpp << (lw + lh)))
		return -1;
	t->lw = lw;
	t->lh = lh;
	t->fmt = bpp == 4 ? 0x19 : 0x05;
	return 0;
}

void sf_gtex_free(struct sf_gtex *t)
{
	sf_gmem_free(&t->m);
	memset(t, 0, sizeof(*t));
}

/* ---- pixels ---- */
int sf_px_bytes(int px)
{
	switch (px) {
	case SF_PX_RGB8: return 3;
	case SF_PX_A8: case SF_PX_L8: case SF_PX_AW8: return 1;
	case SF_PX_LA8: case SF_PX_RGB565: case SF_PX_RGBA4444: case SF_PX_RGBA5551: return 2;
	}
	return 4;
}

uint32_t sf_px_argb(const uint8_t *row, int x, int px)
{
	uint16_t s;
	const uint8_t *p;

	switch (px) {
	case SF_PX_RGBA8:
		p = row + 4 * x;
		return (uint32_t)p[3] << 24 | (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2];
	case SF_PX_BGRA8:
		p = row + 4 * x;
		return (uint32_t)p[3] << 24 | (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | p[0];
	case SF_PX_ARGB8_LE:
		return ((const uint32_t *)row)[x];
	case SF_PX_RGB8:
		p = row + 3 * x;
		return 0xff000000u | (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2];
	case SF_PX_A8:
		return (uint32_t)row[x] << 24;
	case SF_PX_AW8:
		return (uint32_t)row[x] * 0x01010101u;
	case SF_PX_L8:
		return 0xff000000u | (uint32_t)row[x] * 0x010101u;
	case SF_PX_LA8:
		return (uint32_t)row[2 * x + 1] << 24 | (uint32_t)row[2 * x] * 0x010101u;
	case SF_PX_RGB565:
		s = ((const uint16_t *)row)[x];
		return 0xff000000u | (uint32_t)(((s >> 11) * 527 + 23) >> 6) << 16 |
		       (uint32_t)((((s >> 5) & 0x3f) * 259 + 33) >> 6) << 8 | ((s & 0x1f) * 527 + 23) >> 6;
	case SF_PX_RGBA4444:
		s = ((const uint16_t *)row)[x];
		return (uint32_t)((s & 0xf) * 17) << 24 | (uint32_t)((s >> 12) * 17) << 16 |
		       (uint32_t)(((s >> 8) & 0xf) * 17) << 8 | (uint32_t)(((s >> 4) & 0xf) * 17);
	case SF_PX_RGBA5551:
		s = ((const uint16_t *)row)[x];
		return ((s & 1) ? 0xff000000u : 0) | (uint32_t)(((s >> 11) * 527 + 23) >> 6) << 16 |
		       (uint32_t)((((s >> 6) & 0x1f) * 527 + 23) >> 6) << 8 | (((s >> 1) & 0x1f) * 527 + 23) >> 6;
	}
	return 0xffff00ffu;
}

void sf_px_store(uint8_t *row, int x, int px, uint32_t c)
{
	uint8_t a = (uint8_t)(c >> 24), r = (uint8_t)(c >> 16), g = (uint8_t)(c >> 8), b = (uint8_t)c;
	uint8_t *p;

	switch (px) {
	case SF_PX_RGBA8:
		p = row + 4 * x;
		p[0] = r; p[1] = g; p[2] = b; p[3] = a;
		return;
	case SF_PX_BGRA8:
		p = row + 4 * x;
		p[0] = b; p[1] = g; p[2] = r; p[3] = a;
		return;
	case SF_PX_ARGB8_LE:
		((uint32_t *)row)[x] = c;
		return;
	case SF_PX_RGB8:
		p = row + 3 * x;
		p[0] = r; p[1] = g; p[2] = b;
		return;
	case SF_PX_A8: case SF_PX_AW8:
		row[x] = a;
		return;
	case SF_PX_L8:
		row[x] = r;
		return;
	case SF_PX_LA8:
		row[2 * x] = r;
		row[2 * x + 1] = a;
		return;
	case SF_PX_RGB565:
		((uint16_t *)row)[x] = (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | b >> 3);
		return;
	case SF_PX_RGBA4444:
		((uint16_t *)row)[x] = (uint16_t)((r >> 4) << 12 | (g >> 4) << 8 | (b >> 4) << 4 | a >> 4);
		return;
	case SF_PX_RGBA5551:
		((uint16_t *)row)[x] = (uint16_t)((r >> 3) << 11 | (g >> 3) << 6 | (b >> 3) << 1 | (a >= 128));
		return;
	}
}

static inline uint16_t to565(uint32_t p)
{
	return (uint16_t)((p >> 8 & 0xf800u) | (p >> 5 & 0x07e0u) | (p >> 3 & 0x001fu));
}

/* ---- twiddling (Morton order, y in the low bit, the longer side's extra
 * bits on top; 8 x 8 blocks, so the GPU-side writes are sequential) ---- */
static uint8_t g_dxy[64][2];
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

static void twiddle(struct sf_gtex *t, const void *src, int w, int h, int sbytes, int px, int all)
{
	int lw = t->lw, lh = t->lh, m = lw < lh ? lw : lh, nb = 1 << (lw + lh - 6), B, k;
	const uint8_t *s = src, *rows[8];
	int xs[8];

	if (!g_dxy_ready)
		dxy_init();
	for (B = 0; B < nb; B++) {
		int bx = 0, by = 0, b, x0, y0;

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
		/* past the picture and the row and column next to it: left out
		 * unless all (where coordinates stay inside: filtering reads one
		 * further); Silica's app wallpaper reads past 1.0 */
		if (!all && (x0 > w || y0 > h))
			continue;
		for (k = 0; k < 8; k++) {
			int y = y0 + k < h ? y0 + k : h - 1, x = x0 + k < w ? x0 + k : w - 1;

			rows[k] = s + y * sbytes;
			xs[k] = x;
		}
		if (t->fmt == 0x05) {
			uint16_t *d = (uint16_t *)t->m.map + (B << 6);

			if (px == SF_PX_RGB565) {
				for (k = 0; k < 64; k++)
					d[k] = ((const uint16_t *)rows[g_dxy[k][1]])[xs[g_dxy[k][0]]];
			} else {
				for (k = 0; k < 64; k++)
					d[k] = to565(sf_px_argb(rows[g_dxy[k][1]], xs[g_dxy[k][0]], px));
			}
		} else {
			uint32_t *d = (uint32_t *)t->m.map + (B << 6), p;

			if (px == SF_PX_RGBA8) {
				for (k = 0; k < 64; k++) {
					p = ((const uint32_t *)rows[g_dxy[k][1]])[xs[g_dxy[k][0]]];
					d[k] = (p & 0xff00ff00u) | ((p & 0xffu) << 16) | ((p >> 16) & 0xffu);
				}
			} else if (px == SF_PX_ARGB8_LE) {
				for (k = 0; k < 64; k++)
					d[k] = ((const uint32_t *)rows[g_dxy[k][1]])[xs[g_dxy[k][0]]];
			} else {
				for (k = 0; k < 64; k++)
					d[k] = sf_px_argb(rows[g_dxy[k][1]], xs[g_dxy[k][0]], px);
			}
		}
	}
}

void sf_twiddle(struct sf_gtex *t, const void *src, int w, int h, int sbytes, int px)
{
	twiddle(t, src, w, h, sbytes, px, 0);
}

void sf_twiddle_all(struct sf_gtex *t, const void *src, int w, int h, int sbytes, int px)
{
	twiddle(t, src, w, h, sbytes, px, 1);
}

void sf_twiddle_sub(struct sf_gtex *t, const void *src, int x0, int y0, int w, int h, int sbytes, int px)
{
	int lw = t->lw, lh = t->lh, m = lw < lh ? lw : lh, x, y, b;

	for (y = 0; y < h; y++) {
		const uint8_t *row = (const uint8_t *)src + y * sbytes;

		for (x = 0; x < w; x++) {
			unsigned X = (unsigned)(x0 + x), Y = (unsigned)(y0 + y), i = 0;
			uint32_t p;

			if (X >= (1u << lw) || Y >= (1u << lh))
				continue;
			for (b = 0; b < m; b++)
				i |= ((Y >> b) & 1u) << (2 * b) | ((X >> b) & 1u) << (2 * b + 1);
			if (lw > m)
				i |= (X >> m) << (2 * m);
			else if (lh > m)
				i |= (Y >> m) << (2 * m);
			p = sf_px_argb(row, x, px);
			if (t->fmt == 0x05)
				((uint16_t *)t->m.map)[i] = px == SF_PX_RGB565 ? ((const uint16_t *)row)[x] : to565(p);
			else
				((uint32_t *)t->m.map)[i] = p;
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

void sf_scene_begin(void)
{
	memcpy(g_words, first_draw, sizeof(first_draw));
	g_nw = sizeof(first_draw) / 4;
	g_segs[0] = g_nw;
	g_ns = 1;
	g_draws = 0;
	g_overflow = 0;
	g_scale = 1;
}

void sf_scene_scale(float s)
{
	g_scale = s;
}

int sf_scene_words(void)
{
	return (int)g_nw;
}

/* GL blend factor -> the TSP's (0 zero, 1 one, 2 other colour, 3 1 - other
 * colour, 4 src alpha, 5 1 - src alpha, 6 dst alpha, 7 1 - dst alpha) */
static uint32_t bf(GLenum f, int is_src)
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

/* GL depth function -> the ISP's compare (GL order: 0 never .. 7 always) */
static uint32_t zf(GLenum f)
{
	return f >= GL_NEVER && f <= GL_ALWAYS ? f - GL_NEVER : 7u;
}

/* ISP/TSP word: blend factors 31:29 / 28:26, bit 13 with blending, depth
 * compare 11:9, bit 7 no depth write, bit 17 textured, bit 14 a partial
 * colour mask; the driver's constant bits 25 and 21; bit 22 Gouraud
 * shading (the iPod driver's GL_SMOOTH, NanoEmu's ISP_GOURAUD): GLSL's
 * varyings are interpolated, so always (without it each triangle takes its
 * last vertex's colour: gradients and fading text drawn flat) */
uint32_t sf_isp(int blend, GLenum sfac, GLenum dfac, GLenum zfunc, int zwrite, int textured, int masked)
{
	uint32_t w = 0x02600000u | zf(zfunc) << 9;

	if (!zwrite)
		w |= 0x80u;
	if (blend)
		w |= bf(sfac, 1) << 29 | bf(dfac, 0) << 26 | 0x2000u;
	else
		w |= 1u << 29;
	if (textured)
		w |= 1u << 17;
	if (masked)
		w |= 1u << 14;
	return w;
}

/*
 * The texture combiner (layer word 2, nano7_mbxr.c "Texture combine"):
 * colour = X1 * Y1 + X2 * Y2 and alpha likewise, T the texel, P the vertex
 * colour (C = P for the only stage). Colour half (bits 31:16): X1 15:14
 * (0 K 1 C 2 T 3 one), alpha-replicate Y1 13, Y1 12:11 (0 P 1 C 2 T 3 K),
 * X2 10:9 (0 P 1 C 2 T 3 one), alpha-replicate Y2 8, Y2 7:6, complement X1
 * 5 / Y1 4 / Y2 2, bit 3 drops product 2. Alpha half (bits 14:0): X1 14:13,
 * Y1 12:11, X2 10:9, Y2 8:7, complement X1 6 / Y1 5 / Y2 3, bit 4 drops
 * product 2. MODULATE = 0x86084610, the iPod driver's own.
 * C (the previous stage) is not used: NanoEmu takes it as P on the first
 * stage, the chip does not (kit-20 on the iPod, 9 Dec: text drawn as
 * C * T.a came out black), so nothing here relies on it.
 */
static uint32_t comb_rgb(int x1, int y1, int ay1, int cy1, int x2, int y2, int ay2, int cy2, int drop2)
{
	return (uint32_t)(x1 << 14 | ay1 << 13 | y1 << 11 | x2 << 9 | ay2 << 8 | y2 << 6 | cy1 << 4 | drop2 << 3 | cy2 << 2);
}

static uint32_t comb_a(int x1, int y1, int cy1, int x2, int y2, int drop2)
{
	return (uint32_t)(x1 << 13 | y1 << 11 | x2 << 9 | y2 << 7 | cy1 << 5 | drop2 << 4);
}

uint32_t sf_combine(int kind)
{
	switch (kind) {
	case SF_COMB_REPLACE:		/* T: one * T (no K: the env colour is unverified on the chip) */
		return comb_rgb(3, 2, 0, 0, 3, 0, 0, 0, 1) << 16 | comb_a(3, 2, 0, 3, 0, 1);
	case SF_COMB_COLOR:		/* P (the texture only carries a colour mask) */
		return comb_rgb(3, 0, 0, 0, 3, 0, 0, 0, 1) << 16 | comb_a(3, 0, 0, 3, 0, 1);
	case SF_COMB_RGB_X_COLOR_A_COLOR:	/* colour T * P, alpha P.a (an opaque picture faded) */
		return comb_rgb(2, 0, 0, 0, 3, 0, 0, 0, 1) << 16 | comb_a(3, 0, 0, 3, 0, 1);
	case SF_COMB_COLORIZE:		/* colour T * (1 - P.a) + P * T.a, alpha T.a */
		return comb_rgb(2, 0, 1, 1, 0, 2, 1, 0, 0) << 16 | comb_a(3, 2, 0, 3, 0, 1);
	}
	return 0x86084610u;		/* MODULATE: T * P */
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

void sf_scene_tris(const struct sf_dstate *d, const struct sf_vtx *v, int ntri)
{
	while (ntri > 0) {
		int n = ntri > TRIS_PER_DRAW ? TRIS_PER_DRAW : ntri, i;
		uint32_t start = g_nw;

		if (g_nw + 14 + n * 18 > MAX_WORDS || g_ns + 1 >= MAX_SEGS) {
			g_overflow = 1;
			return;
		}
		if (d->tex) {
			const struct sf_gtex *t = d->tex;

			put(0x10000077u);	/* state blocks 0, 1, 2 (texture layer 0), 4, 5, 6 */
			put(d->isp);
			put(d->atest);
			put((uint32_t)(t->lw - 3) << 24 | (uint32_t)(t->lh - 3) << 20 | (uint32_t)t->fmt << 12 | 0x600u |
			    (d->clamp_s ? 1u << 31 : 0) | (d->clamp_t ? 1u << 29 : 0) | (d->cmask & 0x1e0u));
			put((d->linear ? 0x92000000u : 0x12000000u) | ((t->m.va >> 7) & 0xffffffu));
			put(d->combine);
			put(0x2003801au);	/* tile region: 30 x 27 tiles */
			put(0x00002503u);	/* position (3), colour (1), uv (2) */
		} else {
			put(0x10000073u);	/* state blocks 0, 1, 4, 5, 6 */
			put(d->isp);
			put(d->atest);
			put(0x2003801au);
			put(0x00000503u);	/* position (3), colour (1) */
		}
		put(0x00000000u);
		put(0x70000000u);		/* triangle list */
		put(0xb00b0800u);		/* pixel coordinates, no vertex program */
		for (i = 0; i < 3 * n; i++) {
			put(fbits(v[i].x * g_scale));
			put(fbits(v[i].y * g_scale));
			put(fbits(v[i].z));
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

int sf_scene_run(uint32_t target, uint32_t stride, uint32_t fmt, int w, int h)
{
	struct nano7_mbx_scene2 sc;
	struct nano7_mbx_info i;
	static uint32_t in_row;
	int r;

	if (g_overflow) {
		static int said;

		if (said++ < 5)
			sf_log("scene too big: some draws left out");
	}
	memset(&sc, 0, sizeof(sc));
	sc.nwords = g_nw;
	sc.nsegs = g_ns;
	sc.words = (uintptr_t)g_words;
	sc.segs = (uintptr_t)g_segs;
	sc.target = target;
	sc.flags = target ? 0 : SCENE2_OWN;
	sc.stride = stride;
	sc.fmt = fmt;
	sc.width = (uint32_t)w;
	sc.height = (uint32_t)h;
	r = MBX_IOCTL(g_fd, NANO7_MBX_SCENE2, &sc);
	if (r != 0) {
		static int said;

		in_row++;
		if (said++ < 5)
			sf_log("the GPU did not draw a frame (%d)", r);
		/* as n7gl: the GPU itself failed SF_GIVE_UP frames in a row (the
		 * kernel counted them): end lipstick; sfreal's init starts it again
		 * without sfgl, and a new sfgl sees the count and declines */
		if (in_row >= SF_GIVE_UP && gpu_info(&i) == 0 && i.scenes_fail - g_fail0 >= SF_GIVE_UP) {
			sf_log("the GPU failed %u frames in a row: this program starts again without the GPU", in_row);
			_exit(SF_EXIT_GPU_FAILED);
		}
	} else {
		in_row = 0;
	}
	sf_scene_begin();
	free_later();
	return r;
}
