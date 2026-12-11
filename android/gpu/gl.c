// SPDX-License-Identifier: MIT
/*
 * n7gl's OpenGL ES 1.1: what SurfaceFlinger (Android 4.0 to 4.4) uses, on
 * the GPU. Vertices are transformed and clipped here (SurfaceFlinger draws
 * a few quads a frame), then sent as triangles in pixel coordinates; the
 * GPU does the rest (texture sampling, blending, writing the frame).
 * Textures: glTexImage2D and EGLImages (the windows' buffers), twiddled
 * into GPU memory when they are given. No framebuffer objects, as in
 * Android's own software GL (libagl), so SurfaceFlinger takes the same
 * paths as it does with that.
 */
#include "n7gl.h"

struct n7_tex {
	GLuint name;
	struct n7_gtex g;
	int w, h, valid;
	int min_lin, mag_lin, clamp_s, clamp_t;
	void *image;			/* the EGLImage it holds, NULL if none */
	int crop[4];			/* GL_OES_draw_texture's crop rectangle (texels) */
	int half;			/* kept at half size (no GPU memory for the whole) */
};

struct n7_array {
	int enabled, size, type, stride;
	const void *ptr;
	GLuint buf;			/* a buffer object bound when it was set: ptr is an offset in it */
	const void *eff;		/* where it is now (draw) */
};

/* buffer objects (OpenGL ES 1.1): plain memory, read when drawn */
struct n7_buf {
	GLuint name;
	uint8_t *data;
	int size;
};

#define STACK 8
/* texture unit 1 (glActiveTexture, glClientActiveTexture; any unit but 0
 * counts as 1): its state is kept apart and never drawn (n7gl draws one
 * texture), so a game that sets up a second unit does not change the
 * first. Before, all of it went to unit 0: Angry Birds' engine draws a
 * level's ground with a second unit and keeps its own record of each unit
 * (it binds and enables only when that record differs), so from level 1-2
 * on, the first level with such ground, the ground and the birds were drawn
 * white (the iPod, kit-22; NanoEmu the same) */
struct n7_unit1 {
	int tex2d_on, texext_on, env_mode;
	GLuint bound2d, boundext;
	struct n7_array ta;
	float texc[4];
};

struct n7_ctx {
	float m[4][STACK][16];		/* modelview, projection, texture (unit 0, unit 1) */
	int sp[4], mode;
	int active, client_active;	/* the units glActiveTexture and glClientActiveTexture chose: 0 or 1 */
	struct n7_unit1 u1;
	float color[4], texc[4], clear[4];
	int env_mode;
	/* GL_COMBINE (SurfaceFlinger 4.4): rgb and alpha ops, their sources, the constant */
	int comb_rgb, comb_a, src_rgb[2], src_a[2];
	float env_color[4];
	int blend, bsrc, bdst;
	int scissor_on, sc[4], vp[4];
	int tex2d_on, texext_on;
	GLuint bound2d, boundext;
	struct n7_array va, ca, ta;
	GLuint array_buf, elem_buf;	/* GL_ARRAY_BUFFER, GL_ELEMENT_ARRAY_BUFFER bindings */
	int error, unpack_align, pack_align;
	int w, h;			/* the draw surface */
	int window;			/* it is the window (drawn into Android's frame) */
};

static struct n7_ctx *cur;		/* SurfaceFlinger draws from one thread */
static struct n7_tex **g_tex;
static GLuint g_ntex, g_next_name = 1;
static struct n7_buf **g_buf;
static GLuint g_nbuf, g_next_buf = 1;

static struct n7_buf *buf_get(GLuint name, int create)
{
	struct n7_buf *b;

	if (!name)
		return NULL;
	if (name >= g_nbuf) {
		struct n7_buf **n;
		GLuint k, nn = name + 64;

		if (!create)
			return NULL;
		n = realloc(g_buf, nn * sizeof(*n));
		if (!n)
			return NULL;
		for (k = g_nbuf; k < nn; k++)
			n[k] = NULL;
		g_buf = n;
		g_nbuf = nn;
	}
	if (!g_buf[name] && create) {
		b = calloc(1, sizeof(*b));
		if (!b)
			return NULL;
		b->name = name;
		g_buf[name] = b;
	}
	return g_buf[name];
}

/* where an array is now: its pointer, or its offset in its buffer object */
static const void *array_at(const struct n7_array *a)
{
	struct n7_buf *b;

	if (!a->buf)
		return a->ptr;
	b = buf_get(a->buf, 0);
	if (!b || !b->data || (uintptr_t)a->ptr >= (uintptr_t)b->size)
		return NULL;
	return b->data + (uintptr_t)a->ptr;
}

/* ---- helpers ---- */
static void seterr(int e)
{
	if (cur && !cur->error)
		cur->error = e;
}

static float fx(GLfixed v)
{
	return (float)v * (1.0f / 65536.0f);
}

static void mat_ident(float *m)
{
	int i;

	for (i = 0; i < 16; i++)
		m[i] = (i % 5) == 0 ? 1.0f : 0.0f;
}

static void mat_mul(float *r, const float *a, const float *b)	/* r = a * b */
{
	float t[16];
	int i, j;

	for (i = 0; i < 4; i++)
		for (j = 0; j < 4; j++)
			t[j * 4 + i] = a[i] * b[j * 4] + a[4 + i] * b[j * 4 + 1] +
				       a[8 + i] * b[j * 4 + 2] + a[12 + i] * b[j * 4 + 3];
	memcpy(r, t, sizeof(t));
}

static float *top(void)
{
	return cur->m[cur->mode][cur->sp[cur->mode]];
}

static void mult(const float *b)
{
	float *m = top();

	mat_mul(m, m, b);
}

static int mode_index(GLenum m)
{
	return m == GL_PROJECTION ? 1 : m == GL_TEXTURE ? 2 : 0;
}

static struct n7_tex *tex_get(GLuint name, int create)
{
	if (name >= g_ntex) {
		GLuint n;
		struct n7_tex **p;

		if (!create)
			return NULL;
		n = name + 32;
		p = realloc(g_tex, n * sizeof(*p));
		if (!p)
			return NULL;
		memset(p + g_ntex, 0, (n - g_ntex) * sizeof(*p));
		g_tex = p;
		g_ntex = n;
	}
	if (!g_tex[name] && create) {
		g_tex[name] = calloc(1, sizeof(struct n7_tex));
		if (g_tex[name]) {
			g_tex[name]->name = name;
			g_tex[name]->min_lin = 1;
			g_tex[name]->mag_lin = 1;
		}
	}
	return g_tex[name];
}

static int ilog2_up(int v)
{
	int l = 3;

	while ((1 << l) < v && l < 11)
		l++;
	return l;
}

/* ---- contexts (egl.c) ---- */
struct n7_ctx *n7_ctx_new(void)
{
	struct n7_ctx *c = calloc(1, sizeof(*c));
	int i;

	if (!c)
		return NULL;
	for (i = 0; i < 4; i++)
		mat_ident(c->m[i][0]);
	c->color[0] = c->color[1] = c->color[2] = c->color[3] = 1.0f;
	c->texc[3] = 1.0f;
	c->env_mode = GL_MODULATE;
	c->comb_rgb = c->comb_a = GL_MODULATE;
	c->src_rgb[0] = c->src_a[0] = GL_TEXTURE;
	c->src_rgb[1] = c->src_a[1] = 0x8578;	/* GL_PREVIOUS */
	c->bsrc = GL_ONE;
	c->bdst = GL_ZERO;
	c->unpack_align = c->pack_align = 4;
	c->va.size = 4;
	c->va.type = c->ca.type = c->ta.type = GL_FLOAT;
	c->ca.size = c->ta.size = 4;
	c->u1.texc[3] = 1.0f;
	c->u1.env_mode = GL_MODULATE;
	c->u1.ta.type = GL_FLOAT;
	c->u1.ta.size = 4;
	return c;
}

void n7_ctx_free(struct n7_ctx *c)
{
	if (cur == c)
		cur = NULL;
	free(c);
}

void n7_ctx_bind(struct n7_ctx *c, int w, int h, int first, int window)
{
	cur = c;
	if (!c)
		return;
	c->w = w;
	c->h = h;
	c->window = window;
	if (first) {
		c->vp[0] = c->vp[1] = 0;
		c->vp[2] = w;
		c->vp[3] = h;
		c->sc[0] = c->sc[1] = 0;
		c->sc[2] = w;
		c->sc[3] = h;
	}
}

void n7_frame_done(void)
{
	n7_scene_run(MBX_FB565, 0, 0, 0, 0, 0);
}

/* app mode: the frame into the app window's GPU memory (egl.c copies it on) */
int n7_frame_to(uint32_t bo, uint32_t stride, uint32_t fmt, int w, int h)
{
	return n7_scene_run_big(bo, stride, fmt, w, h);
}

/* ---- vertices ---- */
static void fetch(const struct n7_array *a, int i, float *out, int n, float def3)
{
	const uint8_t *p;
	int k, sz = a->size, es;

	out[0] = out[1] = out[2] = 0.0f;
	out[3] = def3;
	if (!a->eff)
		return;
	es = a->type == GL_FLOAT || a->type == GL_FIXED ? 4 : a->type == GL_SHORT || a->type == GL_UNSIGNED_SHORT ? 2 : 1;
	p = (const uint8_t *)a->eff + i * (a->stride ? a->stride : sz * es);
	for (k = 0; k < sz && k < n; k++) {
		switch (a->type) {
		case GL_FLOAT: out[k] = ((const float *)p)[k]; break;
		case GL_FIXED: out[k] = fx(((const int32_t *)p)[k]); break;
		case GL_SHORT: out[k] = ((const int16_t *)p)[k]; break;
		case GL_UNSIGNED_SHORT: out[k] = ((const uint16_t *)p)[k]; break;
		case GL_BYTE: out[k] = ((const int8_t *)p)[k]; break;
		case GL_UNSIGNED_BYTE: out[k] = p[k] * (1.0f / 255.0f); break;
		}
	}
}

struct cv {	/* a vertex in window coordinates (GL: y up), for clipping */
	float x, y, c[4], u, v;
};

static void lerp(struct cv *o, const struct cv *a, const struct cv *b, float t)
{
	int k;

	o->x = a->x + (b->x - a->x) * t;
	o->y = a->y + (b->y - a->y) * t;
	for (k = 0; k < 4; k++)
		o->c[k] = a->c[k] + (b->c[k] - a->c[k]) * t;
	o->u = a->u + (b->u - a->u) * t;
	o->v = a->v + (b->v - a->v) * t;
}

/* Sutherland-Hodgman against one edge: keep where s * (coord) >= s * lim */
static int clip_edge(struct cv *out, const struct cv *in, int n, int axis, float lim, float s)
{
	int i, m = 0;

	for (i = 0; i < n; i++) {
		const struct cv *a = &in[i], *b = &in[(i + 1) % n];
		float da = s * ((axis ? a->y : a->x) - lim), db = s * ((axis ? b->y : b->x) - lim);

		if (da >= 0)
			out[m++] = *a;
		if ((da >= 0) != (db >= 0))
			lerp(&out[m++], a, b, da / (da - db));
	}
	return m;
}

static uint32_t abgr(const float *c)
{
	uint32_t r[4];
	int k;

	for (k = 0; k < 4; k++) {
		float v = c[k] < 0 ? 0 : c[k] > 1 ? 1 : c[k];

		r[k] = (uint32_t)(v * 255.0f + 0.5f);
	}
	return r[3] << 24 | r[2] << 16 | r[1] << 8 | r[0];
}

/* GL_COMBINE as the GPU's texture x colour: the colour carries what is not
 * the texture (SurfaceFlinger 4.4: rgb texture or texture x constant,
 * alpha texture, constant or texture x constant; a texture's own alpha is
 * taken as 1 where it is replaced, which holds for opaque windows) */
static float comb_src(int src, int k, const float *prim)
{
	if (src == 0x8576)		/* GL_CONSTANT */
		return cur->env_color[k];
	if (src == 0x1702)		/* GL_TEXTURE */
		return 1.0f;
	return prim[k];			/* GL_PRIMARY_COLOR, GL_PREVIOUS */
}

static void combine_color(float *c)
{
	float p[4];
	int k;

	memcpy(p, c, sizeof(p));
	for (k = 0; k < 3; k++)
		c[k] = cur->comb_rgb == GL_MODULATE ? comb_src(cur->src_rgb[0], k, p) * comb_src(cur->src_rgb[1], k, p)
						    : comb_src(cur->src_rgb[0], k, p);
	c[3] = cur->comb_a == GL_MODULATE ? comb_src(cur->src_a[0], 3, p) * comb_src(cur->src_a[1], 3, p)
					  : comb_src(cur->src_a[0], 3, p);
}

static struct n7_tex *active_tex(void)
{
	struct n7_tex *t = NULL;

	if (cur->texext_on)
		t = tex_get(cur->boundext, 0);
	else if (cur->tex2d_on)
		t = tex_get(cur->bound2d, 0);
	return t;
}

/* clip one triangle to the rectangle and add it to the scene */
static void emit_tri(const struct n7_draw *d, const struct cv *t3, const float *rect, int flip_h,
		     struct n7_vtx *outv, int *nout)
{
	struct cv a[12], b[12];
	int n = 3, i;

	memcpy(a, t3, 3 * sizeof(struct cv));
	n = clip_edge(b, a, n, 0, rect[0], 1.0f);
	n = clip_edge(a, b, n, 0, rect[2], -1.0f);
	n = clip_edge(b, a, n, 1, rect[1], 1.0f);
	n = clip_edge(a, b, n, 1, rect[3], -1.0f);
	(void)d;
	for (i = 1; i + 1 < n; i++) {
		const struct cv *p[3] = { &a[0], &a[i], &a[i + 1] };
		int k;

		for (k = 0; k < 3; k++) {
			struct n7_vtx *o = &outv[(*nout)++];

			o->x = p[k]->x;
			o->y = (float)flip_h - p[k]->y;
			o->abgr = abgr(p[k]->c);
			o->u = p[k]->u;
			o->v = p[k]->v;
		}
	}
}

/* A texture kept at half size: a sprite's edges sampled only from texels
 * its full-size picture's own filtering reaches. Bilinear filtering at a
 * sprite's edge takes in the texel just outside it (a game's sheet has a
 * copy of the edge there, a one-texel border). At half size each texel is
 * two full ones, so an edge on an even texel took in the one beyond the
 * border too, where another picture or nothing is: Angry Birds' sky, tiles
 * of 478 texels from texel 502, showed a grey line wherever two tiles met,
 * in every level. So where a triangle's texture coordinates are the corners
 * of a rectangle (a sprite), an edge that would take in a texel the full-size
 * filtering does not is moved in to the middle of the nearest half-size
 * texel made only of texels it does (one full-size texel in); the other
 * edges, and other triangles, are drawn as before. */
static float flr(float x)
{
	int i = (int)x;

	return (float)(x < (float)i ? i - 1 : i);
}

/* the edges of one axis: lo, hi and whether every corner is on one of them */
static int axis_edges(const struct cv *tri, int v_axis, float *lo, float *hi)
{
	int k;

	*lo = *hi = v_axis ? tri[0].v : tri[0].u;
	for (k = 1; k < 3; k++) {
		float x = v_axis ? tri[k].v : tri[k].u;

		*lo = x < *lo ? x : *lo;
		*hi = x > *hi ? x : *hi;
	}
	for (k = 0; k < 3; k++) {
		float x = v_axis ? tri[k].v : tri[k].u;

		if (x != *lo && x != *hi)
			return 0;
	}
	return *hi > *lo;
}

/* lsz: the half-size texture's size (log2) on this axis */
static void inset_axis(struct cv *tri, int v_axis, int lsz, float lo, float hi)
{
	float n = (float)(1 << lsz), a, b, first, last;
	int k;

	/* the full-size texels filtering reaches at lo and hi */
	first = flr(lo * n * 2.0f - 0.5f);
	last = flr(hi * n * 2.0f - 0.5f) + 1.0f;
	/* the half-size texels made only of those, and the middles of the
	 * first and last of them */
	a = (-flr(-first * 0.5f) + 0.5f) / n;
	b = (flr((last - 1.0f) * 0.5f) + 0.5f) / n;
	a = a > lo ? a : lo;
	b = b < hi ? b : hi;
	if (a >= b)
		return;		/* too small to move in */
	for (k = 0; k < 3; k++) {
		float *c = v_axis ? &tri[k].v : &tri[k].u;

		if (*c == lo)
			*c = a;
		else if (*c == hi)
			*c = b;
	}
}

static void inset_half(struct cv *tri, const struct n7_tex *t)
{
	float u0, u1, v0, v1, a, b, n = (float)(2 << t->g.lw);
	static int said;

	if (!axis_edges(tri, 0, &u0, &u1) || !axis_edges(tri, 1, &v0, &v1))
		return;
	inset_axis(tri, 0, t->g.lw, u0, u1);
	inset_axis(tri, 1, t->g.lh, v0, v1);
	/* the first few wide ones in the log, in full-size texels */
	if (said < 3 && (u1 - u0) * n > 64.0f && axis_edges(tri, 0, &a, &b)) {
		said++;
		n7_log(LOG_INFO, "a sprite on a half-size texture (%d wide): texels %.1f to %.1f across, sampled from %.1f to %.1f",
		       2 << t->g.lw, u0 * n, u1 * n, a * n, b * n);
	}
}

#define MAXV 192
static void draw(GLenum mode, int count, const GLuint *idx)
{
	struct n7_draw d;
	struct n7_tex *t;
	float mvp[16], rect[4], *tm;
	struct cv *v;
	struct n7_vtx out[MAXV * 3];
	int i, nout = 0, textured, white;

	if (!cur || !cur->window || count < 3 || !cur->va.enabled)
		return;
	cur->va.eff = array_at(&cur->va);
	cur->ca.eff = array_at(&cur->ca);
	cur->ta.eff = array_at(&cur->ta);
	if (!cur->va.eff)
		return;
	if (mode != GL_TRIANGLES && mode != GL_TRIANGLE_STRIP && mode != GL_TRIANGLE_FAN)
		return;	/* points and lines: SurfaceFlinger draws none */
	v = malloc(count * sizeof(*v));
	if (!v)
		return;
	t = active_tex();
	textured = t && t->valid && t->g.bo;
	white = textured && cur->env_mode == GL_REPLACE;
	mat_mul(mvp, cur->m[1][cur->sp[1]], cur->m[0][cur->sp[0]]);
	tm = cur->m[2][cur->sp[2]];
	for (i = 0; i < count; i++) {
		int n = idx ? (int)idx[i] : i, k;
		float p[4], q[4], c[4], tc[4];

		fetch(&cur->va, n, p, 4, 1.0f);
		if (cur->va.size < 3)
			p[2] = 0.0f;
		for (k = 0; k < 4; k++)
			q[k] = mvp[k] * p[0] + mvp[4 + k] * p[1] + mvp[8 + k] * p[2] + mvp[12 + k] * p[3];
		if (q[3] <= 0.0f)
			q[3] = 1e-6f;
		v[i].x = cur->vp[0] + (q[0] / q[3] + 1.0f) * 0.5f * cur->vp[2];
		v[i].y = cur->vp[1] + (q[1] / q[3] + 1.0f) * 0.5f * cur->vp[3];
		if (cur->ca.enabled && cur->ca.eff)
			fetch(&cur->ca, n, c, 4, 1.0f);
		else
			memcpy(c, cur->color, sizeof(c));
		if (white)
			c[0] = c[1] = c[2] = c[3] = 1.0f;
		else if (textured && cur->env_mode == 0x8570)
			combine_color(c);
		else if (t && !textured)
			c[0] = c[1] = c[2] = 0.0f;	/* a texture with no picture: black */
		memcpy(v[i].c, c, sizeof(c));
		v[i].u = v[i].v = 0.0f;
		if (textured) {
			float s, tt, w;

			if (cur->ta.enabled && cur->ta.eff)
				fetch(&cur->ta, n, tc, 4, 1.0f);
			else
				memcpy(tc, cur->texc, sizeof(tc));
			if (cur->ta.size < 4)
				tc[3] = 1.0f;
			if (cur->ta.size < 3)
				tc[2] = 0.0f;
			s = tm[0] * tc[0] + tm[4] * tc[1] + tm[8] * tc[2] + tm[12] * tc[3];
			tt = tm[1] * tc[0] + tm[5] * tc[1] + tm[9] * tc[2] + tm[13] * tc[3];
			w = tm[3] * tc[0] + tm[7] * tc[1] + tm[11] * tc[2] + tm[15] * tc[3];
			if (w != 0.0f && w != 1.0f) {
				s /= w;
				tt /= w;
			}
			/* the picture fills only part of the power-of-two texture */
			v[i].u = s * (float)t->w / (float)(1 << t->g.lw);
			v[i].v = tt * (float)t->h / (float)(1 << t->g.lh);
		}
	}
	/* where drawing may go (GL window coordinates): viewport, scissor, surface */
	rect[0] = cur->vp[0] > 0 ? cur->vp[0] : 0;
	rect[1] = cur->vp[1] > 0 ? cur->vp[1] : 0;
	rect[2] = cur->vp[0] + cur->vp[2] < cur->w ? cur->vp[0] + cur->vp[2] : cur->w;
	rect[3] = cur->vp[1] + cur->vp[3] < cur->h ? cur->vp[1] + cur->vp[3] : cur->h;
	if (cur->scissor_on) {
		if (cur->sc[0] > rect[0]) rect[0] = cur->sc[0];
		if (cur->sc[1] > rect[1]) rect[1] = cur->sc[1];
		if (cur->sc[0] + cur->sc[2] < rect[2]) rect[2] = cur->sc[0] + cur->sc[2];
		if (cur->sc[1] + cur->sc[3] < rect[3]) rect[3] = cur->sc[1] + cur->sc[3];
	}
	if (rect[2] <= rect[0] || rect[3] <= rect[1]) {
		free(v);
		return;
	}
	memset(&d, 0, sizeof(d));
	d.isp = n7_isp(cur->blend, cur->bsrc, cur->bdst, textured);
	if (textured) {
		d.tex = &t->g;
		d.linear = t->min_lin || t->mag_lin;
		d.clamp_s = t->clamp_s;
		d.clamp_t = t->clamp_t;
	}
	for (i = 0; i + 2 < count; ) {
		struct cv tri[3];

		if (mode == GL_TRIANGLES) {
			tri[0] = v[i]; tri[1] = v[i + 1]; tri[2] = v[i + 2];
			i += 3;
		} else if (mode == GL_TRIANGLE_FAN) {
			tri[0] = v[0]; tri[1] = v[i + 1]; tri[2] = v[i + 2];
			i++;
		} else {
			if (i & 1) { tri[0] = v[i + 1]; tri[1] = v[i]; tri[2] = v[i + 2]; }
			else { tri[0] = v[i]; tri[1] = v[i + 1]; tri[2] = v[i + 2]; }
			i++;
		}
		if (textured && t->half)
			inset_half(tri, t);
		emit_tri(&d, tri, rect, cur->h, out, &nout);
		if (nout + 30 > (int)(sizeof(out) / sizeof(out[0]))) {
			n7_scene_tris(&d, out, nout / 3);
			nout = 0;
		}
	}
	if (nout)
		n7_scene_tris(&d, out, nout / 3);
	free(v);
}

/* ---- GL entry points ---- */
void n7i_glDrawArrays(GLenum mode, GLint first, GLsizei count)
{
	GLuint sidx[MAXV], *idx = count <= MAXV ? sidx : malloc((size_t)count * sizeof(GLuint));
	int i;

	if (!idx || count <= 0)
		return;
	for (i = 0; i < count; i++)
		idx[i] = (GLuint)(first + i);
	draw(mode, count, idx);
	if (idx != sidx)
		free(idx);
}

void n7i_glDrawElements(GLenum mode, GLsizei count, GLenum type, const GLvoid *indices)
{
	GLuint sidx[MAXV], *idx = count <= MAXV ? sidx : malloc((size_t)count * sizeof(GLuint));
	int i;

	if (cur && cur->elem_buf) {
		/* the indices from the bound element buffer, at that offset */
		struct n7_buf *b = buf_get(cur->elem_buf, 0);
		size_t isz = type == GL_UNSIGNED_BYTE ? 1 : 2;

		if (!b || !b->data || (uintptr_t)indices + (size_t)count * isz > (size_t)b->size) {
			if (idx != sidx)
				free(idx);
			return;
		}
		indices = b->data + (uintptr_t)indices;
	}
	if (!idx || count <= 0 || !indices)
		return;
	for (i = 0; i < count; i++)
		idx[i] = type == GL_UNSIGNED_BYTE ? ((const uint8_t *)indices)[i] : ((const uint16_t *)indices)[i];
	draw(mode, count, idx);
	if (idx != sidx)
		free(idx);
}

/* GL_OES_draw_texture: the bound texture's crop rectangle drawn at window
 * (x, y), w x h pixels: no matrices and no viewport, the scissor kept */
static void draw_tex(float x, float y, float w, float h)
{
	struct n7_tex *t;
	struct n7_draw d;
	struct cv q[4], tri[3];
	struct n7_vtx out[24];
	float rect[4], c[4], u0, v0, u1, v1, su, sv;
	int nout = 0, k;

	if (!cur || !cur->window || w <= 0 || h <= 0)
		return;
	t = active_tex();
	if (!t || !t->valid || !t->g.bo)
		return;
	su = 1.0f / (float)(1 << t->g.lw);
	sv = 1.0f / (float)(1 << t->g.lh);
	if (t->half) {
		su *= 0.5f;
		sv *= 0.5f;
	}
	u0 = (float)t->crop[0] * su;
	v0 = (float)t->crop[1] * sv;
	u1 = (float)(t->crop[0] + t->crop[2]) * su;
	v1 = (float)(t->crop[1] + t->crop[3]) * sv;
	memcpy(c, cur->color, sizeof(c));
	if (cur->env_mode == GL_REPLACE)
		c[0] = c[1] = c[2] = c[3] = 1.0f;
	else if (cur->env_mode == 0x8570)
		combine_color(c);
	for (k = 0; k < 4; k++) {
		q[k].x = k == 1 || k == 2 ? x + w : x;
		q[k].y = k >= 2 ? y + h : y;
		q[k].u = k == 1 || k == 2 ? u1 : u0;
		q[k].v = k >= 2 ? v1 : v0;
		memcpy(q[k].c, c, sizeof(c));
	}
	rect[0] = 0;
	rect[1] = 0;
	rect[2] = (float)cur->w;
	rect[3] = (float)cur->h;
	if (cur->scissor_on) {
		if (cur->sc[0] > rect[0]) rect[0] = (float)cur->sc[0];
		if (cur->sc[1] > rect[1]) rect[1] = (float)cur->sc[1];
		if (cur->sc[0] + cur->sc[2] < rect[2]) rect[2] = (float)(cur->sc[0] + cur->sc[2]);
		if (cur->sc[1] + cur->sc[3] < rect[3]) rect[3] = (float)(cur->sc[1] + cur->sc[3]);
	}
	if (rect[2] <= rect[0] || rect[3] <= rect[1])
		return;
	memset(&d, 0, sizeof(d));
	d.isp = n7_isp(cur->blend, cur->bsrc, cur->bdst, 1);
	d.tex = &t->g;
	d.linear = t->min_lin || t->mag_lin;
	d.clamp_s = t->clamp_s;
	d.clamp_t = t->clamp_t;
	tri[0] = q[0]; tri[1] = q[1]; tri[2] = q[2];
	emit_tri(&d, tri, rect, cur->h, out, &nout);
	tri[0] = q[0]; tri[1] = q[2]; tri[2] = q[3];
	emit_tri(&d, tri, rect, cur->h, out, &nout);
	if (nout)
		n7_scene_tris(&d, out, nout / 3);
}
void n7i_glDrawTexfOES(GLfloat x, GLfloat y, GLfloat z, GLfloat w, GLfloat h) { (void)z; draw_tex(x, y, w, h); }
void n7i_glDrawTexiOES(GLint x, GLint y, GLint z, GLint w, GLint h) { (void)z; draw_tex((float)x, (float)y, (float)w, (float)h); }
void n7i_glDrawTexsOES(GLshort x, GLshort y, GLshort z, GLshort w, GLshort h) { (void)z; draw_tex(x, y, w, h); }
void n7i_glDrawTexxOES(GLfixed x, GLfixed y, GLfixed z, GLfixed w, GLfixed h) { (void)z; draw_tex(fx(x), fx(y), fx(w), fx(h)); }
void n7i_glDrawTexfvOES(const GLfloat *v) { draw_tex(v[0], v[1], v[3], v[4]); }
void n7i_glDrawTexivOES(const GLint *v) { draw_tex((float)v[0], (float)v[1], (float)v[3], (float)v[4]); }
void n7i_glDrawTexsvOES(const GLshort *v) { draw_tex(v[0], v[1], v[3], v[4]); }
void n7i_glDrawTexxvOES(const GLfixed *v) { draw_tex(fx(v[0]), fx(v[1]), fx(v[3]), fx(v[4])); }

void n7i_glClear(GLbitfield mask)
{
	struct n7_draw d;
	struct n7_vtx q[6];
	float x0 = 0, y0 = 0, x1, y1;
	uint32_t c;
	int i;

	if (!cur || !cur->window || !(mask & GL_COLOR_BUFFER_BIT))
		return;
	x1 = (float)cur->w;
	y1 = (float)cur->h;
	if (cur->scissor_on) {
		if (cur->sc[0] > x0) x0 = (float)cur->sc[0];
		if (cur->sc[1] > y0) y0 = (float)cur->sc[1];
		if (cur->sc[0] + cur->sc[2] < x1) x1 = (float)(cur->sc[0] + cur->sc[2]);
		if (cur->sc[1] + cur->sc[3] < y1) y1 = (float)(cur->sc[1] + cur->sc[3]);
	}
	if (x1 <= x0 || y1 <= y0)
		return;
	memset(&d, 0, sizeof(d));
	d.isp = n7_isp(0, GL_ONE, GL_ZERO, 0);
	c = abgr(cur->clear);
	/* y down for the GPU */
	{
		float t = (float)cur->h - y1, b = (float)cur->h - y0;
		const float xy[6][2] = { { x0, t }, { x1, t }, { x0, b }, { x1, t }, { x1, b }, { x0, b } };

		for (i = 0; i < 6; i++) {
			q[i].x = xy[i][0];
			q[i].y = xy[i][1];
			q[i].abgr = c;
			q[i].u = q[i].v = 0;
		}
	}
	n7_scene_tris(&d, q, 2);
}

void n7i_glClearColor(GLclampf r, GLclampf g, GLclampf b, GLclampf a)
{
	if (cur) {
		cur->clear[0] = r; cur->clear[1] = g; cur->clear[2] = b; cur->clear[3] = a;
	}
}
void n7i_glClearColorx(GLclampx r, GLclampx g, GLclampx b, GLclampx a) { n7i_glClearColor(fx(r), fx(g), fx(b), fx(a)); }
void n7i_glColor4f(GLfloat r, GLfloat g, GLfloat b, GLfloat a)
{
	if (cur) {
		cur->color[0] = r; cur->color[1] = g; cur->color[2] = b; cur->color[3] = a;
	}
}
void n7i_glColor4x(GLfixed r, GLfixed g, GLfixed b, GLfixed a) { n7i_glColor4f(fx(r), fx(g), fx(b), fx(a)); }
void n7i_glMultiTexCoord4f(GLenum target, GLfloat s, GLfloat t, GLfloat r, GLfloat q)
{
	float *c;

	if (!cur)
		return;
	c = target == GL_TEXTURE0 ? cur->texc : cur->u1.texc;
	c[0] = s; c[1] = t; c[2] = r; c[3] = q;
}
void n7i_glMultiTexCoord4x(GLenum target, GLfixed s, GLfixed t, GLfixed r, GLfixed q) { n7i_glMultiTexCoord4f(target, fx(s), fx(t), fx(r), fx(q)); }

static void set_cap(GLenum cap, int on)
{
	if (!cur)
		return;
	switch (cap) {
	case GL_BLEND: cur->blend = on; break;
	case GL_SCISSOR_TEST: cur->scissor_on = on; break;
	case GL_TEXTURE_2D: *(cur->active ? &cur->u1.tex2d_on : &cur->tex2d_on) = on; break;
	case GL_TEXTURE_EXTERNAL_OES: *(cur->active ? &cur->u1.texext_on : &cur->texext_on) = on; break;
	default: break;		/* dither, depth, culling...: nothing to do for 2D quads */
	}
}
void n7i_glEnable(GLenum cap) { set_cap(cap, 1); }
void n7i_glDisable(GLenum cap) { set_cap(cap, 0); }

static struct n7_array *client(GLenum a)
{
	if (!cur)
		return NULL;
	return a == GL_VERTEX_ARRAY ? &cur->va : a == GL_COLOR_ARRAY ? &cur->ca :
	       a == GL_TEXTURE_COORD_ARRAY ? (cur->client_active ? &cur->u1.ta : &cur->ta) : NULL;
}
void n7i_glEnableClientState(GLenum a) { struct n7_array *p = client(a); if (p) p->enabled = 1; }
void n7i_glDisableClientState(GLenum a) { struct n7_array *p = client(a); if (p) p->enabled = 0; }
static void set_array(struct n7_array *a, GLint size, GLenum type, GLsizei stride, const GLvoid *ptr)
{
	a->size = size;
	a->type = (int)type;
	a->stride = stride;
	a->ptr = ptr;
	a->buf = cur ? cur->array_buf : 0;
}

void n7i_glGenBuffers(GLsizei n, GLuint *names)
{
	int i;

	for (i = 0; i < n; i++) {
		while (buf_get(g_next_buf, 0))
			g_next_buf++;
		names[i] = buf_get(g_next_buf, 1) ? g_next_buf++ : 0;
	}
}

void n7i_glDeleteBuffers(GLsizei n, const GLuint *names)
{
	int i;

	for (i = 0; i < n; i++) {
		struct n7_buf *b = buf_get(names[i], 0);

		if (!b)
			continue;
		if (cur && cur->array_buf == names[i])
			cur->array_buf = 0;
		if (cur && cur->elem_buf == names[i])
			cur->elem_buf = 0;
		free(b->data);
		free(b);
		g_buf[names[i]] = NULL;
	}
}

void n7i_glBindBuffer(GLenum target, GLuint name)
{
	if (!cur)
		return;
	if (name)
		buf_get(name, 1);
	if (target == 0x8892)		/* GL_ARRAY_BUFFER */
		cur->array_buf = name;
	else if (target == 0x8893)	/* GL_ELEMENT_ARRAY_BUFFER */
		cur->elem_buf = name;
}

static struct n7_buf *bound_buf(GLenum target)
{
	if (!cur)
		return NULL;
	return buf_get(target == 0x8893 ? cur->elem_buf : target == 0x8892 ? cur->array_buf : 0, 0);
}

void n7i_glBufferData(GLenum target, GLsizeiptr size, const GLvoid *data, GLenum usage)
{
	struct n7_buf *b = bound_buf(target);
	uint8_t *p;

	(void)usage;
	if (!b || size < 0) {
		seterr(GL_INVALID_OPERATION);
		return;
	}
	p = size ? malloc((size_t)size) : NULL;
	if (size && !p) {
		seterr(GL_OUT_OF_MEMORY);
		return;
	}
	if (p && data)
		memcpy(p, data, (size_t)size);
	free(b->data);
	b->data = p;
	b->size = size;
}

void n7i_glBufferSubData(GLenum target, GLintptr off, GLsizeiptr size, const GLvoid *data)
{
	struct n7_buf *b = bound_buf(target);

	if (!b || off < 0 || size < 0 || off + size > b->size || !data) {
		seterr(GL_INVALID_VALUE);
		return;
	}
	memcpy(b->data + off, data, (size_t)size);
}
void n7i_glVertexPointer(GLint size, GLenum type, GLsizei stride, const GLvoid *ptr) { if (cur) set_array(&cur->va, size, type, stride, ptr); }
void n7i_glColorPointer(GLint size, GLenum type, GLsizei stride, const GLvoid *ptr) { if (cur) set_array(&cur->ca, size, type, stride, ptr); }
void n7i_glTexCoordPointer(GLint size, GLenum type, GLsizei stride, const GLvoid *ptr) { if (cur) set_array(client(GL_TEXTURE_COORD_ARRAY), size, type, stride, ptr); }

void n7i_glBlendFunc(GLenum s, GLenum d)
{
	if (cur) {
		cur->bsrc = (int)s;
		cur->bdst = (int)d;
	}
}

void n7i_glScissor(GLint x, GLint y, GLsizei w, GLsizei h)
{
	if (cur) {
		cur->sc[0] = x; cur->sc[1] = y; cur->sc[2] = w; cur->sc[3] = h;
	}
}
void n7i_glViewport(GLint x, GLint y, GLsizei w, GLsizei h)
{
	if (cur) {
		cur->vp[0] = x; cur->vp[1] = y; cur->vp[2] = w; cur->vp[3] = h;
	}
}

/* matrices */
void n7i_glMatrixMode(GLenum m) { if (cur) cur->mode = mode_index(m) == 2 ? 2 + cur->active : mode_index(m); }
void n7i_glLoadIdentity(void) { if (cur) mat_ident(top()); }
void n7i_glLoadMatrixf(const GLfloat *m) { if (cur) memcpy(top(), m, 16 * sizeof(float)); }
void n7i_glLoadMatrixx(const GLfixed *m) { int i; if (cur) for (i = 0; i < 16; i++) top()[i] = fx(m[i]); }
void n7i_glMultMatrixf(const GLfloat *m) { if (cur) mult(m); }
void n7i_glMultMatrixx(const GLfixed *m) { float f[16]; int i; for (i = 0; i < 16; i++) f[i] = fx(m[i]); n7i_glMultMatrixf(f); }
void n7i_glPushMatrix(void)
{
	int k;

	if (!cur)
		return;
	k = cur->mode;
	if (cur->sp[k] + 1 >= STACK) {
		seterr(GL_STACK_OVERFLOW);
		return;
	}
	memcpy(cur->m[k][cur->sp[k] + 1], cur->m[k][cur->sp[k]], 16 * sizeof(float));
	cur->sp[k]++;
}
void n7i_glPopMatrix(void)
{
	if (!cur)
		return;
	if (!cur->sp[cur->mode]) {
		seterr(GL_STACK_UNDERFLOW);
		return;
	}
	cur->sp[cur->mode]--;
}
void n7i_glOrthof(GLfloat l, GLfloat r, GLfloat b, GLfloat t, GLfloat n, GLfloat f)
{
	float m[16];

	if (!cur || l == r || b == t || n == f)
		return;
	mat_ident(m);
	m[0] = 2.0f / (r - l);
	m[5] = 2.0f / (t - b);
	m[10] = -2.0f / (f - n);
	m[12] = -(r + l) / (r - l);
	m[13] = -(t + b) / (t - b);
	m[14] = -(f + n) / (f - n);
	mult(m);
}
void n7i_glOrthox(GLfixed l, GLfixed r, GLfixed b, GLfixed t, GLfixed n, GLfixed f) { n7i_glOrthof(fx(l), fx(r), fx(b), fx(t), fx(n), fx(f)); }
void n7i_glFrustumf(GLfloat l, GLfloat r, GLfloat b, GLfloat t, GLfloat n, GLfloat f)
{
	float m[16];

	if (!cur || l == r || b == t || n == f)
		return;
	memset(m, 0, sizeof(m));
	m[0] = 2 * n / (r - l);
	m[5] = 2 * n / (t - b);
	m[8] = (r + l) / (r - l);
	m[9] = (t + b) / (t - b);
	m[10] = -(f + n) / (f - n);
	m[11] = -1;
	m[14] = -2 * f * n / (f - n);
	mult(m);
}
void n7i_glFrustumx(GLfixed l, GLfixed r, GLfixed b, GLfixed t, GLfixed n, GLfixed f) { n7i_glFrustumf(fx(l), fx(r), fx(b), fx(t), fx(n), fx(f)); }
void n7i_glTranslatef(GLfloat x, GLfloat y, GLfloat z)
{
	float m[16];

	mat_ident(m);
	m[12] = x; m[13] = y; m[14] = z;
	if (cur)
		mult(m);
}
void n7i_glTranslatex(GLfixed x, GLfixed y, GLfixed z) { n7i_glTranslatef(fx(x), fx(y), fx(z)); }
void n7i_glScalef(GLfloat x, GLfloat y, GLfloat z)
{
	float m[16];

	mat_ident(m);
	m[0] = x; m[5] = y; m[10] = z;
	if (cur)
		mult(m);
}
void n7i_glScalex(GLfixed x, GLfixed y, GLfixed z) { n7i_glScalef(fx(x), fx(y), fx(z)); }
float sinf(float);
float cosf(float);
float sqrtf(float);
void n7i_glRotatef(GLfloat a, GLfloat x, GLfloat y, GLfloat z)
{
	float m[16], r = a * 3.14159265f / 180.0f, c = cosf(r), s = sinf(r), l = sqrtf(x * x + y * y + z * z);

	if (!cur || l == 0)
		return;
	x /= l; y /= l; z /= l;
	mat_ident(m);
	m[0] = x * x * (1 - c) + c;     m[4] = x * y * (1 - c) - z * s; m[8] = x * z * (1 - c) + y * s;
	m[1] = y * x * (1 - c) + z * s; m[5] = y * y * (1 - c) + c;     m[9] = y * z * (1 - c) - x * s;
	m[2] = x * z * (1 - c) - y * s; m[6] = y * z * (1 - c) + x * s; m[10] = z * z * (1 - c) + c;
	mult(m);
}
void n7i_glRotatex(GLfixed a, GLfixed x, GLfixed y, GLfixed z) { n7i_glRotatef(fx(a), fx(x), fx(y), fx(z)); }

/* textures */
void n7i_glGenTextures(GLsizei n, GLuint *names)
{
	int i;

	for (i = 0; i < n; i++)
		names[i] = g_next_name++;
}

static void tex_release(struct n7_tex *t)
{
	n7_gtex_free(&t->g);
	if (t->image)
		n7_image_ref(t->image, 0);
	t->image = NULL;
	t->valid = 0;
}

void n7i_glDeleteTextures(GLsizei n, const GLuint *names)
{
	int i;

	for (i = 0; i < n; i++) {
		struct n7_tex *t = tex_get(names[i], 0);

		if (!t || !names[i])
			continue;
		tex_release(t);
		free(t);
		g_tex[names[i]] = NULL;
		if (cur && cur->bound2d == names[i])
			cur->bound2d = 0;
		if (cur && cur->boundext == names[i])
			cur->boundext = 0;
		if (cur && cur->u1.bound2d == names[i])
			cur->u1.bound2d = 0;
		if (cur && cur->u1.boundext == names[i])
			cur->u1.boundext = 0;
	}
}

void n7i_glBindTexture(GLenum target, GLuint name)
{
	struct n7_tex *t;

	if (!cur)
		return;
	t = tex_get(name, 0);
	if (!t && (t = tex_get(name, 1)) && target == GL_TEXTURE_EXTERNAL_OES)
		t->clamp_s = t->clamp_t = 1;	/* external textures clamp (GL_OES_EGL_image_external) */
	if (target == GL_TEXTURE_EXTERNAL_OES)
		*(cur->active ? &cur->u1.boundext : &cur->boundext) = name;
	else
		*(cur->active ? &cur->u1.bound2d : &cur->bound2d) = name;
}

static struct n7_tex *bound(GLenum target)
{
	if (!cur)
		return NULL;
	if (cur->active)
		return tex_get(target == GL_TEXTURE_EXTERNAL_OES ? cur->u1.boundext : cur->u1.bound2d, 1);
	return tex_get(target == GL_TEXTURE_EXTERNAL_OES ? cur->boundext : cur->bound2d, 1);
}

static void tex_param(GLenum target, GLenum p, int v)
{
	struct n7_tex *t = bound(target);

	if (!t)
		return;
	switch (p) {
	case GL_TEXTURE_MIN_FILTER: t->min_lin = v == GL_LINEAR || v == GL_LINEAR_MIPMAP_NEAREST || v == GL_LINEAR_MIPMAP_LINEAR; break;
	case GL_TEXTURE_MAG_FILTER: t->mag_lin = v == GL_LINEAR; break;
	case GL_TEXTURE_WRAP_S: t->clamp_s = v == GL_CLAMP_TO_EDGE; break;
	case GL_TEXTURE_WRAP_T: t->clamp_t = v == GL_CLAMP_TO_EDGE; break;
	}
}
void n7i_glTexParameteri(GLenum target, GLenum p, GLint v) { tex_param(target, p, v); }
void n7i_glTexParameterx(GLenum target, GLenum p, GLfixed v) { tex_param(target, p, v); }
void n7i_glTexParameterf(GLenum target, GLenum p, GLfloat v) { tex_param(target, p, (int)v); }
void n7i_glTexParameteriv(GLenum target, GLenum p, const GLint *v)
{
	struct n7_tex *t;

	if (p == 0x8B9D) {	/* GL_TEXTURE_CROP_RECT_OES (GL_OES_draw_texture) */
		if ((t = bound(target)) != NULL)
			memcpy(t->crop, v, sizeof(t->crop));
		return;
	}
	tex_param(target, p, v[0]);
}

static void tex_env(GLenum target, GLenum p, int v)
{
	if (!cur || target != GL_TEXTURE_ENV)
		return;
	if (cur->active) {
		if (p == GL_TEXTURE_ENV_MODE)
			cur->u1.env_mode = v;
		return;
	}
	switch (p) {
	case GL_TEXTURE_ENV_MODE: cur->env_mode = v; break;
	case 0x8571: cur->comb_rgb = v; break;		/* GL_COMBINE_RGB */
	case 0x8572: cur->comb_a = v; break;		/* GL_COMBINE_ALPHA */
	case 0x8580: cur->src_rgb[0] = v; break;	/* GL_SRC0_RGB */
	case 0x8581: cur->src_rgb[1] = v; break;
	case 0x8588: cur->src_a[0] = v; break;		/* GL_SRC0_ALPHA */
	case 0x8589: cur->src_a[1] = v; break;
	}
}
static void env_color(GLenum t, GLenum p, const float *v)
{
	if (cur && !cur->active && t == GL_TEXTURE_ENV && p == GL_TEXTURE_ENV_COLOR)
		memcpy(cur->env_color, v, sizeof(cur->env_color));
}
void n7i_glTexEnvi(GLenum t, GLenum p, GLint v) { tex_env(t, p, v); }
void n7i_glTexEnvx(GLenum t, GLenum p, GLfixed v) { tex_env(t, p, v); }
void n7i_glTexEnvf(GLenum t, GLenum p, GLfloat v) { tex_env(t, p, (int)v); }
void n7i_glTexEnvfv(GLenum t, GLenum p, const GLfloat *v)
{
	if (p == GL_TEXTURE_ENV_COLOR)
		env_color(t, p, v);
	else
		tex_env(t, p, (int)v[0]);
}
void n7i_glTexEnvxv(GLenum t, GLenum p, const GLfixed *v)
{
	float f[4];
	int k;

	if (p == GL_TEXTURE_ENV_COLOR) {
		for (k = 0; k < 4; k++)
			f[k] = fx(v[k]);
		env_color(t, p, f);
	} else {
		tex_env(t, p, v[0]);
	}
}

static int gl_fmt(GLenum format, GLenum type, int *bpp)
{
	*bpp = 4;
	if (type == GL_UNSIGNED_BYTE) {
		switch (format) {
		case GL_RGBA: return HAL_PIXEL_FORMAT_RGBA_8888;
		case GL_BGRA_EXT: return HAL_PIXEL_FORMAT_BGRA_8888;
		case GL_RGB: *bpp = 3; return HAL_PIXEL_FORMAT_RGB_888;
		case GL_LUMINANCE: *bpp = 1; return 0x101;
		case GL_ALPHA: *bpp = 1; return 0x102;
		case GL_LUMINANCE_ALPHA: *bpp = 2; return 0x103;
		}
		return -1;
	}
	*bpp = 2;
	if (type == GL_UNSIGNED_SHORT_5_6_5 && format == GL_RGB)
		return HAL_PIXEL_FORMAT_RGB_565;
	if (type == GL_UNSIGNED_SHORT_4_4_4_4 && format == GL_RGBA)
		return HAL_PIXEL_FORMAT_RGBA_4444;
	if (type == GL_UNSIGNED_SHORT_5_5_5_1 && format == GL_RGBA)
		return HAL_PIXEL_FORMAT_RGBA_5551;
	return -1;
}

void n7i_glPixelStorei(GLenum p, GLint v)
{
	if (!cur)
		return;
	if (p == GL_UNPACK_ALIGNMENT)
		cur->unpack_align = v;
	else if (p == GL_PACK_ALIGNMENT)
		cur->pack_align = v;
}

/* a picture (or part of one) at half size, 2 x 2 texels averaged, in the
 * format the twiddler takes as *ohal: GL's RGBA_4444 or RGB_565 for a
 * 16-bit texture (half the memory a game's load needs at once), else
 * 0xAARRGGBB words (BGRA_8888); NULL if no memory */
static void *halve(const void *pixels, int w, int h, int row, int hal, int tfmt, int *ow, int *oh, int *ohal)
{
	int x, y, w2 = (w + 1) / 2, h2 = (h + 1) / 2, k, b16 = tfmt == 0x09 || tfmt == 0x05;
	uint32_t *o = malloc((size_t)w2 * h2 * (b16 ? 2 : 4));
	uint16_t *o16 = (uint16_t *)o;

	if (!o)
		return NULL;
	for (y = 0; y < h2; y++) {
		const uint8_t *r0 = (const uint8_t *)pixels + (size_t)(2 * y) * row;
		const uint8_t *r1 = 2 * y + 1 < h ? r0 + row : r0;

		for (x = 0; x < w2; x++) {
			int x1 = 2 * x + 1 < w ? 2 * x + 1 : 2 * x;
			uint32_t p[4] = { n7_px32(r0, 2 * x, hal), n7_px32(r0, x1, hal), n7_px32(r1, 2 * x, hal), n7_px32(r1, x1, hal) };
			uint32_t v = 0;

			for (k = 0; k < 32; k += 8)
				v |= ((((p[0] >> k) & 0xff) + ((p[1] >> k) & 0xff) + ((p[2] >> k) & 0xff) + ((p[3] >> k) & 0xff) + 2) >> 2) << k;
			if (tfmt == 0x09)	/* R G B A nibbles */
				o16[(size_t)y * w2 + x] = (uint16_t)((v >> 8 & 0xf000u) | (v >> 4 & 0x0f00u) | (v & 0x00f0u) | (v >> 28));
			else if (tfmt == 0x05)
				o16[(size_t)y * w2 + x] = (uint16_t)((v >> 8 & 0xf800u) | (v >> 5 & 0x07e0u) | (v >> 3 & 0x001fu));
			else
				o[(size_t)y * w2 + x] = v;
		}
	}
	*ow = w2;
	*oh = h2;
	*ohal = tfmt == 0x09 ? HAL_PIXEL_FORMAT_RGBA_4444 : tfmt == 0x05 ? HAL_PIXEL_FORMAT_RGB_565 : HAL_PIXEL_FORMAT_BGRA_8888;
	return o;
}

/* the texture in GPU memory: 16 bits where the picture is (4-4-4-4, 5-6-5);
 * in app mode always 16 bits, a picture with alpha as ARGB4444, an opaque
 * one as RGB565: half the RAM a game's textures take there (the iPhone
 * game's own are 4-4-4-4 already) */
static int tex_store(struct n7_tex *t, int hal, int w, int h)
{
	int opaque = hal == HAL_PIXEL_FORMAT_RGB_565 || hal == HAL_PIXEL_FORMAT_RGB_888 || hal == HAL_PIXEL_FORMAT_RGBX_8888 ||
		     hal == 0x101;

	if (hal == HAL_PIXEL_FORMAT_RGBA_4444 || (n7_gpu_mode == 2 && !opaque))
		return n7_gtex_alloc4444(&t->g, ilog2_up(w), ilog2_up(h));
	return n7_gtex_alloc(&t->g, ilog2_up(w), ilog2_up(h), hal == HAL_PIXEL_FORMAT_RGB_565 || (n7_gpu_mode == 2 && opaque) ? 2 : 4);
}

void n7i_glTexImage2D(GLenum target, GLint level, GLint ifmt, GLsizei w, GLsizei h, GLint border,
		  GLenum format, GLenum type, const GLvoid *pixels)
{
	struct n7_tex *t = bound(target);
	int bpp, hal = gl_fmt(format, type, &bpp), row;

	(void)ifmt;
	(void)border;
	if (!t || level != 0)
		return;
	if (hal < 0 || w <= 0 || h <= 0 || w > 2048 || h > 2048) {
		seterr(GL_INVALID_ENUM);
		return;
	}
	if (t->image) {
		n7_image_ref(t->image, 0);
		t->image = NULL;
	}
	row = (w * bpp + cur->unpack_align - 1) / cur->unpack_align * cur->unpack_align;
	t->half = 0;
	/* app mode: a picture over 512 x 512 (in the GPU's power-of-two size)
	 * is kept at half size, as is any the GPU has no memory for: GPU
	 * memory is RAM that cannot be swapped out, SurfaceFlinger needs its
	 * share, and a game's are large (Angry Birds' port: several of 1024 x
	 * 1024, 2 MB each even in 16 bits); its coordinates are 0..1 anyway */
	if ((n7_gpu_mode == 2 && (1 << ilog2_up(w)) * (1 << ilog2_up(h)) > 512 * 512) || tex_store(t, hal, w, h)) {
		void *hp = NULL;
		int w2 = (w + 1) / 2, h2 = (h + 1) / 2, hh = HAL_PIXEL_FORMAT_BGRA_8888;
		static int said;

		if (n7_gpu_mode != 2 || w < 64 || h < 64 || tex_store(t, hal, w2, h2) ||
		    (pixels && !(hp = halve(pixels, w, h, row, hal, t->g.fmt, &w2, &h2, &hh)))) {
			n7_gtex_free(&t->g);
			t->valid = 0;
			seterr(GL_OUT_OF_MEMORY);
			return;
		}
		if (said++ < 8)
			n7_log(LOG_INFO, "a %dx%d texture kept at %dx%d (GPU memory)", w, h, w2, h2);
		t->w = w2;
		t->h = h2;
		t->half = 1;
		if (hp)
			n7_twiddle(&t->g, hp, w2, h2, w2 * n7_src_bpp(hh), hh);
		else
			memset(t->g.map, 0, t->g.bytes);
		free(hp);
		t->valid = 1;
		return;
	}
	t->w = w;
	t->h = h;
	if (pixels)
		n7_twiddle(&t->g, pixels, w, h, row, hal);
	else
		memset(t->g.map, 0, t->g.bytes);
	t->valid = 1;
}

void n7i_glTexSubImage2D(GLenum target, GLint level, GLint x, GLint y, GLsizei w, GLsizei h, GLenum format,
		     GLenum type, const GLvoid *pixels)
{
	struct n7_tex *t = bound(target);
	int bpp, hal = gl_fmt(format, type, &bpp), row;

	if (!t || level != 0 || !t->valid || hal < 0 || !pixels)
		return;
	if (t->half) {
		/* a texture kept at half size: the part at half size too */
		void *hp;
		int w2, h2, hh;

		row = (w * bpp + cur->unpack_align - 1) / cur->unpack_align * cur->unpack_align;
		hp = halve(pixels, w, h, row, hal, t->g.fmt, &w2, &h2, &hh);
		if (hp)
			n7_twiddle_sub(&t->g, hp, x / 2, y / 2, w2, h2, w2 * n7_src_bpp(hh), hh);
		free(hp);
		return;
	}
	/* (n7_twiddle_sub turns any source format into the texture's own) */
	row = (w * bpp + cur->unpack_align - 1) / cur->unpack_align * cur->unpack_align;
	n7_twiddle_sub(&t->g, pixels, x, y, w, h, row, hal);
}

/* an EGLImage (a window's buffer) as the bound texture's picture: copied
 * into the GPU's texture now, as the buffer is final when it is given.
 * Only when it is another buffer than last time: SurfaceFlinger 4.4 binds
 * every layer's buffer again at every draw (Layer::onDraw), and a window's
 * next frame always comes in another buffer, since its app cannot draw
 * into the one SurfaceFlinger holds (the texture keeps a reference to the
 * image, so a new image cannot have the same address meanwhile). */
void n7i_glEGLImageTargetTexture2DOES(GLenum target, GLeglImageOES image)
{
	struct n7_tex *t = bound(target);
	struct ANativeWindowBuffer *b = n7_image_buffer(image);

	if (!t || !b) {
		seterr(GL_INVALID_OPERATION);
		return;
	}
	if (t->image == image && t->valid)
		return;
	if (t->image != image) {
		n7_image_ref(image, 1);
		if (t->image)
			n7_image_ref(t->image, 0);
		t->image = image;
	}
	t->valid = n7_upload_buffer(&t->g, b, &t->w, &t->h) == 0;
}

void n7i_glEGLImageTargetRenderbufferStorageOES(GLenum target, GLeglImageOES image)
{
	(void)target;
	(void)image;
	seterr(GL_INVALID_OPERATION);
}

/* state queries */
GLenum n7i_glGetError(void)
{
	int e = cur ? cur->error : GL_NO_ERROR;

	if (cur)
		cur->error = GL_NO_ERROR;
	return (GLenum)e;
}

void n7i_glGetIntegerv(GLenum p, GLint *v)
{
	if (!v)
		return;
	switch (p) {
	case GL_MAX_TEXTURE_SIZE: v[0] = 2048; break;
	case GL_MAX_VIEWPORT_DIMS: v[0] = v[1] = 2048; break;
	case GL_MAX_TEXTURE_UNITS: v[0] = 1; break;
	case GL_MAX_MODELVIEW_STACK_DEPTH: case GL_MAX_PROJECTION_STACK_DEPTH:
	case GL_MAX_TEXTURE_STACK_DEPTH: v[0] = STACK; break;
	case GL_MAX_LIGHTS: v[0] = 8; break;
	case GL_MAX_CLIP_PLANES: v[0] = 0; break;
	case GL_SUBPIXEL_BITS: v[0] = 4; break;
	case GL_RED_BITS: case GL_BLUE_BITS: v[0] = 5; break;
	case GL_GREEN_BITS: v[0] = 6; break;
	case GL_DEPTH_BITS: v[0] = n7_gpu_mode == 2 ? 16 : 0; break;
	case GL_ALPHA_BITS: case GL_STENCIL_BITS: v[0] = 0; break;
	case GL_VIEWPORT: if (cur) memcpy(v, cur->vp, 4 * sizeof(GLint)); break;
	case GL_SCISSOR_BOX: if (cur) memcpy(v, cur->sc, 4 * sizeof(GLint)); break;
	case GL_MATRIX_MODE: v[0] = cur ? (cur->mode == 1 ? GL_PROJECTION : cur->mode >= 2 ? GL_TEXTURE : GL_MODELVIEW) : GL_MODELVIEW; break;
	case GL_TEXTURE_BINDING_2D: v[0] = cur ? (GLint)(cur->active ? cur->u1.bound2d : cur->bound2d) : 0; break;
	case GL_TEXTURE_BINDING_EXTERNAL_OES: v[0] = cur ? (GLint)(cur->active ? cur->u1.boundext : cur->boundext) : 0; break;
	case 0x84E0: v[0] = GL_TEXTURE0 + (cur ? cur->active : 0); break;		/* GL_ACTIVE_TEXTURE */
	case 0x84E1: v[0] = GL_TEXTURE0 + (cur ? cur->client_active : 0); break;	/* GL_CLIENT_ACTIVE_TEXTURE */
	case GL_UNPACK_ALIGNMENT: v[0] = cur ? cur->unpack_align : 4; break;
	case GL_PACK_ALIGNMENT: v[0] = cur ? cur->pack_align : 4; break;
	case GL_IMPLEMENTATION_COLOR_READ_TYPE_OES: v[0] = GL_UNSIGNED_SHORT_5_6_5; break;
	case GL_IMPLEMENTATION_COLOR_READ_FORMAT_OES: v[0] = GL_RGB; break;
	case GL_NUM_COMPRESSED_TEXTURE_FORMATS: v[0] = 0; break;
	case GL_ALIASED_POINT_SIZE_RANGE: case GL_ALIASED_LINE_WIDTH_RANGE: v[0] = v[1] = 1; break;
	default: v[0] = 0; seterr(GL_INVALID_ENUM); break;
	}
}

const GLubyte *n7i_glGetString(GLenum name)
{
	switch (name) {
	case GL_VENDOR: return (const GLubyte *)"OSoniPodNano";
	case GL_RENDERER: return (const GLubyte *)"PowerVR MBX Lite (n7gl)";
	case GL_VERSION: return (const GLubyte *)"OpenGL ES-CM 1.1";
	case GL_EXTENSIONS:
		if (n7_gpu_mode == 2)	/* app mode: draw_texture (2D games draw their sprites with it) */
			return (const GLubyte *)"GL_OES_byte_coordinates GL_OES_fixed_point GL_OES_single_precision "
						"GL_OES_read_format GL_OES_draw_texture";
		return (const GLubyte *)"GL_OES_byte_coordinates GL_OES_fixed_point GL_OES_single_precision "
					"GL_OES_read_format GL_OES_EGL_image GL_ARB_texture_non_power_of_two";
	}
	seterr(GL_INVALID_ENUM);
	return NULL;
}

void n7i_glReadPixels(GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type, GLvoid *pixels)
{
	int bpp = type == GL_UNSIGNED_BYTE ? (format == GL_RGBA ? 4 : 3) : 2;

	(void)x;
	(void)y;
	if (pixels && w > 0 && h > 0)
		memset(pixels, 0, (size_t)w * h * bpp);	/* the frame is not readable from here */
}

void n7i_glFlush(void) { }
/* depth, faces and lines: what a 2D game sets and n7gl does not need (its
 * draws go in the order they come; nothing is culled; no lines drawn) */
void n7i_glFrontFace(GLenum m) { (void)m; }
void n7i_glCullFace(GLenum m) { (void)m; }
void n7i_glDepthMask(GLboolean f) { (void)f; }
void n7i_glDepthFunc(GLenum f) { (void)f; }
void n7i_glClearDepthf(GLclampf d) { (void)d; }
void n7i_glClearDepthx(GLclampx d) { (void)d; }
void n7i_glDepthRangef(GLclampf n, GLclampf f) { (void)n; (void)f; }
void n7i_glDepthRangex(GLclampx n, GLclampx f) { (void)n; (void)f; }
void n7i_glLineWidth(GLfloat w) { (void)w; }
void n7i_glFinish(void) { }
void n7i_glShadeModel(GLenum m) { (void)m; }
void n7i_glColorMask(GLboolean r, GLboolean g, GLboolean b, GLboolean a) { (void)r; (void)g; (void)b; (void)a; }
void n7i_glHint(GLenum t, GLenum m) { (void)t; (void)m; }
/* units: 0, and 1 for any other (kept apart, see struct n7_unit1) */
static int unit(GLenum t, const char *what)
{
	static int said;

	if (t < GL_TEXTURE0 || t > GL_TEXTURE0 + 31) {
		seterr(GL_INVALID_ENUM);
		return -1;
	}
	if (t != GL_TEXTURE0 && said++ < 2)
		n7_log(LOG_INFO, "%s(GL_TEXTURE%u): that unit's state kept apart (one texture is drawn)", what, (unsigned)(t - GL_TEXTURE0));
	return t != GL_TEXTURE0;
}
void n7i_glActiveTexture(GLenum t)
{
	int u = unit(t, "glActiveTexture");

	if (!cur || u < 0)
		return;
	cur->active = u;
	if (cur->mode >= 2)		/* GL_TEXTURE: the matrix of the unit now chosen */
		cur->mode = 2 + u;
}
void n7i_glClientActiveTexture(GLenum t)
{
	int u = unit(t, "glClientActiveTexture");

	if (cur && u >= 0)
		cur->client_active = u;
}
