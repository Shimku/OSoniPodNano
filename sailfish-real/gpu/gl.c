// SPDX-License-Identifier: MIT
/*
 * sfgl's OpenGL ES 2.0: objects (textures, buffers, shaders, programs,
 * framebuffers, renderbuffers), state, uniforms and attributes. Drawing is
 * draw.c's; the GPU is mbx.c's.
 *
 * Objects are shared by every context (Qt's contexts share anyway).
 * Textures: a GPU copy (twiddled) made when first drawn with; a CPU copy
 * kept for alpha textures (glyph caches, masks) and small ones, which the
 * distance-field text conversion needs. A texture a framebuffer object drew
 * into is re-made from that FBO's GPU memory when it is next drawn with.
 * The window's scene goes to the GPU at eglSwapBuffers only (the GPU draws
 * a scene whole); an FBO's when another target is bound.
 */
#include "sfgl.h"

#ifdef PTHREAD_RECURSIVE_MUTEX_INITIALIZER_NP
pthread_mutex_t sf_lock = PTHREAD_RECURSIVE_MUTEX_INITIALIZER_NP;
#else
pthread_mutex_t sf_lock = PTHREAD_RECURSIVE_MUTEX_INITIALIZER;	/* host tests (macOS) */
#endif
static SF_TLS struct sf_ctx *t_cur;

struct sf_ctx *sf_cur(void)
{
	return t_cur;
}

void sf_set_current(struct sf_ctx *c)
{
	t_cur = c;
}

void sf_set_error(GLenum e)
{
	if (t_cur && t_cur->err == GL_NO_ERROR)
		t_cur->err = e;
}

void sf_ctx_init(struct sf_ctx *c)
{
	int k;

	memset(c, 0, sizeof(*c));
	c->api = 2;
	c->bsrc = GL_ONE;
	c->bdst = GL_ZERO;
	c->depth_func = GL_LESS;
	c->depth_mask = 1;
	for (k = 0; k < 4; k++)
		c->cmask[k] = 1;
	c->front_face = GL_CCW;
	c->cull_face = GL_BACK;
	c->unpack_align = 4;
	for (k = 0; k < SF_MAXA; k++)
		c->attr[k].cur[3] = 1;
}

/* ---- object tables: name -> pointer ---- */
struct table {
	void **p;
	GLuint n;
};
static struct table g_tex, g_buf, g_obj /* shaders and programs share names */, g_fbo, g_rb;
static GLuint g_next_tex = 1, g_next_buf = 1, g_next_obj = 1, g_next_fbo = 1, g_next_rb = 1;

static void *tget(struct table *t, GLuint name)
{
	return name && name < t->n ? t->p[name] : NULL;
}

static int tput(struct table *t, GLuint name, void *v)
{
	if (name >= t->n) {
		GLuint n = t->n ? t->n : 64;
		void **p;

		while (n <= name)
			n *= 2;
		p = realloc(t->p, n * sizeof(void *));
		if (!p)
			return -1;
		memset(p + t->n, 0, (n - t->n) * sizeof(void *));
		t->p = p;
		t->n = n;
	}
	t->p[name] = v;
	return 0;
}

struct sf_tex *sf_tex_get(GLuint name) { return tget(&g_tex, name); }
struct sf_buf *sf_buf_get(GLuint name) { return tget(&g_buf, name); }
struct sf_fbo *sf_fbo_get(GLuint name) { return tget(&g_fbo, name); }

struct sf_prog *sf_prog_get(GLuint name)
{
	struct sf_prog *p = tget(&g_obj, name);

	return p && p->is_prog ? p : NULL;
}

static struct sf_shader *shader_get(GLuint name)
{
	struct sf_shader *s = tget(&g_obj, name);

	return s && !s->is_prog ? s : NULL;
}

#define LOCK() pthread_mutex_lock(&sf_lock)
#define UNLOCK() pthread_mutex_unlock(&sf_lock)
#define API(ret, name, args) SF_EXPORT ret name args

/* ---- targets and scenes ---- */
/* An FBO larger than the GPU's targets (the screen): Gecko's intermediate
 * surfaces while a layer zooms (an app opening, 480 x 864) or a little past
 * the edge (248 x 446). Drawn smaller, to fit; its texture keeps its GL size
 * (sampled 0..1 as before), only softer. Sailfish's wide FBOs are Qt's glyph
 * caches, copied from the CPU (blit_src): they stay refused. */
static float fbo_scale(int w, int h)
{
#ifdef SF_GECKO
	float sx = (float)SF_SW / (float)w, sy = (float)SF_SH / (float)h;

	if (w > 0 && h > 0 && (w > SF_SW || h > SF_SH))
		return sx < sy ? sx : sy;
#else
	(void)w;
	(void)h;
#endif
	return 1;
}

static int fbo_target_ready(struct sf_fbo *f)
{
	struct sf_tex *t = sf_tex_get(f->color_tex);
	struct sf_rb *rb = tget(&g_rb, f->color_rb);
	int w = t ? t->w : rb ? rb->w : 0, h = t ? t->h : rb ? rb->h : 0;
	float s = fbo_scale(w, h);
	uint32_t stride;

	if (s < 1) {
		w = (int)((float)w * s + 0.999f);
		h = (int)((float)h * s + 0.999f);
	}
	if (w <= 0 || h <= 0 || w > SF_SW || h > SF_SH)
		return -1;
	f->scale = s;
	stride = (uint32_t)((w + 15) & ~15) * 4u;
	if (f->target.bo && f->w == w && f->h == h)
		return 0;
	sf_gmem_free(&f->target);
	if (sf_gmem_alloc(&f->target, stride * (uint32_t)h))
		return -1;
	f->w = w;
	f->h = h;
	return 0;
}

/* the window's frames drawn (conv_find) */
static unsigned g_frame_no = 1;

static void conv_drop(struct sf_tex *t)
{
	int i;

	for (i = 0; i < SF_NCONV; i++) {
		sf_gtex_free(&t->conv[i]);
		t->conv_kind[i] = 0;
	}
}

/* the pending scene to its target (an FBO now; the window only at a swap) */
static void flush_fbo(struct sf_ctx *c)
{
	struct sf_fbo *f;
	struct sf_tex *t;

	if (!c->frame_open || !c->scene_target)
		return;
	c->frame_open = 0;
	f = sf_fbo_get(c->scene_target);
	if (!f || fbo_target_ready(f)) {
		static int said;
		struct sf_tex *ct = f ? sf_tex_get(f->color_tex) : NULL;

		if (said++ < 5)
			sf_log("a framebuffer object the GPU cannot draw into (%u: %s, texture %u %dx%d, renderbuffer %u)",
			       c->scene_target, f ? "there" : "deleted", f ? f->color_tex : 0, ct ? ct->w : 0, ct ? ct->h : 0,
			       f ? f->color_rb : 0);
		sf_scene_begin();
		sf_scene_scale(fbo_scale(c->sw, c->sh));
		return;
	}
	{
		int r = sf_scene_run(f->target.bo, (uint32_t)((f->w + 15) & ~15) * 4u, 0xe, f->w, f->h);

		/* a new scene: still this FBO's until another target is bound */
		sf_scene_scale(f->scale);

		if (sf_trace_on() && f->target.map) {
			int x, y, nz = 0;
			uint32_t mx = 0;

			for (y = 0; y < f->h; y++)
				for (x = 0; x < f->w; x++) {
					uint32_t px = ((const uint32_t *)f->target.map)[(size_t)y * (size_t)((f->w + 15) & ~15) + (size_t)x];

					nz += px != 0;
					if (px > mx)
						mx = px;
				}
			sf_trace("fbo %u scene %dx%d r %d nonzero %d max %08x\n", c->scene_target, f->w, f->h, r, nz, mx);
		}
	}
	t = sf_tex_get(f->color_tex);
	if (t) {
		/* the GPU drew the whole texture: a CPU copy (kept for small
		 * textures, made empty by glTexImage2D's NULL) is out of date and
		 * would be uploaded over it (Silica's 7 x 7 glass: no dots) */
		free(t->cpu);
		t->cpu = NULL;
		t->g_dirty = 0;
		conv_drop(t);
		t->fbo = f;
		t->fbo_dirty = 1;
	}
}

void sf_flush_target(void)
{
	struct sf_ctx *c = t_cur;

	if (c)
		flush_fbo(c);
}

void sf_swap(void)
{
	struct sf_ctx *c = t_cur;

	if (!c)
		return;
	if (c->scene_target) {
		flush_fbo(c);
		return;
	}
	if (!c->frame_open)
		return;
	c->frame_open = 0;
	g_frame_no++;
	sf_trace_frame(c->wl ? c->win_w : SF_SW, c->wl ? c->win_h : SF_SH);
	if (c->wl) {
		/* an app's window: drawn into GPU memory of its size, copied to
		 * the compositor (wl.c) */
		int w = c->win_w, h = c->win_h;
		uint32_t stride = (uint32_t)((w + 15) & ~15) * 4u;

		if (w > SF_SW || h > SF_SH) {
			static int said;

			if (!said++)
				sf_log("a window of %dx%d, larger than the screen: not drawn", w, h);
			sf_scene_begin();
			return;
		}
		if (!c->wl_target.bo || c->wl_w != w || c->wl_h != h) {
			sf_gmem_free(&c->wl_target);
			if (sf_gmem_alloc(&c->wl_target, stride * (uint32_t)h)) {
				sf_scene_begin();
				return;
			}
			c->wl_w = w;
			c->wl_h = h;
		}
		if (sf_scene_run(c->wl_target.bo, stride, 0xe, w, h) == 0)
			sf_wl_present(c->wl, c->wl_target.map, (int)stride, w, h);
		return;
	}
	sf_scene_run(0, 0, 0xe, SF_SW, SF_SH);
}

/* the surface the context draws to now: window (w x h) or the bound FBO */
void sf_bind_surface(struct sf_ctx *c, int w, int h, int window)
{
	c->sw = w;
	c->sh = h;
	c->window = window;
	if (!c->vp[2] && !c->vp[3]) {
		c->vp[2] = w;
		c->vp[3] = h;
		c->sc[2] = w;
		c->sc[3] = h;
	}
}

API(void, glBindFramebuffer, (GLenum target, GLuint fb))
{
	struct sf_ctx *c = t_cur;

	(void)target;
	LOCK();
	if (c && fb != c->fbo) {
		int was_window = !c->scene_target;
		int window_open = was_window && c->frame_open;

		if (!was_window)
			flush_fbo(c);
		c->fbo = fb;
		if (fb) {
			struct sf_fbo *f = sf_fbo_get(fb);
			struct sf_tex *t = f ? sf_tex_get(f->color_tex) : NULL;
			struct sf_rb *rb = f ? tget(&g_rb, f->color_rb) : NULL;

			/* the window's scene so far waits (the GPU draws it whole
			 * at the swap); the FBO gets a scene of its own */
			if (was_window) {
				sf_scene_save();
				c->win_open = window_open;
			}
			c->scene_target = fb;
			c->frame_open = 0;
			c->sw = t ? t->w : rb ? rb->w : 1;
			c->sh = t ? t->h : rb ? rb->h : 1;
			c->window = 0;
			sf_scene_scale(fbo_scale(c->sw, c->sh));
		} else {
			c->scene_target = 0;
			sf_scene_restore();
			c->frame_open = c->win_open;
			c->sw = c->win_w;
			c->sh = c->win_h;
			c->window = c->win_is_window;
		}
	}
	UNLOCK();
}

/* ---- textures ---- */
static int px_of(GLenum fmt, GLenum type)
{
	if (type == GL_UNSIGNED_BYTE) {
		switch (fmt) {
#ifdef SF_GECKO
		/* Gecko hands its pictures (B, G, R, A in memory) as GL_RGBA and
		 * swaps them back in its BGRA shaders: kept as they are, which is
		 * also the GPU's own order (prog.c draws those shaders as RGBA) */
		case GL_RGBA: return SF_PX_BGRA8;
#else
		case GL_RGBA: return SF_PX_RGBA8;
#endif
		case GL_RGB: return SF_PX_RGB8;
		case GL_ALPHA: return SF_PX_A8;
		case GL_LUMINANCE: return SF_PX_L8;
		case GL_LUMINANCE_ALPHA: return SF_PX_LA8;
		case GL_BGRA_EXT: return SF_PX_BGRA8;
		}
	}
	if (type == GL_UNSIGNED_SHORT_5_6_5) return SF_PX_RGB565;
	if (type == GL_UNSIGNED_SHORT_4_4_4_4) return SF_PX_RGBA4444;
	if (type == GL_UNSIGNED_SHORT_5_5_5_1) return SF_PX_RGBA5551;
	return -1;
}

static int opaque_px(int px)
{
	return px == SF_PX_RGB8 || px == SF_PX_RGB565 || px == SF_PX_L8;
}

static struct sf_tex *bound_tex(void)
{
	struct sf_ctx *c = t_cur;

	return c ? sf_tex_get(c->bound_tex[c->active_unit]) : NULL;
}

static int row_bytes(int w, int px, int align)
{
	int b = w * sf_px_bytes(px);

	return (b + align - 1) / align * align;
}


API(void, glGenTextures, (GLsizei n, GLuint *names))
{
	int i;

	LOCK();
	for (i = 0; i < n; i++) {
		struct sf_tex *t = calloc(1, sizeof(*t));

		if (!t || tput(&g_tex, g_next_tex, t)) {
			free(t);
			names[i] = 0;
			sf_set_error(GL_OUT_OF_MEMORY);
			continue;
		}
		t->name = g_next_tex;
		t->min_lin = 1;		/* GL's default NEAREST_MIPMAP_LINEAR: filtered */
		t->mag_lin = 1;
		names[i] = g_next_tex++;
	}
	UNLOCK();
}

static void tex_free(struct sf_tex *t)
{
	sf_gtex_free(&t->g);
	conv_drop(t);
	free(t->cpu);
	free(t);
}

API(void, glDeleteTextures, (GLsizei n, const GLuint *names))
{
	int i, k;

	LOCK();
	for (i = 0; i < n; i++) {
		struct sf_tex *t = sf_tex_get(names[i]);

		if (!t)
			continue;
		if (t_cur)
			for (k = 0; k < SF_MAX_UNITS; k++)
				if (t_cur->bound_tex[k] == names[i])
					t_cur->bound_tex[k] = 0;
		tex_free(t);
		tput(&g_tex, names[i], NULL);
	}
	UNLOCK();
}

API(void, glBindTexture, (GLenum target, GLuint name))
{
	(void)target;
	LOCK();
	if (t_cur) {
		if (name && !sf_tex_get(name)) {
			/* a name not from glGenTextures: made on first bind, as GL allows */
			struct sf_tex *t = calloc(1, sizeof(*t));

			if (t && !tput(&g_tex, name, t)) {
				t->name = name;
				t->min_lin = t->mag_lin = 1;
				if (name >= g_next_tex)
					g_next_tex = name + 1;
			} else {
				free(t);
			}
		}
		t_cur->bound_tex[t_cur->active_unit] = name;
	}
	UNLOCK();
}

API(void, glActiveTexture, (GLenum unit))
{
	LOCK();
	if (t_cur && unit >= GL_TEXTURE0 && unit < GL_TEXTURE0 + SF_MAX_UNITS)
		t_cur->active_unit = (int)(unit - GL_TEXTURE0);
	UNLOCK();
}

API(void, glTexImage2D, (GLenum target, GLint level, GLint ifmt, GLsizei w, GLsizei h, GLint border,
			 GLenum fmt, GLenum type, const GLvoid *pixels))
{
	struct sf_tex *t;
	int px = px_of(fmt, type), keep, rb, y;

	(void)target;
	(void)ifmt;
	(void)border;
	if (level != 0)
		return;		/* mipmap levels: the GPU uses level 0 */
	LOCK();
	t = bound_tex();
	if (!t || px < 0 || w <= 0 || h <= 0 || w > 2048 || h > 2048) {
		if (px < 0)
			sf_set_error(GL_INVALID_ENUM);
		UNLOCK();
		return;
	}
	t->w = w;
	t->h = h;
	t->gw = t->gh = 0;
	t->px = px;
	t->fbo_dirty = 0;
	conv_drop(t);
	free(t->cpu);
	t->cpu = NULL;
	keep = px == SF_PX_A8 || px == SF_PX_L8 || px == SF_PX_LA8 || w * h <= 128 * 128;
	rb = row_bytes(w, px, t_cur->unpack_align);
	if (keep) {
		int tight = w * sf_px_bytes(px);

		t->cpu = calloc((size_t)h, (size_t)tight);
		if (t->cpu && pixels)
			for (y = 0; y < h; y++)
				memcpy(t->cpu + (size_t)y * tight, (const uint8_t *)pixels + (size_t)y * rb, (size_t)tight);
		t->g_dirty = 1;
	} else {
		if (sf_gtex_alloc(&t->g, w, h, opaque_px(px) ? 2 : 4)) {
			sf_set_error(GL_OUT_OF_MEMORY);
		} else if (pixels) {
			sf_twiddle_all(&t->g, pixels, w, h, rb, px);
		}
		t->g_dirty = 0;
	}
	UNLOCK();
}

API(void, glTexSubImage2D, (GLenum target, GLint level, GLint x0, GLint y0, GLsizei w, GLsizei h,
			    GLenum fmt, GLenum type, const GLvoid *pixels))
{
	struct sf_tex *t;
	int px = px_of(fmt, type), rb, y;

	(void)target;
	if (level != 0 || !pixels || w <= 0 || h <= 0)
		return;
	LOCK();
	t = bound_tex();
	if (!t || px < 0 || x0 < 0 || y0 < 0 || x0 + w > t->w || y0 + h > t->h) {
		sf_set_error(GL_INVALID_VALUE);
		UNLOCK();
		return;
	}
	rb = row_bytes(w, px, t_cur->unpack_align);
	conv_drop(t);
	if (t->cpu && px == t->px) {
		int tight = t->w * sf_px_bytes(px), b = sf_px_bytes(px);

		for (y = 0; y < h; y++)
			memcpy(t->cpu + (size_t)(y0 + y) * tight + (size_t)x0 * b, (const uint8_t *)pixels + (size_t)y * rb,
			       (size_t)(w * b));
		t->g_dirty = 1;
	} else {
		if (!t->g.m.bo && sf_gtex_alloc(&t->g, t->w, t->h, opaque_px(t->px) ? 2 : 4)) {
			UNLOCK();
			return;
		}
		sf_twiddle_sub(&t->g, pixels, x0, y0, w, h, rb, px);
	}
	UNLOCK();
}

const struct sf_gtex *sf_tex_gpu(struct sf_tex *t)
{
	if (!t)
		return NULL;
	if (t->fbo && t->fbo_dirty && t->fbo->target.bo) {
		struct sf_fbo *f = t->fbo;

		if (!sf_gtex_alloc(&t->g, f->w, f->h, 4)) {
			sf_twiddle(&t->g, f->target.map, f->w, f->h, ((f->w + 15) & ~15) * 4, SF_PX_ARGB8_LE);
			if (sf_trace_on()) {
				int i, nz = 0;

				for (i = 0; i < (1 << (t->g.lw + t->g.lh)); i++)
					nz += ((const uint32_t *)t->g.m.map)[i] != 0;
				sf_trace("texture from fbo %dx%d: %d texels not zero\n", f->w, f->h, nz);
			}
		}
		t->fbo_dirty = 0;
		if (f->scale < 1) {
			t->gw = f->w;
			t->gh = f->h;
		} else {
			t->w = f->w;
			t->h = f->h;
			t->gw = t->gh = 0;
		}
	} else if (t->g_dirty && t->cpu) {
		if (!sf_gtex_alloc(&t->g, t->w, t->h, opaque_px(t->px) ? 2 : 4)) {
			sf_twiddle_all(&t->g, t->cpu, t->w, t->h, t->w * sf_px_bytes(t->px), t->px);
		}
		t->g_dirty = 0;
	}
	return t->g.m.bo ? &t->g : NULL;
}

/* a converted copy of kind k (and thresholds amin, amax for kind 1) when
 * there is one; else a slot for it: an empty one, else the one used
 * longest ago. When every copy was drawn with in this frame already (more
 * text sizes of one font than copies), the nearest one is used instead of
 * converting again for every draw. */
static int conv_find(struct sf_tex *t, int k, float amin, float amax, int *slot)
{
	int i, old = -1, near = -1;
	/* thresholds this close share a copy: text sizes near each other */
	float tol = (amax - amin) * 0.15f + 0.004f, best = 1e9f;

	for (i = 0; i < SF_NCONV; i++) {
		float d;

		if (t->conv_kind[i] != k || !t->conv[i].m.bo)
			continue;
		d = k == 1 ? fabsf(t->conv_key[i][0] - amin) + fabsf(t->conv_key[i][1] - amax) : 0;
		if (k != 1 || (fabsf(t->conv_key[i][0] - amin) <= tol && fabsf(t->conv_key[i][1] - amax) <= tol)) {
			t->conv_used[i] = g_frame_no;
			return i;
		}
		if (d < best) {
			best = d;
			near = i;
		}
	}
	for (i = 0; i < SF_NCONV && old < 0; i++)
		if (!t->conv[i].m.bo)
			old = i;
	if (old < 0) {
		old = 0;
		for (i = 1; i < SF_NCONV; i++)
			if (t->conv_used[i] < t->conv_used[old])
				old = i;
		if (t->conv_used[old] == g_frame_no && near >= 0)
			return near;
	}
	*slot = old;
	t->conv_used[old] = g_frame_no;
	return -1;
}

/* the byte of a texel the alpha texture's coverage is in */
static int cov_off(int px)
{
	return px == SF_PX_LA8 ? 1 : px == SF_PX_RGBA8 || px == SF_PX_BGRA8 ? 3 : 0;
}

static int has_alpha_bytes(int px)
{
	return px == SF_PX_A8 || px == SF_PX_LA8 || px == SF_PX_RGBA8 || px == SF_PX_BGRA8;
}

/* distance-field glyphs: the coverage smoothstep(amin, amax, a) as
 * premultiplied white, one copy per text size in use (Qt's thresholds
 * narrow as text grows: the small text's would blur a large clock) */
const struct sf_gtex *sf_tex_dfield(struct sf_tex *t, float amin, float amax)
{
	uint8_t *cov, lut[256];
	int i, n, a = t ? sf_px_bytes(t->px) : 1, off, slot = 0;

	if (!t || !t->cpu || !has_alpha_bytes(t->px))
		return sf_tex_gpu(t);
	if (amax <= amin)
		amax = amin + 1.0f / 255.0f;
	i = conv_find(t, 1, amin, amax, &slot);
	if (i >= 0)
		return &t->conv[i];
	sf_gtex_free(&t->conv[slot]);
	t->conv_kind[slot] = 0;
	for (i = 0; i < 256; i++) {
		float x = (i / 255.0f - amin) / (amax - amin);

		x = x < 0 ? 0 : x > 1 ? 1 : x;
		lut[i] = (uint8_t)(x * x * (3 - 2 * x) * 255.0f + 0.5f);
	}
	n = t->w * t->h;
	cov = malloc((size_t)n);
	if (!cov)
		return NULL;
	off = cov_off(t->px);
	for (i = 0; i < n; i++)
		cov[i] = lut[t->cpu[(size_t)i * a + off]];
	if (!sf_gtex_alloc(&t->conv[slot], t->w, t->h, 4)) {
		sf_twiddle(&t->conv[slot], cov, t->w, t->h, t->w, SF_PX_AW8);
		t->conv_kind[slot] = 1;
		t->conv_key[slot][0] = amin;
		t->conv_key[slot][1] = amax;
	}
	free(cov);
	return t->conv[slot].m.bo ? &t->conv[slot] : NULL;
}

/* an alpha texture's coverage as premultiplied white */
const struct sf_gtex *sf_tex_white(struct sf_tex *t)
{
	uint8_t *cov;
	int i, n, a = t ? sf_px_bytes(t->px) : 1, off, slot = 0;

	if (!t || !t->cpu || !has_alpha_bytes(t->px))
		return sf_tex_gpu(t);
	i = conv_find(t, 2, 0, 0, &slot);
	if (i >= 0)
		return &t->conv[i];
	sf_gtex_free(&t->conv[slot]);
	t->conv_kind[slot] = 0;
	if (sf_gtex_alloc(&t->conv[slot], t->w, t->h, 4))
		return NULL;
	if (t->px == SF_PX_A8) {
		sf_twiddle(&t->conv[slot], t->cpu, t->w, t->h, t->w, SF_PX_AW8);
	} else {
		n = t->w * t->h;
		cov = malloc((size_t)n);
		if (!cov) {
			sf_gtex_free(&t->conv[slot]);
			return NULL;
		}
		off = cov_off(t->px);
		for (i = 0; i < n; i++)
			cov[i] = t->cpu[(size_t)i * a + off];
		sf_twiddle(&t->conv[slot], cov, t->w, t->h, t->w, SF_PX_AW8);
		free(cov);
	}
	t->conv_kind[slot] = 2;
	return &t->conv[slot];
}

static void tex_param(GLenum pname, GLint v)
{
	struct sf_tex *t = bound_tex();

	if (!t)
		return;
	switch (pname) {
	case GL_TEXTURE_MIN_FILTER: t->min_lin = v != GL_NEAREST && v != GL_NEAREST_MIPMAP_NEAREST; break;
	case GL_TEXTURE_MAG_FILTER: t->mag_lin = v == GL_LINEAR; break;
	case GL_TEXTURE_WRAP_S: t->clamp_s = v == GL_CLAMP_TO_EDGE; break;
	case GL_TEXTURE_WRAP_T: t->clamp_t = v == GL_CLAMP_TO_EDGE; break;
	}
}

API(void, glTexParameteri, (GLenum target, GLenum pname, GLint v)) { (void)target; LOCK(); tex_param(pname, v); UNLOCK(); }
API(void, glTexParameterf, (GLenum target, GLenum pname, GLfloat v)) { (void)target; LOCK(); tex_param(pname, (GLint)v); UNLOCK(); }
API(void, glTexParameteriv, (GLenum target, GLenum pname, const GLint *v)) { (void)target; LOCK(); tex_param(pname, v[0]); UNLOCK(); }
API(void, glTexParameterfv, (GLenum target, GLenum pname, const GLfloat *v)) { (void)target; LOCK(); tex_param(pname, (GLint)v[0]); UNLOCK(); }

API(void, glGetTexParameteriv, (GLenum target, GLenum pname, GLint *v))
{
	struct sf_tex *t;

	(void)target;
	LOCK();
	t = bound_tex();
	if (t) {
		switch (pname) {
		case GL_TEXTURE_MIN_FILTER: *v = t->min_lin ? GL_LINEAR : GL_NEAREST; break;
		case GL_TEXTURE_MAG_FILTER: *v = t->mag_lin ? GL_LINEAR : GL_NEAREST; break;
		case GL_TEXTURE_WRAP_S: *v = t->clamp_s ? GL_CLAMP_TO_EDGE : GL_REPEAT; break;
		case GL_TEXTURE_WRAP_T: *v = t->clamp_t ? GL_CLAMP_TO_EDGE : GL_REPEAT; break;
		}
	}
	UNLOCK();
}

API(void, glGetTexParameterfv, (GLenum target, GLenum pname, GLfloat *v))
{
	GLint i = 0;

	glGetTexParameteriv(target, pname, &i);
	*v = (GLfloat)i;
}

API(void, glGenerateMipmap, (GLenum target)) { (void)target; }
API(void, glPixelStorei, (GLenum pname, GLint v)) { LOCK(); if (t_cur && pname == GL_UNPACK_ALIGNMENT && (v == 1 || v == 2 || v == 4 || v == 8)) t_cur->unpack_align = v; UNLOCK(); }
API(void, glCompressedTexImage2D, (GLenum a, GLint b, GLenum c, GLsizei d, GLsizei e, GLint f, GLsizei g, const GLvoid *h)) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; (void)h; sf_set_error(GL_INVALID_ENUM); }
API(void, glCompressedTexSubImage2D, (GLenum a, GLint b, GLint c, GLint d, GLsizei e, GLsizei f, GLenum g, GLsizei h, const GLvoid *i)) { (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; (void)h; (void)i; sf_set_error(GL_INVALID_ENUM); }

/* copies from the framebuffer: from an FBO's GPU memory; the window
 * cannot be read back (black) */
static void copy_from_fb(struct sf_tex *t, int dx, int dy, int x, int y, int w, int h)
{
	struct sf_ctx *c = t_cur;
	struct sf_fbo *f = c && c->fbo ? sf_fbo_get(c->fbo) : NULL;
	static int said;

	if (!f) {
		if (!said++)
			sf_log("a copy from the window (glCopyTex*): left black");
		return;
	}
	flush_fbo(c);
	if (!t || dx < 0 || dy < 0 || dx + w > t->w || dy + h > t->h || x < 0 || y < 0)
		return;
	if (f->blit_src) {
		/* the FBO holds a texture drawn 1:1 (Qt growing a glyph cache):
		 * copied from that texture's CPU copy, whatever the FBO's size
		 * (the GPU draws only up to the screen's: Qt's caches are wider,
		 * and the grown cache came out empty: a Calculator's digits
		 * went at its first new glyph, kit-20 on the iPod) */
		struct sf_tex *s = sf_tex_get(f->blit_src);
		uint32_t *row;
		int i, j;

		if (!s || !s->cpu || x + w > s->w || y + h > s->h || !(row = malloc((size_t)w * 4)))
			return;
		if (!t->cpu && !t->g.m.bo && sf_gtex_alloc(&t->g, t->w, t->h, 4)) {
			free(row);
			return;
		}
		for (j = 0; j < h; j++) {
			const uint8_t *sr = s->cpu + (size_t)(y + j) * s->w * sf_px_bytes(s->px);

			for (i = 0; i < w; i++)
				row[i] = sf_px_argb(sr, x + i, s->px);
			if (t->cpu) {
				uint8_t *d = t->cpu + (size_t)(dy + j) * t->w * sf_px_bytes(t->px);

				for (i = 0; i < w; i++)
					sf_px_store(d, dx + i, t->px, row[i]);
			} else {
				sf_twiddle_sub(&t->g, row, dx, dy + j, w, 1, w * 4, SF_PX_ARGB8_LE);
			}
		}
		free(row);
		if (t->cpu)
			t->g_dirty = 1;
		conv_drop(t);
		return;
	}
	if (!f->target.bo)
		return;
	if (x + w > f->w || y + h > f->h)
		return;
	if (t->cpu) {
		/* into the CPU copy (in its own format), which then goes to the
		 * GPU as usual: the text conversions need it (Qt's glyph caches
		 * grow this way: the old texture drawn into an FBO, then copied) */
		const uint8_t *src = (const uint8_t *)f->target.map + (size_t)y * ((f->w + 15) & ~15) * 4 + (size_t)x * 4;
		int tight = t->w * sf_px_bytes(t->px), i, j;

		for (j = 0; j < h; j++) {
			const uint32_t *s = (const uint32_t *)(src + (size_t)j * ((f->w + 15) & ~15) * 4);
			uint8_t *d = t->cpu + (size_t)(dy + j) * tight;

			for (i = 0; i < w; i++)
				sf_px_store(d, dx + i, t->px, s[i]);
		}
		t->g_dirty = 1;
		conv_drop(t);
		return;
	}
	if (!t->g.m.bo && sf_gtex_alloc(&t->g, t->w, t->h, 4))
		return;
	sf_twiddle_sub(&t->g, (const uint8_t *)f->target.map + (size_t)y * ((f->w + 15) & ~15) * 4 + (size_t)x * 4,
		       dx, dy, w, h, ((f->w + 15) & ~15) * 4, SF_PX_ARGB8_LE);
}

API(void, glCopyTexImage2D, (GLenum target, GLint level, GLenum ifmt, GLint x, GLint y, GLsizei w, GLsizei h, GLint border))
{
	struct sf_tex *t;

	(void)target;
	(void)ifmt;
	(void)border;
	if (level || w <= 0 || h <= 0)
		return;
	LOCK();
	t = bound_tex();
	if (t) {
		free(t->cpu);
		t->cpu = NULL;
		conv_drop(t);
		t->w = w;
		t->h = h;
		t->gw = t->gh = 0;
		t->px = SF_PX_ARGB8_LE;
		t->g_dirty = 0;
		if (!sf_gtex_alloc(&t->g, w, h, 4))
			copy_from_fb(t, 0, 0, x, y, w, h);
	}
	UNLOCK();
}

API(void, glCopyTexSubImage2D, (GLenum target, GLint level, GLint dx, GLint dy, GLint x, GLint y, GLsizei w, GLsizei h))
{
	(void)target;
	if (level)
		return;
	LOCK();
	copy_from_fb(bound_tex(), dx, dy, x, y, w, h);
	UNLOCK();
}

/* ---- buffers ---- */
API(void, glGenBuffers, (GLsizei n, GLuint *names))
{
	int i;

	LOCK();
	for (i = 0; i < n; i++) {
		struct sf_buf *b = calloc(1, sizeof(*b));

		if (!b || tput(&g_buf, g_next_buf, b)) {
			free(b);
			names[i] = 0;
			continue;
		}
		b->name = g_next_buf;
		names[i] = g_next_buf++;
	}
	UNLOCK();
}

API(void, glDeleteBuffers, (GLsizei n, const GLuint *names))
{
	int i, k;

	LOCK();
	for (i = 0; i < n; i++) {
		struct sf_buf *b = sf_buf_get(names[i]);

		if (!b)
			continue;
		if (t_cur) {
			if (t_cur->array_buf == names[i])
				t_cur->array_buf = 0;
			if (t_cur->elem_buf == names[i])
				t_cur->elem_buf = 0;
			for (k = 0; k < SF_MAXA; k++)
				if (t_cur->attr[k].buf == names[i])
					t_cur->attr[k].buf = 0;
		}
		free(b->data);
		free(b);
		tput(&g_buf, names[i], NULL);
	}
	UNLOCK();
}

API(void, glBindBuffer, (GLenum target, GLuint name))
{
	LOCK();
	if (t_cur) {
		if (name && !sf_buf_get(name)) {
			struct sf_buf *b = calloc(1, sizeof(*b));

			if (b && !tput(&g_buf, name, b)) {
				b->name = name;
				if (name >= g_next_buf)
					g_next_buf = name + 1;
			} else {
				free(b);
			}
		}
		if (target == GL_ARRAY_BUFFER)
			t_cur->array_buf = name;
		else if (target == GL_ELEMENT_ARRAY_BUFFER)
			t_cur->elem_buf = name;
	}
	UNLOCK();
}

static struct sf_buf *bound_buf(GLenum target)
{
	if (!t_cur)
		return NULL;
	return sf_buf_get(target == GL_ARRAY_BUFFER ? t_cur->array_buf : target == GL_ELEMENT_ARRAY_BUFFER ? t_cur->elem_buf : 0);
}

API(void, glBufferData, (GLenum target, GLsizeiptr size, const GLvoid *data, GLenum usage))
{
	struct sf_buf *b;

	LOCK();
	b = bound_buf(target);
	if (b && size >= 0) {
		uint8_t *d = size ? malloc((size_t)size) : NULL;

		if (size && !d) {
			sf_set_error(GL_OUT_OF_MEMORY);
		} else {
			if (d && data)
				memcpy(d, data, (size_t)size);
			free(b->data);
			b->data = d;
			b->size = size;
			b->usage = usage;
		}
	}
	UNLOCK();
}

API(void, glBufferSubData, (GLenum target, GLintptr off, GLsizeiptr size, const GLvoid *data))
{
	struct sf_buf *b;

	LOCK();
	b = bound_buf(target);
	if (b && b->data && off >= 0 && size >= 0 && off + size <= b->size && data)
		memcpy(b->data + off, data, (size_t)size);
	UNLOCK();
}

API(void, glGetBufferParameteriv, (GLenum target, GLenum pname, GLint *v))
{
	struct sf_buf *b;

	LOCK();
	b = bound_buf(target);
	if (b)
		*v = pname == GL_BUFFER_SIZE ? (GLint)b->size : pname == GL_BUFFER_USAGE ? (GLint)b->usage : 0;
	UNLOCK();
}

API(GLboolean, glIsBuffer, (GLuint n)) { return sf_buf_get(n) != NULL; }
API(GLboolean, glIsTexture, (GLuint n)) { return sf_tex_get(n) != NULL; }
API(GLboolean, glIsProgram, (GLuint n)) { return sf_prog_get(n) != NULL; }
API(GLboolean, glIsShader, (GLuint n)) { return shader_get(n) != NULL; }
API(GLboolean, glIsFramebuffer, (GLuint n)) { return sf_fbo_get(n) != NULL; }
API(GLboolean, glIsRenderbuffer, (GLuint n)) { return tget(&g_rb, n) != NULL; }

/* ---- shaders and programs ---- */
API(GLuint, glCreateShader, (GLenum type))
{
	struct sf_shader *s;
	GLuint n = 0;

	LOCK();
	s = calloc(1, sizeof(*s));
	if (s && !tput(&g_obj, g_next_obj, s)) {
		s->name = g_next_obj;
		s->type = type;
		n = g_next_obj++;
	} else {
		free(s);
	}
	UNLOCK();
	return n;
}

API(void, glShaderSource, (GLuint name, GLsizei count, const GLchar *const *str, const GLint *len))
{
	struct sf_shader *s;
	size_t total = 0, at = 0;
	int i;

	LOCK();
	s = shader_get(name);
	if (s) {
		for (i = 0; i < count; i++)
			total += str[i] ? (len && len[i] >= 0 ? (size_t)len[i] : strlen(str[i])) : 0;
		free(s->src);
		s->src = malloc(total + 1);
		if (s->src) {
			for (i = 0; i < count; i++) {
				size_t l = str[i] ? (len && len[i] >= 0 ? (size_t)len[i] : strlen(str[i])) : 0;

				memcpy(s->src + at, str[i], l);
				at += l;
			}
			s->src[at] = 0;
		}
	}
	UNLOCK();
}

API(void, glCompileShader, (GLuint name))
{
	struct sf_shader *s;

	LOCK();
	s = shader_get(name);
	if (s)
		s->compiled = s->src != NULL;
	UNLOCK();
}

static void shader_unref(GLuint name)
{
	struct sf_shader *s = shader_get(name);

	if (s && --s->refs <= 0 && s->deleted) {
		free(s->src);
		free(s);
		tput(&g_obj, name, NULL);
	}
}

API(void, glDeleteShader, (GLuint name))
{
	struct sf_shader *s;

	LOCK();
	s = shader_get(name);
	if (s) {
		s->deleted = 1;
		s->refs++;
		shader_unref(name);
	}
	UNLOCK();
}

API(GLuint, glCreateProgram, (void))
{
	struct sf_prog *p;
	GLuint n = 0;

	LOCK();
	p = calloc(1, sizeof(*p));
	if (p && !tput(&g_obj, g_next_obj, p)) {
		p->name = g_next_obj;
		p->is_prog = 1;
		n = g_next_obj++;
	} else {
		free(p);
	}
	UNLOCK();
	return n;
}

API(void, glAttachShader, (GLuint prog, GLuint sh))
{
	struct sf_prog *p;
	struct sf_shader *s;

	LOCK();
	p = sf_prog_get(prog);
	s = shader_get(sh);
	if (p && s) {
		if (s->type == GL_VERTEX_SHADER)
			p->vs = sh;
		else
			p->fs = sh;
		s->refs++;
	}
	UNLOCK();
}

API(void, glDetachShader, (GLuint prog, GLuint sh))
{
	struct sf_prog *p;

	LOCK();
	p = sf_prog_get(prog);
	if (p && (p->vs == sh || p->fs == sh)) {
		if (p->vs == sh)
			p->vs = 0;
		else
			p->fs = 0;
		shader_unref(sh);
	}
	UNLOCK();
}

/* glBindAttribLocation before the link: kept by name until then */
#define MAXBIND 16
struct bindloc {
	GLuint prog;
	char name[40];
	GLuint loc;
};
static struct bindloc g_bind[64];
static int g_nbind;

API(void, glBindAttribLocation, (GLuint prog, GLuint loc, const GLchar *name))
{
	int i;

	LOCK();
	for (i = 0; i < g_nbind; i++)
		if (g_bind[i].prog == prog && !strcmp(g_bind[i].name, name))
			break;
	if (i == g_nbind && g_nbind < (int)(sizeof(g_bind) / sizeof(g_bind[0])))
		g_nbind++;
	if (i < g_nbind) {
		g_bind[i].prog = prog;
		snprintf(g_bind[i].name, sizeof(g_bind[i].name), "%s", name);
		g_bind[i].loc = loc;
	}
	UNLOCK();
}

API(void, glLinkProgram, (GLuint prog))
{
	struct sf_prog *p;
	struct sf_shader *vs, *fs;
	int i, k, used[SF_MAXA] = { 0 };

	LOCK();
	p = sf_prog_get(prog);
	vs = p ? shader_get(p->vs) : NULL;
	fs = p ? shader_get(p->fs) : NULL;
	if (p && vs && fs && vs->src && fs->src) {
		sf_prog_parse(p, vs->src, fs->src);
		sf_prog_classify(p, vs->src, fs->src);
		/* attribute locations: bound ones, then the rest in order */
		for (i = 0; i < p->nattr; i++) {
			p->attr_loc[i] = -1;
			for (k = 0; k < g_nbind; k++)
				if (g_bind[k].prog == prog && !strcmp(g_bind[k].name, p->attr[i]) && g_bind[k].loc < SF_MAXA) {
					p->attr_loc[i] = (int)g_bind[k].loc;
					used[g_bind[k].loc] = 1;
				}
		}
		for (i = 0; i < p->nattr; i++)
			if (p->attr_loc[i] < 0)
				for (k = 0; k < SF_MAXA; k++)
					if (!used[k]) {
						p->attr_loc[i] = k;
						used[k] = 1;
						break;
					}
		/* defaults: opacity 1 (Qt sets it, a guess for others) */
		for (i = 0; i < p->nuni; i++)
			if (p->u[i].type == GL_FLOAT_MAT4)
				p->u[i].v[0] = p->u[i].v[5] = p->u[i].v[10] = p->u[i].v[15] = 1;
		p->linked = 1;
	} else if (p) {
		p->linked = 0;
	}
	UNLOCK();
}

API(void, glUseProgram, (GLuint prog)) { LOCK(); if (t_cur) t_cur->prog = prog; UNLOCK(); }
API(void, glValidateProgram, (GLuint prog)) { (void)prog; }

API(void, glDeleteProgram, (GLuint prog))
{
	struct sf_prog *p;

	LOCK();
	p = sf_prog_get(prog);
	if (p) {
		if (p->vs)
			shader_unref(p->vs);
		if (p->fs)
			shader_unref(p->fs);
		free(p);
		tput(&g_obj, prog, NULL);
		if (t_cur && t_cur->prog == prog)
			t_cur->prog = 0;
	}
	UNLOCK();
}

API(void, glGetShaderiv, (GLuint name, GLenum pname, GLint *v))
{
	struct sf_shader *s;

	LOCK();
	s = shader_get(name);
	if (s) {
		switch (pname) {
		case GL_COMPILE_STATUS: *v = s->compiled; break;
		case GL_SHADER_TYPE: *v = (GLint)s->type; break;
		case GL_DELETE_STATUS: *v = s->deleted; break;
		case GL_INFO_LOG_LENGTH: *v = 0; break;
		case GL_SHADER_SOURCE_LENGTH: *v = s->src ? (GLint)strlen(s->src) + 1 : 0; break;
		}
	}
	UNLOCK();
}

API(void, glGetShaderInfoLog, (GLuint name, GLsizei max, GLsizei *len, GLchar *log)) { (void)name; if (len) *len = 0; if (log && max > 0) log[0] = 0; }
API(void, glGetProgramInfoLog, (GLuint name, GLsizei max, GLsizei *len, GLchar *log)) { (void)name; if (len) *len = 0; if (log && max > 0) log[0] = 0; }

API(void, glGetShaderSource, (GLuint name, GLsizei max, GLsizei *len, GLchar *out))
{
	struct sf_shader *s;
	GLsizei n = 0;

	LOCK();
	s = shader_get(name);
	if (s && s->src && out && max > 0) {
		n = (GLsizei)strlen(s->src);
		if (n > max - 1)
			n = max - 1;
		memcpy(out, s->src, (size_t)n);
		out[n] = 0;
	}
	if (len)
		*len = n;
	UNLOCK();
}

API(void, glGetProgramiv, (GLuint prog, GLenum pname, GLint *v))
{
	struct sf_prog *p;

	LOCK();
	p = sf_prog_get(prog);
	if (p) {
		switch (pname) {
		case GL_LINK_STATUS: *v = p->linked; break;
		case GL_VALIDATE_STATUS: *v = 1; break;
		case GL_DELETE_STATUS: *v = p->deleted; break;
		case GL_INFO_LOG_LENGTH: *v = 0; break;
		case GL_ATTACHED_SHADERS: *v = (p->vs != 0) + (p->fs != 0); break;
		case GL_ACTIVE_ATTRIBUTES: *v = p->nattr; break;
		case GL_ACTIVE_UNIFORMS: *v = p->nuni; break;
		case GL_ACTIVE_ATTRIBUTE_MAX_LENGTH: case GL_ACTIVE_UNIFORM_MAX_LENGTH: *v = 40; break;
		}
	}
	UNLOCK();
}

API(GLint, glGetAttribLocation, (GLuint prog, const GLchar *name))
{
	struct sf_prog *p;
	GLint r = -1;
	int i;

	LOCK();
	p = sf_prog_get(prog);
	if (p && p->linked)
		for (i = 0; i < p->nattr; i++)
			if (!strcmp(p->attr[i], name))
				r = p->attr_loc[i];
	UNLOCK();
	return r;
}

API(GLint, glGetUniformLocation, (GLuint prog, const GLchar *name))
{
	struct sf_prog *p;
	GLint r = -1;
	int i;
	size_t n = strlen(name);

	LOCK();
	p = sf_prog_get(prog);
	if (p && p->linked) {
		/* "a[0]" is "a" */
		if (n > 3 && !strcmp(name + n - 3, "[0]"))
			n -= 3;
		for (i = 0; i < p->nuni; i++)
			if (strlen(p->u[i].name) == n && !strncmp(p->u[i].name, name, n))
				r = i;
	}
	UNLOCK();
	return r;
}

API(void, glGetActiveAttrib, (GLuint prog, GLuint i, GLsizei max, GLsizei *len, GLint *size, GLenum *type, GLchar *name))
{
	struct sf_prog *p;

	LOCK();
	p = sf_prog_get(prog);
	if (p && i < (GLuint)p->nattr) {
		if (name && max > 0)
			snprintf(name, (size_t)max, "%s", p->attr[i]);
		if (len)
			*len = name ? (GLsizei)strlen(name) : 0;
		if (size)
			*size = 1;
		if (type)
			*type = GL_FLOAT_VEC4;
	}
	UNLOCK();
}

API(void, glGetActiveUniform, (GLuint prog, GLuint i, GLsizei max, GLsizei *len, GLint *size, GLenum *type, GLchar *name))
{
	struct sf_prog *p;

	LOCK();
	p = sf_prog_get(prog);
	if (p && i < (GLuint)p->nuni) {
		if (name && max > 0)
			snprintf(name, (size_t)max, "%s", p->u[i].name);
		if (len)
			*len = name ? (GLsizei)strlen(name) : 0;
		if (size)
			*size = p->u[i].count;
		if (type)
			*type = p->u[i].type;
	}
	UNLOCK();
}

API(void, glGetAttachedShaders, (GLuint prog, GLsizei max, GLsizei *count, GLuint *sh))
{
	struct sf_prog *p;
	GLsizei n = 0;

	LOCK();
	p = sf_prog_get(prog);
	if (p) {
		if (p->vs && n < max)
			sh[n++] = p->vs;
		if (p->fs && n < max)
			sh[n++] = p->fs;
	}
	if (count)
		*count = n;
	UNLOCK();
}

API(void, glGetShaderPrecisionFormat, (GLenum st, GLenum pt, GLint *range, GLint *prec))
{
	(void)st;
	(void)pt;
	range[0] = 127;
	range[1] = 127;
	*prec = 23;
}

API(void, glReleaseShaderCompiler, (void)) { }
API(void, glShaderBinary, (GLsizei n, const GLuint *s, GLenum f, const GLvoid *b, GLsizei l)) { (void)n; (void)s; (void)f; (void)b; (void)l; sf_set_error(GL_INVALID_ENUM); }

/* ---- uniforms ---- */
static struct sf_uniform *cur_uni(GLint loc)
{
	struct sf_prog *p = t_cur ? sf_prog_get(t_cur->prog) : NULL;

	return p && loc >= 0 && loc < p->nuni ? &p->u[loc] : NULL;
}

static void set_f(GLint loc, int comps, GLsizei count, const GLfloat *v)
{
	struct sf_uniform *u;
	int n;

	LOCK();
	u = cur_uni(loc);
	if (u) {
		n = comps * (count < 1 ? 1 : count);
		if (n > 16)
			n = 16;
		memcpy(u->v, v, (size_t)n * sizeof(float));
	}
	UNLOCK();
}

API(void, glUniform1f, (GLint l, GLfloat a)) { set_f(l, 1, 1, &a); }
API(void, glUniform2f, (GLint l, GLfloat a, GLfloat b)) { GLfloat v[2] = { a, b }; set_f(l, 2, 1, v); }
API(void, glUniform3f, (GLint l, GLfloat a, GLfloat b, GLfloat c)) { GLfloat v[3] = { a, b, c }; set_f(l, 3, 1, v); }
API(void, glUniform4f, (GLint l, GLfloat a, GLfloat b, GLfloat c, GLfloat d)) { GLfloat v[4] = { a, b, c, d }; set_f(l, 4, 1, v); }
API(void, glUniform1fv, (GLint l, GLsizei n, const GLfloat *v)) { set_f(l, 1, n, v); }
API(void, glUniform2fv, (GLint l, GLsizei n, const GLfloat *v)) { set_f(l, 2, n, v); }
API(void, glUniform3fv, (GLint l, GLsizei n, const GLfloat *v)) { set_f(l, 3, n, v); }
API(void, glUniform4fv, (GLint l, GLsizei n, const GLfloat *v)) { set_f(l, 4, n, v); }
API(void, glUniformMatrix2fv, (GLint l, GLsizei n, GLboolean t, const GLfloat *v)) { (void)t; set_f(l, 4, n, v); }
API(void, glUniformMatrix3fv, (GLint l, GLsizei n, GLboolean t, const GLfloat *v)) { (void)t; set_f(l, 9, n, v); }
API(void, glUniformMatrix4fv, (GLint l, GLsizei n, GLboolean t, const GLfloat *v)) { (void)t; set_f(l, 16, n, v); }

static void set_i(GLint loc, int comps, GLsizei count, const GLint *v)
{
	struct sf_uniform *u;
	int k, n;

	LOCK();
	u = cur_uni(loc);
	if (u) {
		u->i = v[0];
		n = comps * (count < 1 ? 1 : count);
		for (k = 0; k < n && k < 16; k++)
			u->v[k] = (float)v[k];
	}
	UNLOCK();
}

API(void, glUniform1i, (GLint l, GLint a)) { set_i(l, 1, 1, &a); }
API(void, glUniform2i, (GLint l, GLint a, GLint b)) { GLint v[2] = { a, b }; set_i(l, 2, 1, v); }
API(void, glUniform3i, (GLint l, GLint a, GLint b, GLint c)) { GLint v[3] = { a, b, c }; set_i(l, 3, 1, v); }
API(void, glUniform4i, (GLint l, GLint a, GLint b, GLint c, GLint d)) { GLint v[4] = { a, b, c, d }; set_i(l, 4, 1, v); }
API(void, glUniform1iv, (GLint l, GLsizei n, const GLint *v)) { set_i(l, 1, n, v); }
API(void, glUniform2iv, (GLint l, GLsizei n, const GLint *v)) { set_i(l, 2, n, v); }
API(void, glUniform3iv, (GLint l, GLsizei n, const GLint *v)) { set_i(l, 3, n, v); }
API(void, glUniform4iv, (GLint l, GLsizei n, const GLint *v)) { set_i(l, 4, n, v); }

API(void, glGetUniformfv, (GLuint prog, GLint loc, GLfloat *v))
{
	struct sf_prog *p;

	LOCK();
	p = sf_prog_get(prog);
	if (p && loc >= 0 && loc < p->nuni)
		memcpy(v, p->u[loc].v, (p->u[loc].type == GL_FLOAT_MAT4 ? 16 : 4) * sizeof(float));
	UNLOCK();
}

API(void, glGetUniformiv, (GLuint prog, GLint loc, GLint *v))
{
	struct sf_prog *p;

	LOCK();
	p = sf_prog_get(prog);
	if (p && loc >= 0 && loc < p->nuni)
		*v = p->u[loc].i;
	UNLOCK();
}

/* ---- vertex attributes ---- */
API(void, glVertexAttribPointer, (GLuint i, GLint size, GLenum type, GLboolean norm, GLsizei stride, const GLvoid *ptr))
{
	LOCK();
	if (t_cur && i < SF_MAXA) {
		struct sf_attrib *a = &t_cur->attr[i];

		a->size = size;
		a->type = type;
		a->normalized = norm;
		a->stride = stride;
		a->ptr = ptr;
		a->buf = t_cur->array_buf;
	}
	UNLOCK();
}

API(void, glEnableVertexAttribArray, (GLuint i)) { LOCK(); if (t_cur && i < SF_MAXA) t_cur->attr[i].enabled = 1; UNLOCK(); }
API(void, glDisableVertexAttribArray, (GLuint i)) { LOCK(); if (t_cur && i < SF_MAXA) t_cur->attr[i].enabled = 0; UNLOCK(); }

static void attr_cur(GLuint i, int n, const GLfloat *v)
{
	int k;

	LOCK();
	if (t_cur && i < SF_MAXA) {
		float *c = t_cur->attr[i].cur;

		c[0] = c[1] = c[2] = 0;
		c[3] = 1;
		for (k = 0; k < n; k++)
			c[k] = v[k];
	}
	UNLOCK();
}

API(void, glVertexAttrib1f, (GLuint i, GLfloat a)) { attr_cur(i, 1, &a); }
API(void, glVertexAttrib2f, (GLuint i, GLfloat a, GLfloat b)) { GLfloat v[2] = { a, b }; attr_cur(i, 2, v); }
API(void, glVertexAttrib3f, (GLuint i, GLfloat a, GLfloat b, GLfloat c)) { GLfloat v[3] = { a, b, c }; attr_cur(i, 3, v); }
API(void, glVertexAttrib4f, (GLuint i, GLfloat a, GLfloat b, GLfloat c, GLfloat d)) { GLfloat v[4] = { a, b, c, d }; attr_cur(i, 4, v); }
API(void, glVertexAttrib1fv, (GLuint i, const GLfloat *v)) { attr_cur(i, 1, v); }
API(void, glVertexAttrib2fv, (GLuint i, const GLfloat *v)) { attr_cur(i, 2, v); }
API(void, glVertexAttrib3fv, (GLuint i, const GLfloat *v)) { attr_cur(i, 3, v); }
API(void, glVertexAttrib4fv, (GLuint i, const GLfloat *v)) { attr_cur(i, 4, v); }

API(void, glGetVertexAttribiv, (GLuint i, GLenum pname, GLint *v))
{
	LOCK();
	if (t_cur && i < SF_MAXA) {
		struct sf_attrib *a = &t_cur->attr[i];

		switch (pname) {
		case GL_VERTEX_ATTRIB_ARRAY_ENABLED: *v = a->enabled; break;
		case GL_VERTEX_ATTRIB_ARRAY_SIZE: *v = a->size ? a->size : 4; break;
		case GL_VERTEX_ATTRIB_ARRAY_STRIDE: *v = a->stride; break;
		case GL_VERTEX_ATTRIB_ARRAY_TYPE: *v = a->type ? (GLint)a->type : GL_FLOAT; break;
		case GL_VERTEX_ATTRIB_ARRAY_NORMALIZED: *v = a->normalized; break;
		case GL_VERTEX_ATTRIB_ARRAY_BUFFER_BINDING: *v = (GLint)a->buf; break;
		case GL_CURRENT_VERTEX_ATTRIB: { int k; for (k = 0; k < 4; k++) v[k] = (GLint)a->cur[k]; break; }
		}
	}
	UNLOCK();
}

API(void, glGetVertexAttribfv, (GLuint i, GLenum pname, GLfloat *v))
{
	LOCK();
	if (t_cur && i < SF_MAXA && pname == GL_CURRENT_VERTEX_ATTRIB)
		memcpy(v, t_cur->attr[i].cur, 4 * sizeof(float));
	UNLOCK();
}

API(void, glGetVertexAttribPointerv, (GLuint i, GLenum pname, GLvoid **p))
{
	(void)pname;
	LOCK();
	*p = t_cur && i < SF_MAXA ? (GLvoid *)t_cur->attr[i].ptr : NULL;
	UNLOCK();
}

/* ---- framebuffer objects and renderbuffers ---- */
API(void, glGenFramebuffers, (GLsizei n, GLuint *names))
{
	int i;

	LOCK();
	for (i = 0; i < n; i++) {
		struct sf_fbo *f = calloc(1, sizeof(*f));

		if (!f || tput(&g_fbo, g_next_fbo, f)) {
			free(f);
			names[i] = 0;
			continue;
		}
		f->name = g_next_fbo;
		f->scale = 1;
		names[i] = g_next_fbo++;
	}
	UNLOCK();
}

API(void, glDeleteFramebuffers, (GLsizei n, const GLuint *names))
{
	int i;

	LOCK();
	for (i = 0; i < n; i++) {
		struct sf_fbo *f = sf_fbo_get(names[i]);
		struct sf_tex *t;

		if (!f)
			continue;
		if (t_cur && t_cur->fbo == names[i]) {
			if (t_cur->frame_open)
				flush_fbo(t_cur);
			glBindFramebuffer(GL_FRAMEBUFFER, 0);
		}
		t = sf_tex_get(f->color_tex);
		if (t && t->fbo == f) {
			/* keep what it drew: the texture lives on */
			sf_tex_gpu(t);
			t->fbo = NULL;
		}
		sf_gmem_free(&f->target);
		free(f);
		tput(&g_fbo, names[i], NULL);
	}
	UNLOCK();
}

static struct sf_fbo *bound_fbo(void)
{
	return t_cur ? sf_fbo_get(t_cur->fbo) : NULL;
}

API(void, glFramebufferTexture2D, (GLenum target, GLenum att, GLenum textarget, GLuint tex, GLint level))
{
	struct sf_fbo *f;

	(void)target;
	(void)textarget;
	(void)level;
	LOCK();
	f = bound_fbo();
	if (f && att == GL_COLOR_ATTACHMENT0) {
		struct sf_tex *t = sf_tex_get(tex);

		f->color_tex = tex;
		f->color_rb = 0;
		f->blit_src = 0;
		if (t) {
			t->fbo = f;
			if (t_cur && t_cur->fbo == f->name) {
				t_cur->sw = t->w;
				t_cur->sh = t->h;
				/* Gecko binds the FBO first, then gives it its texture */
				if (t_cur->scene_target == f->name)
					sf_scene_scale(fbo_scale(t->w, t->h));
			}
		}
	}
	UNLOCK();
}

API(void, glFramebufferRenderbuffer, (GLenum target, GLenum att, GLenum rbt, GLuint rb))
{
	struct sf_fbo *f;

	(void)target;
	(void)rbt;
	LOCK();
	f = bound_fbo();
	if (f) {
		if (att == GL_COLOR_ATTACHMENT0) {
			f->color_rb = rb;
			f->color_tex = 0;
		} else {
			f->depth_rb = rb;
		}
	}
	UNLOCK();
}

API(GLenum, glCheckFramebufferStatus, (GLenum target))
{
	struct sf_fbo *f;
	GLenum r = GL_FRAMEBUFFER_COMPLETE;

	(void)target;
	LOCK();
	f = bound_fbo();
	if (f && !f->color_tex && !f->color_rb)
		r = GL_FRAMEBUFFER_UNSUPPORTED;
	UNLOCK();
	return r;
}

API(void, glGetFramebufferAttachmentParameteriv, (GLenum t, GLenum a, GLenum p, GLint *v)) { (void)t; (void)a; (void)p; *v = 0; }

API(void, glGenRenderbuffers, (GLsizei n, GLuint *names))
{
	int i;

	LOCK();
	for (i = 0; i < n; i++) {
		struct sf_rb *r = calloc(1, sizeof(*r));

		if (!r || tput(&g_rb, g_next_rb, r)) {
			free(r);
			names[i] = 0;
			continue;
		}
		r->name = g_next_rb;
		names[i] = g_next_rb++;
	}
	UNLOCK();
}

API(void, glDeleteRenderbuffers, (GLsizei n, const GLuint *names))
{
	int i;

	LOCK();
	for (i = 0; i < n; i++) {
		struct sf_rb *r = tget(&g_rb, names[i]);

		if (r) {
			free(r);
			tput(&g_rb, names[i], NULL);
		}
	}
	UNLOCK();
}

API(void, glBindRenderbuffer, (GLenum target, GLuint rb)) { (void)target; LOCK(); if (t_cur) t_cur->rb = rb; UNLOCK(); }

API(void, glRenderbufferStorage, (GLenum target, GLenum fmt, GLsizei w, GLsizei h))
{
	struct sf_rb *r;

	(void)target;
	LOCK();
	r = t_cur ? tget(&g_rb, t_cur->rb) : NULL;
	if (r) {
		r->fmt = fmt;
		r->w = w;
		r->h = h;
	}
	UNLOCK();
}

API(void, glGetRenderbufferParameteriv, (GLenum target, GLenum pname, GLint *v))
{
	struct sf_rb *r;

	(void)target;
	LOCK();
	r = t_cur ? tget(&g_rb, t_cur->rb) : NULL;
	if (r)
		*v = pname == GL_RENDERBUFFER_WIDTH ? r->w : pname == GL_RENDERBUFFER_HEIGHT ? r->h :
		     pname == GL_RENDERBUFFER_INTERNAL_FORMAT ? (GLint)r->fmt : 8;
	UNLOCK();
}

/* ---- state ---- */
static int *cap(GLenum c)
{
	if (!t_cur)
		return NULL;
	switch (c) {
	case GL_BLEND: return &t_cur->blend;
	case GL_DEPTH_TEST: return &t_cur->depth_test;
	case GL_SCISSOR_TEST: return &t_cur->scissor_test;
	case GL_CULL_FACE: return &t_cur->cull;
	case GL_STENCIL_TEST: return &t_cur->stencil_test;
	}
	return NULL;
}

API(void, glEnable, (GLenum c))
{
	int *p;

	LOCK();
	p = cap(c);
	if (p)
		*p = 1;
	if (c == GL_STENCIL_TEST) {
		static int said;

		if (!said++)
			sf_log("the stencil test is not done (the MBX has none here): clips are rectangles");
	}
	UNLOCK();
}

API(void, glDisable, (GLenum c)) { int *p; LOCK(); p = cap(c); if (p) *p = 0; UNLOCK(); }
API(GLboolean, glIsEnabled, (GLenum c)) { int *p; GLboolean r; LOCK(); p = cap(c); r = p ? (GLboolean)*p : 0; UNLOCK(); return r; }
API(void, glBlendFunc, (GLenum s, GLenum d)) { LOCK(); if (t_cur) { t_cur->bsrc = s; t_cur->bdst = d; } UNLOCK(); }
API(void, glBlendFuncSeparate, (GLenum s, GLenum d, GLenum sa, GLenum da)) { (void)sa; (void)da; glBlendFunc(s, d); }
API(void, glBlendEquation, (GLenum m)) { (void)m; }
API(void, glBlendEquationSeparate, (GLenum a, GLenum b)) { (void)a; (void)b; }
API(void, glBlendColor, (GLclampf r, GLclampf g, GLclampf b, GLclampf a)) { (void)r; (void)g; (void)b; (void)a; }
API(void, glDepthFunc, (GLenum f)) { LOCK(); if (t_cur) t_cur->depth_func = f; UNLOCK(); }
API(void, glDepthMask, (GLboolean m)) { LOCK(); if (t_cur) t_cur->depth_mask = m; UNLOCK(); }
API(void, glDepthRangef, (GLclampf n, GLclampf f)) { (void)n; (void)f; }
API(void, glClearDepthf, (GLclampf d)) { (void)d; }
API(void, glClearStencil, (GLint s)) { (void)s; }
API(void, glStencilFunc, (GLenum f, GLint r, GLuint m)) { (void)f; (void)r; (void)m; }
API(void, glStencilFuncSeparate, (GLenum fa, GLenum f, GLint r, GLuint m)) { (void)fa; (void)f; (void)r; (void)m; }
API(void, glStencilMask, (GLuint m)) { (void)m; }
API(void, glStencilMaskSeparate, (GLenum f, GLuint m)) { (void)f; (void)m; }
API(void, glStencilOp, (GLenum a, GLenum b, GLenum c)) { (void)a; (void)b; (void)c; }
API(void, glStencilOpSeparate, (GLenum f, GLenum a, GLenum b, GLenum c)) { (void)f; (void)a; (void)b; (void)c; }
API(void, glColorMask, (GLboolean r, GLboolean g, GLboolean b, GLboolean a)) { LOCK(); if (t_cur) { t_cur->cmask[0] = r; t_cur->cmask[1] = g; t_cur->cmask[2] = b; t_cur->cmask[3] = a; } UNLOCK(); }
API(void, glClearColor, (GLclampf r, GLclampf g, GLclampf b, GLclampf a)) { LOCK(); if (t_cur) { t_cur->clear_color[0] = r; t_cur->clear_color[1] = g; t_cur->clear_color[2] = b; t_cur->clear_color[3] = a; } UNLOCK(); }
API(void, glCullFace, (GLenum m)) { LOCK(); if (t_cur) t_cur->cull_face = m; UNLOCK(); }
API(void, glFrontFace, (GLenum m)) { LOCK(); if (t_cur) t_cur->front_face = m; UNLOCK(); }
API(void, glLineWidth, (GLfloat w)) { (void)w; }
API(void, glPolygonOffset, (GLfloat f, GLfloat u)) { (void)f; (void)u; }
API(void, glSampleCoverage, (GLclampf v, GLboolean i)) { (void)v; (void)i; }
API(void, glHint, (GLenum t, GLenum m)) { (void)t; (void)m; }
API(void, glViewport, (GLint x, GLint y, GLsizei w, GLsizei h)) { LOCK(); if (t_cur) { t_cur->vp[0] = x; t_cur->vp[1] = y; t_cur->vp[2] = w; t_cur->vp[3] = h; } UNLOCK(); }
API(void, glScissor, (GLint x, GLint y, GLsizei w, GLsizei h)) { LOCK(); if (t_cur) { t_cur->sc[0] = x; t_cur->sc[1] = y; t_cur->sc[2] = w; t_cur->sc[3] = h; } UNLOCK(); }

API(GLenum, glGetError, (void))
{
	GLenum e = GL_NO_ERROR;

	LOCK();
	if (t_cur) {
		e = t_cur->err;
		t_cur->err = GL_NO_ERROR;
	}
	UNLOCK();
	return e;
}

API(const GLubyte *, glGetString, (GLenum name))
{
	switch (name) {
	case GL_VENDOR: return (const GLubyte *)"OSoniPodNano";
	case GL_RENDERER: return (const GLubyte *)"PowerVR MBX Lite (sfgl)";
	case GL_VERSION: return (const GLubyte *)"OpenGL ES 2.0 sfgl";
	case GL_SHADING_LANGUAGE_VERSION: return (const GLubyte *)"OpenGL ES GLSL ES 1.00";
	case GL_EXTENSIONS: return (const GLubyte *)"";
	}
	return NULL;
}

static void get_ints(GLenum p, GLint *v)
{
	struct sf_ctx *c = t_cur;
	int k;

	switch (p) {
	case GL_MAX_TEXTURE_SIZE: *v = 1024; return;
	case GL_MAX_RENDERBUFFER_SIZE: *v = 512; return;
	case GL_MAX_VIEWPORT_DIMS: v[0] = v[1] = 1024; return;
	case GL_MAX_VERTEX_ATTRIBS: *v = SF_MAXA; return;
	case GL_MAX_TEXTURE_IMAGE_UNITS: case GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS: *v = SF_MAX_UNITS; return;
	case GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS: *v = 0; return;
	case GL_MAX_VERTEX_UNIFORM_VECTORS: *v = 128; return;
	case GL_MAX_FRAGMENT_UNIFORM_VECTORS: *v = 16; return;
	case GL_MAX_VARYING_VECTORS: *v = 8; return;
	case GL_RED_BITS: case GL_GREEN_BITS: case GL_BLUE_BITS: case GL_ALPHA_BITS: *v = 8; return;
	case GL_DEPTH_BITS: *v = 24; return;
	case GL_STENCIL_BITS: *v = 8; return;
	case GL_SUBPIXEL_BITS: *v = 4; return;
	case GL_NUM_COMPRESSED_TEXTURE_FORMATS: case GL_NUM_SHADER_BINARY_FORMATS: *v = 0; return;
	case GL_SHADER_COMPILER: *v = 1; return;
	case GL_IMPLEMENTATION_COLOR_READ_FORMAT: *v = GL_RGBA; return;
	case GL_IMPLEMENTATION_COLOR_READ_TYPE: *v = GL_UNSIGNED_BYTE; return;
	case GL_UNPACK_ALIGNMENT: *v = c ? c->unpack_align : 4; return;
	case GL_PACK_ALIGNMENT: *v = 4; return;
	}
	if (!c) {
		*v = 0;
		return;
	}
	switch (p) {
	case GL_VIEWPORT: for (k = 0; k < 4; k++) v[k] = c->vp[k]; return;
	case GL_SCISSOR_BOX: for (k = 0; k < 4; k++) v[k] = c->sc[k]; return;
	case GL_CURRENT_PROGRAM: *v = (GLint)c->prog; return;
	case GL_ACTIVE_TEXTURE: *v = (GLint)(GL_TEXTURE0 + c->active_unit); return;
	case GL_TEXTURE_BINDING_2D: *v = (GLint)c->bound_tex[c->active_unit]; return;
	case GL_ARRAY_BUFFER_BINDING: *v = (GLint)c->array_buf; return;
	case GL_ELEMENT_ARRAY_BUFFER_BINDING: *v = (GLint)c->elem_buf; return;
	case GL_FRAMEBUFFER_BINDING: *v = (GLint)c->fbo; return;
	case GL_RENDERBUFFER_BINDING: *v = (GLint)c->rb; return;
	case GL_BLEND_SRC: *v = (GLint)c->bsrc; return;
	case GL_BLEND_DST: *v = (GLint)c->bdst; return;
	case GL_DEPTH_FUNC: *v = (GLint)c->depth_func; return;
	case GL_DEPTH_WRITEMASK: *v = c->depth_mask; return;
	case GL_COLOR_WRITEMASK: for (k = 0; k < 4; k++) v[k] = c->cmask[k]; return;
	case GL_BLEND: case GL_DEPTH_TEST: case GL_SCISSOR_TEST: case GL_CULL_FACE: case GL_STENCIL_TEST:
		*v = *cap(p);
		return;
	}
	*v = 0;
}

API(void, glGetIntegerv, (GLenum p, GLint *v)) { LOCK(); get_ints(p, v); UNLOCK(); }

API(void, glGetBooleanv, (GLenum p, GLboolean *v))
{
	GLint i[4] = { 0, 0, 0, 0 };
	int k, n = p == GL_COLOR_WRITEMASK ? 4 : 1;

	LOCK();
	get_ints(p, i);
	UNLOCK();
	for (k = 0; k < n; k++)
		v[k] = i[k] != 0;
}

API(void, glGetFloatv, (GLenum p, GLfloat *v))
{
	GLint i[4] = { 0, 0, 0, 0 };
	int k, n = p == GL_VIEWPORT || p == GL_SCISSOR_BOX || p == GL_COLOR_CLEAR_VALUE ? 4 : 1;

	LOCK();
	if (p == GL_COLOR_CLEAR_VALUE && t_cur) {
		memcpy(v, t_cur->clear_color, 4 * sizeof(float));
		UNLOCK();
		return;
	}
	get_ints(p, i);
	UNLOCK();
	for (k = 0; k < n; k++)
		v[k] = (GLfloat)i[k];
}

/* ---- drawing ---- */
API(void, glClear, (GLbitfield mask)) { LOCK(); sf_clear(mask); UNLOCK(); }
API(void, glDrawArrays, (GLenum mode, GLint first, GLsizei count)) { LOCK(); sf_draw(mode, first, count, 0, 0, NULL); UNLOCK(); }
/* with an element buffer bound, idx is an offset into it (0 is common) */
API(void, glDrawElements, (GLenum mode, GLsizei count, GLenum type, const GLvoid *idx)) { LOCK(); sf_draw(mode, 0, count, 1, type, idx); UNLOCK(); }
API(void, glFlush, (void)) { }
API(void, glFinish, (void)) { LOCK(); if (t_cur && t_cur->scene_target) flush_fbo(t_cur); UNLOCK(); }

API(void, glReadPixels, (GLint x, GLint y, GLsizei w, GLsizei h, GLenum fmt, GLenum type, GLvoid *out))
{
	struct sf_ctx *c = t_cur;
	struct sf_fbo *f;
	int r, k;

	if (w <= 0 || h <= 0 || !out)
		return;
	LOCK();
	memset(out, 0, (size_t)w * (size_t)h * 4);
	f = c && c->fbo ? sf_fbo_get(c->fbo) : NULL;
	if (f && fmt == GL_RGBA && type == GL_UNSIGNED_BYTE) {
		flush_fbo(c);
		if (f->target.bo && x >= 0 && y >= 0 && x + w <= f->w && y + h <= f->h) {
			int stride = ((f->w + 15) & ~15) * 4;

			for (r = 0; r < h; r++) {
				const uint32_t *s = (const uint32_t *)((const uint8_t *)f->target.map + (size_t)(y + r) * stride) + x;
				uint8_t *d = (uint8_t *)out + (size_t)r * w * 4;

				for (k = 0; k < w; k++) {
					uint32_t p = s[k];

					d[4 * k] = (uint8_t)(p >> 16);
					d[4 * k + 1] = (uint8_t)(p >> 8);
					d[4 * k + 2] = (uint8_t)p;
					d[4 * k + 3] = (uint8_t)(p >> 24);
				}
			}
		}
	} else {
		static int said;

		if (!said++)
			sf_log("glReadPixels from the window: black (the screen is the GPU's)");
	}
	UNLOCK();
}
