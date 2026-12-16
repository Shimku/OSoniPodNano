// SPDX-License-Identifier: MIT
/*
 * sfgl's draws: one glDrawArrays / glDrawElements of a recognised program
 * (prog.c) becomes GPU draws (mbx.c). The vertex shader runs here on the
 * CPU (each kind written out in C, the same maths as its GLSL), triangles
 * are clipped (near plane, then the viewport, scissor and target) and go
 * to the scene in pixel coordinates with depth; the fragment shader is a
 * texture combiner, blending and depth setting, or several draws where
 * one pass cannot do it:
 *   - the glass shaders: a sum of textures times a mask, built in the
 *     frame's alpha channel (the panel does not show alpha): the mask into
 *     alpha only, then each term added with DST_ALPHA blending;
 *   - text: the glyph texture's coverage (for distance fields its
 *     smoothstep, per text size) made on the CPU as premultiplied white
 *     (gl.c), then times the colour (MODULATE, the iPod driver's own);
 *   - Silica's glow (its own pattern from gl_FragCoord): computed here, over
 *     the draw's box only, into a small texture, then drawn as one quad.
 */
#include "sfgl.h"

/* ---- attributes ---- */
static float fetch1(const uint8_t *p, GLenum type, int norm, int k)
{
	switch (type) {
	case GL_FLOAT: return ((const float *)p)[k];
	case GL_UNSIGNED_BYTE: return norm ? p[k] / 255.0f : p[k];
	case GL_BYTE: return norm ? ((const int8_t *)p)[k] / 127.0f : ((const int8_t *)p)[k];
	case GL_UNSIGNED_SHORT: return norm ? ((const uint16_t *)p)[k] / 65535.0f : ((const uint16_t *)p)[k];
	case GL_SHORT: return norm ? ((const int16_t *)p)[k] / 32767.0f : ((const int16_t *)p)[k];
	case GL_FIXED: return ((const int32_t *)p)[k] / 65536.0f;
	}
	return 0;
}

static int type_bytes(GLenum t)
{
	switch (t) {
	case GL_UNSIGNED_BYTE: case GL_BYTE: return 1;
	case GL_UNSIGNED_SHORT: case GL_SHORT: return 2;
	}
	return 4;
}

/* attribute a (index into the program's attr[]) of vertex i, as a vec4
 * with GL's defaults (0, 0, 0, 1) */
static void attrib(const struct sf_ctx *c, const struct sf_prog *p, int a, int i, float *out)
{
	const struct sf_attrib *at;
	int loc, k;

	out[0] = out[1] = out[2] = 0;
	out[3] = 1;
	if (a < 0 || a >= p->nattr)
		return;
	loc = p->attr_loc[a];
	if (loc < 0 || loc >= SF_MAXA)
		return;
	at = &c->attr[loc];
	if (!at->enabled) {
		memcpy(out, at->cur, 4 * sizeof(float));
		return;
	}
	{
		const uint8_t *base;
		size_t elem = (size_t)at->size * (size_t)type_bytes(at->type);
		size_t stride = at->stride ? (size_t)at->stride : elem;
		size_t off = (size_t)i * stride;

		if (at->buf) {
			struct sf_buf *b = sf_buf_get(at->buf);

			off += (uintptr_t)at->ptr;
			if (!b || !b->data || off + elem > (size_t)b->size)
				return;
			base = b->data + off;
		} else {
			if (!at->ptr)
				return;
			base = (const uint8_t *)at->ptr + off;
		}
		for (k = 0; k < at->size && k < 4; k++)
			out[k] = fetch1(base, at->type, at->normalized, k);
	}
}

static const float *U(const struct sf_prog *p, int u)
{
	static const float zero[16];

	return u >= 0 ? p->u[u].v : zero;
}

static float U1(const struct sf_prog *p, int u, float def)
{
	return u >= 0 ? p->u[u].v[0] : def;
}

/* r = m (column-major mat4) * v */
static void mul4(float *r, const float *m, const float *v)
{
	int k;

	for (k = 0; k < 4; k++)
		r[k] = m[k] * v[0] + m[4 + k] * v[1] + m[8 + k] * v[2] + m[12 + k] * v[3];
}

static int has_matrix(const struct sf_prog *p)
{
	return p->u_matrix >= 0 && p->u[p->u_matrix].type == GL_FLOAT_MAT4;
}

/* extra outputs some fragment kinds need */
struct vout {
	struct sf_cvtx v;
	float phlc[4];		/* the glass highlight (V_GLASSHL) */
};

/* Qt's batch renderer: gl_Position.z = (z * _qt_zRange + _qt_order) * w */
static void zorder(const struct sf_ctx *c, const struct sf_prog *p, int i, float *pos)
{
	float o[4];

	if (p->a_order < 0 || p->u_zrange < 0)
		return;
	attrib(c, p, p->a_order, i, o);
	pos[2] = (pos[2] * U1(p, p->u_zrange, 0) + o[0]) * pos[3];
}

/* Qt's smooth (antialiased) colour material: vertices pushed out by half a
 * pixel along the matrix's axes where vertexOffset says (qsgsmoothcolor) */
static void smooth_push(const struct sf_prog *p, const float *m, const float *pos0, float off, int axis, float *pos)
{
	const float *ps = U(p, p->u_pixel);
	float delta[4], dir[2], ndir[2], len, numer, scale, px = ps[0] ? ps[0] : 1, py = ps[1] ? ps[1] : 1;
	int k;

	if (off == 0)
		return;
	for (k = 0; k < 4; k++)
		delta[k] = m[4 * axis + k] * off;
	dir[0] = delta[0] * pos0[3] - pos0[0] * delta[3];
	dir[1] = delta[1] * pos0[3] - pos0[1] * delta[3];
	/* ndir = .5 * pixelSize * normalize(dir / pixelSize) */
	ndir[0] = dir[0] / px;
	ndir[1] = dir[1] / py;
	len = sqrtf(ndir[0] * ndir[0] + ndir[1] * ndir[1]);
	if (len > 0) {
		ndir[0] = 0.5f * px * ndir[0] / len;
		ndir[1] = 0.5f * py * ndir[1] / len;
	}
	dir[0] -= ndir[0] * delta[3] * pos0[3];
	dir[1] -= ndir[1] * delta[3] * pos0[3];
	numer = dir[0] * ndir[0] * pos0[3] * pos0[3] + dir[1] * ndir[1] * pos0[3] * pos0[3];
	if (numer < 0) {
		scale = 1;
	} else {
		float dd = dir[0] * dir[0] + dir[1] * dir[1];

		scale = dd > 0 ? numer / dd : 1;
		if (scale > 1)
			scale = 1;
	}
	for (k = 0; k < 4; k++)
		pos[k] += scale * delta[k];
}

static void vshade(const struct sf_ctx *c, const struct sf_prog *p, int i, struct vout *o);
static struct sf_tex *unit_tex(const struct sf_ctx *c, const struct sf_prog *p, int which);

/* a draw into an FBO that only copies a texture onto all of it, 1:1 (Qt
 * growing a glyph cache: its paint engine's blit, clip-space corners and
 * no matrix): that texture's name, else 0 (sf_fbo.blit_src) */
static GLuint blit_of(const struct sf_ctx *c, const struct sf_prog *p, GLenum mode, int first, int count, int indexed)
{
	struct sf_tex *t;
	struct vout o;
	int i, seen = 0, k[4];

	if (indexed || count != 4 || mode == GL_TRIANGLES || p->fkind != SF_F_TEX || has_matrix(p) || c->blend ||
	    c->scissor_test || c->vp[0] || c->vp[1] || c->vp[2] != c->sw || c->vp[3] != c->sh ||
	    !c->cmask[0] || !c->cmask[1] || !c->cmask[2] || !c->cmask[3])
		return 0;
	t = unit_tex(c, p, 0);
	if (!t || !t->cpu || t->w != c->sw || t->h != c->sh)
		return 0;
	for (i = 0; i < 4; i++) {
		vshade(c, p, first + i, &o);
		if (fabsf(fabsf(o.v.p[0]) - 1) > 1e-4f || fabsf(fabsf(o.v.p[1]) - 1) > 1e-4f || fabsf(o.v.p[3] - 1) > 1e-4f ||
		    fabsf(o.v.uv[0] - (o.v.p[0] + 1) * 0.5f) > 1e-3f || fabsf(o.v.uv[1] - (o.v.p[1] + 1) * 0.5f) > 1e-3f)
			return 0;
		k[i] = (o.v.p[0] > 0) | (o.v.p[1] > 0) << 1;
		seen |= 1 << k[i];
	}
	/* the four corners each once, in an order that covers the square: a
	 * fan around it, a strip zigzag */
	if (seen != 15)
		return 0;
	if (mode == GL_TRIANGLE_FAN) {
		for (i = 0; i < 4; i++)
			if ((k[i] ^ k[(i + 1) % 4]) == 3)
				return 0;
	} else if ((k[0] ^ k[3]) != 3 || (k[1] ^ k[2]) != 3) {
		return 0;
	}
	return t->name;
}

/* the vertex shader of kind p->vkind on vertex i */
static void vshade(const struct sf_ctx *c, const struct sf_prog *p, int i, struct vout *o)
{
	float a[4], t[4] = { 0, 0, 0, 1 }, col[4];
	const float *m = U(p, p->u_matrix);
	int k;

	memset(o, 0, sizeof(*o));
	o->v.c[0] = o->v.c[1] = o->v.c[2] = o->v.c[3] = 1;
	attrib(c, p, p->a_pos, i, a);
	if (p->vkind == SF_V_BLIT) {
		o->v.p[0] = a[0] * 2 - 1;
		o->v.p[1] = a[1] * 2 - 1;
		o->v.p[2] = 0;
		o->v.p[3] = 1;
		o->v.uv[0] = a[0];
		o->v.uv[1] = a[1];
		return;
	}
	if (p->vkind == SF_V_GECKO) {
		/* Gecko's layer: the unit square to the layer's rectangle, the
		 * layer's transform, moved by the render target's offset in
		 * flat coordinates, then the projection (LayerManagerOGL's sLayerVS) */
		float q[4], l[4];
		const float *rto = U(p, p->u_rto);

		mul4(q, U(p, p->u_quad), a);
		mul4(l, U(p, p->u_layer), q);
		if (l[3] != 0 && l[3] != 1) {
			l[0] /= l[3];
			l[1] /= l[3];
			l[2] /= l[3];
		}
		for (k = 0; k < 4; k++)
			l[k] -= rto[k];
		if (l[3] != 1) {
			l[0] *= l[3];
			l[1] *= l[3];
			l[2] *= l[3];
		}
		mul4(o->v.p, m, l);
		if (p->a_tc >= 0) {
			attrib(c, p, p->a_tc, i, t);
			o->v.uv[0] = t[0];
			o->v.uv[1] = t[1];
		}
		return;
	}
	if (has_matrix(p))
		mul4(o->v.p, m, a);
	else
		memcpy(o->v.p, a, sizeof(a));
	if (p->a_tc >= 0) {
		attrib(c, p, p->a_tc, i, t);
		o->v.uv[0] = t[0];
		o->v.uv[1] = t[1];
	}
	switch (p->vkind) {
	case SF_V_VCOLOR:
	case SF_V_SMOOTH:
		attrib(c, p, p->a_color, i, col);
		for (k = 0; k < 4; k++)
			o->v.c[k] = col[k] * U1(p, p->u_opacity, 1);
		if (p->vkind == SF_V_SMOOTH && p->a_offset >= 0) {
			float off[4], pos0[4];

			attrib(c, p, p->a_offset, i, off);
			memcpy(pos0, o->v.p, sizeof(pos0));
			smooth_push(p, m, pos0, off[0], 0, o->v.p);
			smooth_push(p, m, pos0, off[1], 1, o->v.p);
		}
		break;
	case SF_V_DFTEXT:
		o->v.uv[0] = t[0] * U(p, p->u_scale)[0];
		o->v.uv[1] = t[1] * U(p, p->u_scale)[1];
		break;
	case SF_V_TEXSO:
		o->v.uv[0] = t[0] * U(p, p->u_scale)[0] + U(p, p->u_offset)[0];
		o->v.uv[1] = t[1] * U(p, p->u_scale)[1] + U(p, p->u_offset)[1];
		break;
	case SF_V_OFFRATIO:
		o->v.uv[0] = (t[0] - U(p, p->u_offset)[0]) * U(p, p->u_scale)[0];
		o->v.uv[1] = (t[1] - U(p, p->u_offset)[1]) * U(p, p->u_scale)[1];
		break;
	case SF_V_RAMP: {
		/* Silica's OpacityRampEffect: its level along the item (in the
		 * vertex colour, clamped by put_tri) */
		float sl = U1(p, p->u_slope, 2), of = U1(p, p->u_offset, 0.5f), lv;
		int dir = (int)U1(p, p->u_dir, 0);

		lv = dir == 1 ? 1 + sl * (t[0] - 1 + of) : dir == 2 ? 1 - sl * (t[1] - of) :
		     dir == 3 ? 1 + sl * (t[1] - 1 + of) : 1 - sl * (t[0] - of);
		o->v.c[0] = o->v.c[1] = o->v.c[2] = o->v.c[3] = lv;
		break;
	}
	case SF_V_GLASSHL: {
		const float *h = U(p, p->u_hlc);
		float ha = U1(p, p->u_hla, 0);

		o->phlc[0] = h[0] * ha;
		o->phlc[1] = h[1] * ha;
		o->phlc[2] = h[2] * ha;
		o->phlc[3] = ha;
		break;
	}
	default:
		break;
	}
	if (p->vkind != SF_V_EFFECT && p->vkind != SF_V_GLASSHL && p->vkind != SF_V_OFFRATIO)
		zorder(c, p, i, o->v.p);
}

/* ---- clipping ---- */
/* a vertex in window coordinates (GL: y up, pixels) and what draws need */
struct wv {
	float x, y, z, w;	/* clip w kept for the near clip */
	float c[4];
	float uv[2];
	float phlc[4];
};

static void wlerp(struct wv *o, const struct wv *a, const struct wv *b, float t)
{
	const float *pa = &a->x, *pb = &b->x;
	float *po = &o->x;
	int k, n = (int)(sizeof(struct wv) / sizeof(float));

	for (k = 0; k < n; k++)
		po[k] = pa[k] + (pb[k] - pa[k]) * t;
}

/* keep where s * (coord - lim) >= 0; axis 0 x, 1 y, 3 w (clip space) */
static int clip_edge(struct wv *out, const struct wv *in, int n, int axis, float lim, float s)
{
	int i, m = 0;

	for (i = 0; i < n; i++) {
		const struct wv *a = &in[i], *b = &in[(i + 1) % n];
		float va = axis == 0 ? a->x : axis == 1 ? a->y : a->w;
		float vb = axis == 0 ? b->x : axis == 1 ? b->y : b->w;
		float da = s * (va - lim), db = s * (vb - lim);

		if (da >= 0)
			out[m++] = *a;
		if ((da >= 0) != (db >= 0))
			wlerp(&out[m++], a, b, da / (da - db));
	}
	return m;
}

/* keep where s * (level - lim) >= 0 (the opacity ramp's level, in c[0]) */
static int clip_level(struct wv *out, const struct wv *in, int n, float lim, float s)
{
	int i, m = 0;

	for (i = 0; i < n; i++) {
		const struct wv *a = &in[i], *b = &in[(i + 1) % n];
		float da = s * (a->c[0] - lim), db = s * (b->c[0] - lim);

		if (da >= 0)
			out[m++] = *a;
		if ((da >= 0) != (db >= 0))
			wlerp(&out[m++], a, b, da / (da - db));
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

/* ---- one pass: how a clipped window-space triangle becomes GPU vertices ---- */
enum { UV_MAIN, UV_FRAG_GLASS, UV_FRAG_WALL };
struct pass {
	struct sf_dstate d;
	int uvsrc;		/* UV_*: which coordinates the texture reads */
	float su, sv;		/* texture coordinate scale (picture / power-of-two) */
	int colsrc;		/* 0 the vertex colour, 1 the constant below, 2 phlc */
	float col[4];
};

#define MAXP 5
#define MAXTRI 2048
static struct sf_vtx g_out[MAXP][MAXTRI * 3];
static int g_nout[MAXP];

static void put_poly(const struct sf_ctx *c, const struct sf_prog *p, const struct pass *ps, int np,
		     const struct wv *a, int n);

/* the opacity ramp: clamp(clampFactor + level, clampMin, clampMax) x
 * qt_Opacity; the polygon cut where the level reaches the bounds, so that
 * in each piece the clamped level is linear (or constant) and the vertex
 * colours carry it exactly */
static void put_ramp(const struct sf_ctx *c, const struct sf_prog *p, const struct pass *ps, int np,
		     const struct wv *a, int n)
{
	float cf = U1(p, p->u_cfac, 0), lo = U1(p, p->u_cmin, 0), hi = U1(p, p->u_cmax, 1), o = U1(p, p->u_opacity, 1);
	struct wv x[24], y[24], z[24];
	int piece, m, i, k;

	if (n > 16)
		return;
	for (piece = 0; piece < 3; piece++) {
		memcpy(x, a, (size_t)n * sizeof(*a));
		m = n;
		if (lo <= hi) {
			if (piece == 0)
				m = clip_level(y, x, m, lo - cf, -1.0f);		/* at or below the low bound */
			else if (piece == 1)
				m = clip_level(z, x, m, lo - cf, 1.0f), m = m >= 3 ? clip_level(y, z, m, hi - cf, -1.0f) : 0;
			else
				m = clip_level(y, x, m, hi - cf, 1.0f);		/* at or above the high bound */
		} else if (piece == 0) {
			memcpy(y, x, (size_t)m * sizeof(*x));
		} else {
			m = 0;
		}
		if (m < 3)
			continue;
		{
			/* a piece with no area (the level just touching a bound) is left out */
			float ar = 0;

			/* (relative to the first vertex: no rounding left for points
			 * on top of each other) */
			for (i = 1; i + 1 < m; i++)
				ar += (y[i].x - y[0].x) * (y[i + 1].y - y[0].y) - (y[i + 1].x - y[0].x) * (y[i].y - y[0].y);
			if (fabsf(ar) < 1e-2f)
				continue;
		}
		for (i = 0; i < m; i++) {
			float v = cf + y[i].c[0];

			v = v < lo ? lo : v > hi ? hi : v;
			for (k = 0; k < 4; k++)
				y[i].c[k] = v * o;
		}
		put_poly(c, p, ps, np, y, m);
	}
}

static void put_tri(const struct sf_ctx *c, const struct sf_prog *p, const struct pass *ps, int np,
		    const struct wv *t3, const float *rect)
{
	struct wv a[16], b[16];
	int n = 3;

	memcpy(a, t3, 3 * sizeof(struct wv));
	n = clip_edge(b, a, n, 0, rect[0], 1.0f);
	n = clip_edge(a, b, n, 0, rect[2], -1.0f);
	n = clip_edge(b, a, n, 1, rect[1], 1.0f);
	n = clip_edge(a, b, n, 1, rect[3], -1.0f);
	if (n < 3)
		return;
	if (p->fkind == SF_F_RAMP)
		put_ramp(c, p, ps, np, a, n);
	else
		put_poly(c, p, ps, np, a, n);
}

static void put_poly(const struct sf_ctx *c, const struct sf_prog *p, const struct pass *ps, int np,
		     const struct wv *a, int n)
{
	int i, k, j;

	for (j = 0; j < np; j++) {
		const struct pass *q = &ps[j];

		for (i = 1; i + 1 < n; i++) {
			const struct wv *v3[3] = { &a[0], &a[i], &a[i + 1] };

			if (g_nout[j] + 3 > MAXTRI * 3)
				break;
			for (k = 0; k < 3; k++) {
				const struct wv *s = v3[k];
				struct sf_vtx *o = &g_out[j][g_nout[j]++];
				float u = s->uv[0], v = s->uv[1];

				o->x = s->x;
				o->y = c->window ? (float)c->sh - s->y : s->y;
				o->z = s->z < 0 ? 0 : s->z > 1 ? 1 : s->z;
				if (q->uvsrc == UV_FRAG_GLASS) {
					const float *gi = U(p, p->u_gsizeinv);

					u = s->x * gi[0];
					v = s->y * gi[1];
				} else if (q->uvsrc == UV_FRAG_WALL) {
					const float *si = U(p, p->u_ssizeinv), *of = U(p, p->u_off2);

					u = (s->x - of[0]) * si[0];
					v = U1(p, p->u_ratio, 0) + (s->y - of[1]) * si[1];
				}
				o->u = u * q->su;
				o->v = v * q->sv;
				o->abgr = abgr(q->colsrc == 1 ? q->col : q->colsrc == 2 ? s->phlc : s->c);
			}
		}
	}
}

/* ---- the fragment kinds as passes ---- */
static struct sf_tex *unit_tex(const struct sf_ctx *c, const struct sf_prog *p, int which)
{
	int u = p->u_tex[which], unit;

	if (u < 0)
		return NULL;
	unit = p->u[u].i;
	if (unit < 0 || unit >= SF_MAX_UNITS)
		return NULL;
	return sf_tex_get(c->bound_tex[unit]);
}

static int set_tex(struct pass *q, struct sf_tex *t, const struct sf_gtex *g)
{
	if (!t || !g || !g->m.bo)
		return -1;
	q->d.tex = g;
	q->d.clamp_s = t->clamp_s;
	q->d.clamp_t = t->clamp_t;
	q->d.linear = t->mag_lin || t->min_lin;
	q->su = (float)(t->gw ? t->gw : t->w) / (float)(1 << g->lw);
	q->sv = (float)(t->gh ? t->gh : t->h) / (float)(1 << g->lh);
	return 0;
}

static uint32_t cmask_bits(const struct sf_ctx *c)
{
	return (c->cmask[0] ? 0 : 0x80u) | (c->cmask[1] ? 0 : 0x40u) | (c->cmask[2] ? 0 : 0x20u) | (c->cmask[3] ? 0 : 0x100u);
}

/* the GL state's ISP word for a pass, with its own blending if asked */
static uint32_t isp_for(const struct sf_ctx *c, int blend, GLenum s, GLenum d, int textured, uint32_t cmask)
{
	GLenum zf = c->depth_test ? c->depth_func : GL_ALWAYS;
	int zw = c->depth_test && c->depth_mask;

	return sf_isp(blend, s, d, zf, zw, textured, cmask != 0);
}

static int build_passes(const struct sf_ctx *c, const struct sf_prog *p, struct pass *ps)
{
	struct pass *q = &ps[0];
	uint32_t cm = cmask_bits(c);
	float o = U1(p, p->u_opacity, 1);
	struct sf_tex *t0;
	int k, np = 1;

	memset(ps, 0, MAXP * sizeof(*ps));
	for (k = 0; k < MAXP; k++) {
		ps[k].d.atest = 0xe0000000u;
		ps[k].d.cmask = cm;
		ps[k].su = ps[k].sv = 1;
	}
	switch (p->fkind) {
	case SF_F_VCOLOR:
		q->d.isp = isp_for(c, c->blend, c->bsrc, c->bdst, 0, cm);
		return 1;
	case SF_F_UCOLOR:
		q->d.isp = isp_for(c, c->blend, c->bsrc, c->bdst, 0, cm);
		q->colsrc = 1;
		memcpy(q->col, U(p, p->u_color), sizeof(q->col));
		return 1;
	case SF_F_GLASS2_1:
		o = 1;
		/* fall through */
	case SF_F_GLASS2: {
		struct sf_tex *wp = unit_tex(c, p, 0), *gl = unit_tex(c, p, 1);

		/* (0.4 wp + glass) * o, alpha o: wallpaper over, glass added */
		if (set_tex(q, wp, sf_tex_gpu(wp)))
			return 0;
		q->d.isp = isp_for(c, 1, GL_ONE, GL_ONE_MINUS_SRC_ALPHA, 1, cm);
		q->d.combine = sf_combine(SF_COMB_RGB_X_COLOR_A_COLOR);
		q->colsrc = 1;
		q->col[0] = q->col[1] = q->col[2] = 0.4f * o;
		q->col[3] = o;
		if (!set_tex(&ps[1], gl, sf_tex_gpu(gl))) {
			ps[1].d.isp = isp_for(c, 1, GL_ONE, GL_ONE, 1, cm);
			ps[1].d.combine = sf_combine(SF_COMB_RGB_X_COLOR_A_COLOR);
			ps[1].uvsrc = UV_FRAG_GLASS;
			ps[1].colsrc = 1;
			ps[1].col[0] = ps[1].col[1] = ps[1].col[2] = o;
			ps[1].col[3] = 0;
			np = 2;
		}
		return np;
	}
	case SF_F_GLASS3: {
		struct sf_tex *wp = unit_tex(c, p, 0), *gl = unit_tex(c, p, 1), *mk = unit_tex(c, p, 2);
		const struct sf_gtex *mg = sf_tex_gpu(mk);
		float wpo = U1(p, p->u_wpo, 0), ga = U1(p, p->u_galpha, 0);

		/* 1: alpha = o * mask.a (colour kept) */
		if (set_tex(&ps[0], mk, mg))
			return 0;
		ps[0].d.isp = isp_for(c, 0, GL_ONE, GL_ZERO, 1, cm | 0xe0u);
		ps[0].d.cmask = cm | 0xe0u;
		ps[0].d.combine = sf_combine(SF_COMB_MODULATE);
		ps[0].colsrc = 1;
		ps[0].col[3] = o;
		/* 2: rgb *= 1 - dst.a (alpha kept) */
		set_tex(&ps[1], mk, mg);
		ps[1].d.isp = isp_for(c, 1, GL_ZERO, GL_ONE_MINUS_DST_ALPHA, 1, cm | 0x100u);
		ps[1].d.cmask = cm | 0x100u;
		ps[1].d.combine = sf_combine(SF_COMB_COLOR);
		ps[1].colsrc = 1;
		/* 3: rgb += dst.a * phlc */
		set_tex(&ps[2], mk, mg);
		ps[2].d.isp = isp_for(c, 1, GL_DST_ALPHA, GL_ONE, 1, cm | 0x100u);
		ps[2].d.cmask = cm | 0x100u;
		ps[2].d.combine = sf_combine(SF_COMB_COLOR);
		ps[2].colsrc = 2;
		np = 3;
		/* 4: rgb += dst.a * wpo * wallpaper(screen) */
		if (wpo > 0 && !set_tex(&ps[np], wp, sf_tex_gpu(wp))) {
			ps[np].d.isp = isp_for(c, 1, GL_DST_ALPHA, GL_ONE, 1, cm | 0x100u);
			ps[np].d.cmask = cm | 0x100u;
			ps[np].d.combine = sf_combine(SF_COMB_MODULATE);
			ps[np].uvsrc = UV_FRAG_WALL;
			ps[np].colsrc = 1;
			ps[np].col[0] = ps[np].col[1] = ps[np].col[2] = wpo;
			ps[np].col[3] = 1;
			np++;
		}
		/* 5: rgb += dst.a * glassAlpha * glass(screen) */
		if (ga > 0 && !set_tex(&ps[np], gl, sf_tex_gpu(gl))) {
			ps[np].d.isp = isp_for(c, 1, GL_DST_ALPHA, GL_ONE, 1, cm | 0x100u);
			ps[np].d.cmask = cm | 0x100u;
			ps[np].d.combine = sf_combine(SF_COMB_MODULATE);
			ps[np].uvsrc = UV_FRAG_GLASS;
			ps[np].colsrc = 1;
			ps[np].col[0] = ps[np].col[1] = ps[np].col[2] = ga;
			ps[np].col[3] = 1;
			np++;
		}
		return np;
	}
	default:
		break;
	}
	/* one texture */
	t0 = unit_tex(c, p, 0);
	if (p->fkind == SF_F_DFTEXT) {
		/* the coverage as premultiplied white, times the colour */
		if (set_tex(q, t0, sf_tex_dfield(t0, U1(p, p->u_amin, 0.45f), U1(p, p->u_amax, 0.55f))))
			return 0;
		q->d.combine = sf_combine(SF_COMB_MODULATE);
		q->colsrc = 1;
		memcpy(q->col, U(p, p->u_color), sizeof(q->col));
	} else if (p->fkind == SF_F_TEXMASK) {
		/* colour * T.a (Qt's native text): the same way */
		if (set_tex(q, t0, sf_tex_white(t0)))
			return 0;
		q->d.combine = sf_combine(SF_COMB_MODULATE);
		q->colsrc = 1;
		memcpy(q->col, U(p, p->u_color), sizeof(q->col));
	} else if (p->fkind == SF_F_COLORIZE) {
		const float *cc = U(p, p->u_color);

		if (cc[3] <= 0.0f) {
			if (set_tex(q, t0, sf_tex_gpu(t0)))
				return 0;
			q->d.combine = sf_combine(SF_COMB_MODULATE);
			q->colsrc = 1;
			q->col[0] = q->col[1] = q->col[2] = q->col[3] = o;
		} else {
			/* T * (1 - c.a) + c * T.a (the opacity is left out) */
			if (set_tex(q, t0, sf_tex_gpu(t0)))
				return 0;
			q->d.combine = sf_combine(SF_COMB_COLORIZE);
			q->colsrc = 1;
			memcpy(q->col, cc, sizeof(q->col));
		}
	} else {
		if (set_tex(q, t0, sf_tex_gpu(t0)))
			return 0;
		q->colsrc = 1;
		q->col[0] = q->col[1] = q->col[2] = q->col[3] = o;
		switch (p->fkind) {
		case SF_F_TEX:
			q->d.combine = sf_combine(SF_COMB_REPLACE);
			break;
		case SF_F_TEX_RGB_OP:
			q->d.combine = sf_combine(SF_COMB_RGB_X_COLOR_A_COLOR);
			break;
		case SF_F_RAMP:
			/* texture x the clamped level x qt_Opacity: the vertices'
			 * colour (put_ramp) */
			q->d.combine = sf_combine(SF_COMB_MODULATE);
			q->colsrc = 0;
			break;
		default:	/* SF_F_TEX_OP and anything with a texture */
			q->d.combine = sf_combine(SF_COMB_MODULATE);
			break;
		}
	}
	q->d.isp = isp_for(c, c->blend, c->bsrc, c->bdst, 1, cm);
	return 1;
}

/* ---- Silica's glow (GlassItem): its fragment shader, per pixel, in C ---- */
static float fract1(float x)
{
	return x - floorf(x);
}

static float sstep(float e0, float e1, float x)
{
	float t;

	if (e1 == e0)
		return x < e0 ? 0.0f : 1.0f;
	t = (x - e0) / (e1 - e0);
	t = t < 0 ? 0 : t > 1 ? 1 : t;
	return t * t * (3 - 2 * t);
}

static float mod1(float x, float y)
{
	return y != 0 ? x - y * floorf(x / y) : 0.0f;
}

/* gl_FragColor (premultiplied) at window pixel centre (fx, fy) with
 * v_texCoord (u, v) */
static void glow_px(const struct sf_prog *p, float fx, float fy, float u, float v, float *out)
{
	const float *col = U(p, p->u_color), *cs = U(p, p->u_center), *dash = U(p, p->u_dash);
	float size = U1(p, p->u_size, 1), border = U1(p, p->u_border, 1), sigma = U1(p, p->u_sigma, 1);
	float o = U1(p, p->u_opacity, 1), bright = U1(p, p->u_bright, 0);
	float vx = size != 0 ? fx / size : 0, vy = size != 0 ? fy / size : 0;
	float tri = fract1(vx + vy) + fract1(vy - vx) - 1;
	float nx = 1 - 2 * cs[0], ny = 1 - 2 * cs[1];
	float dx = fabsf(u - 0.5f) - cs[0], dy = fabsf(v - 0.5f) - cs[1];
	float disc, shi, half = size * 0.5f, dop = 1, k;
	int i;

	if (tri < 0)
		tri = 0;
	dx = dx > 0 ? dx : 0;
	dy = dy > 0 ? dy : 0;
	dx = nx != 0 ? dx / nx : 0;
	dy = ny != 0 ? dy / ny : 0;
	disc = 1 - sstep(0, 1, border != 0 ? sqrtf(dx * dx + dy * dy) / border : 0);
	shi = sigma != 0 ? exp2f(-(dx * dx + dy * dy) / (sigma * sigma)) : 0;
	if (shi > 1)
		shi = 1;
	if (dash[0] > half) {
		float m = mod1(fx - dash[2], dash[1]);

		dop = sstep(0, half, m) * (1 - sstep(dash[0] - half, dash[0], m));
	}
	k = dop * o * (bright * shi * (1 + shi + 2 * disc) * 0.25f + shi * tri);
	for (i = 0; i < 4; i++)
		out[i] = k * col[i];
}

#define GLOW_MAXT 64
/* the last glows drawn: an item that has not changed (the same box,
 * triangles and uniforms) is not computed again, its texture is drawn */
#define GLOW_NC 4
#define GLOW_KEY (8 + 14 + GLOW_MAXT * 12)
static struct glow_cached {
	int n;			/* floats in key; 0: empty */
	unsigned age;
	float key[GLOW_KEY];
	struct sf_gtex g;
} g_glow[GLOW_NC];
static unsigned g_glow_age;

static int glow_key(const struct sf_prog *p, const struct wv (*t)[3], int nt, const int *box, float *key)
{
	const float *col = U(p, p->u_color), *cs = U(p, p->u_center), *dash = U(p, p->u_dash);
	int n = 0, k, e, i;

	if (nt > GLOW_MAXT)
		return 0;
	for (i = 0; i < 4; i++)
		key[n++] = (float)box[i];
	key[n++] = (float)nt;
	for (i = 0; i < 4; i++)
		key[n++] = col[i];
	key[n++] = cs[0];
	key[n++] = cs[1];
	for (i = 0; i < 3; i++)
		key[n++] = dash[i];
	key[n++] = U1(p, p->u_size, 1);
	key[n++] = U1(p, p->u_border, 1);
	key[n++] = U1(p, p->u_sigma, 1);
	key[n++] = U1(p, p->u_opacity, 1);
	key[n++] = U1(p, p->u_bright, 0);
	for (k = 0; k < nt; k++)
		for (e = 0; e < 3; e++) {
			key[n++] = t[k][e].x;
			key[n++] = t[k][e].y;
			key[n++] = t[k][e].uv[0];
			key[n++] = t[k][e].uv[1];
		}
	return n;
}

static void glow_draw(const struct sf_ctx *c, const struct sf_prog *p, const struct wv (*t)[3], int nt, const float *rect)
{
	float bx0 = 1e9f, by0 = 1e9f, bx1 = -1e9f, by1 = -1e9f;
	int ix0, iy0, ix1, iy1, bw, bh, k, e, x, y;
	uint32_t *buf;
	struct sf_gtex g;
	struct sf_dstate d;
	struct sf_vtx v[6];
	float key[GLOW_KEY];
	int nk, box[4], hit = -1, slot = 0;

	for (k = 0; k < nt; k++)
		for (e = 0; e < 3; e++) {
			if (t[k][e].x < bx0) bx0 = t[k][e].x;
			if (t[k][e].x > bx1) bx1 = t[k][e].x;
			if (t[k][e].y < by0) by0 = t[k][e].y;
			if (t[k][e].y > by1) by1 = t[k][e].y;
		}
	if (bx0 < rect[0]) bx0 = rect[0];
	if (by0 < rect[1]) by0 = rect[1];
	if (bx1 > rect[2]) bx1 = rect[2];
	if (by1 > rect[3]) by1 = rect[3];
	/* whole pixels (an edge a rounding error past one stays on it) */
	ix0 = (int)floorf(bx0 + 1e-3f);
	iy0 = (int)floorf(by0 + 1e-3f);
	ix1 = (int)ceilf(bx1 - 1e-3f);
	iy1 = (int)ceilf(by1 - 1e-3f);
	bw = ix1 - ix0;
	bh = iy1 - iy0;
	if (bw <= 0 || bh <= 0 || bw > SF_SW || bh > SF_SH)
		return;
	box[0] = ix0;
	box[1] = iy0;
	box[2] = bw;
	box[3] = bh;
	nk = glow_key(p, t, nt, box, key);
	for (k = 0; k < GLOW_NC; k++) {
		if (nk && g_glow[k].n == nk && g_glow[k].g.m.bo && !memcmp(g_glow[k].key, key, (size_t)nk * sizeof(float)))
			hit = k;
		if (g_glow[k].age < g_glow[slot].age)
			slot = k;
	}
	if (hit >= 0) {
		g = g_glow[hit].g;
		g_glow[hit].age = ++g_glow_age;
		goto draw;
	}
	buf = calloc((size_t)bw * (size_t)bh, 4);
	if (!buf)
		return;
	/* each triangle: the pixels whose centre is inside, v_texCoord by
	 * barycentric weights (the vertices' w is 1 for Qt's 2D items) */
	for (k = 0; k < nt; k++) {
		const struct wv *a = &t[k][0], *b = &t[k][1], *q = &t[k][2];
		float area = (b->x - a->x) * (q->y - a->y) - (q->x - a->x) * (b->y - a->y);
		int tx0, ty0, tx1, ty1;

		if (fabsf(area) < 1e-6f)
			continue;
		tx0 = (int)floorf(fminf(a->x, fminf(b->x, q->x)));
		ty0 = (int)floorf(fminf(a->y, fminf(b->y, q->y)));
		tx1 = (int)ceilf(fmaxf(a->x, fmaxf(b->x, q->x)));
		ty1 = (int)ceilf(fmaxf(a->y, fmaxf(b->y, q->y)));
		if (tx0 < ix0) tx0 = ix0;
		if (ty0 < iy0) ty0 = iy0;
		if (tx1 > ix1) tx1 = ix1;
		if (ty1 > iy1) ty1 = iy1;
		for (y = ty0; y < ty1; y++)
			for (x = tx0; x < tx1; x++) {
				float px = x + 0.5f, py = y + 0.5f, o[4];
				float w0 = ((b->x - px) * (q->y - py) - (q->x - px) * (b->y - py)) / area;
				float w1 = ((q->x - px) * (a->y - py) - (a->x - px) * (q->y - py)) / area;
				float w2 = 1 - w0 - w1;
				uint32_t r[4];
				int i;

				if (w0 < 0 || w1 < 0 || w2 < 0)
					continue;
				glow_px(p, px, py, w0 * a->uv[0] + w1 * b->uv[0] + w2 * q->uv[0],
					w0 * a->uv[1] + w1 * b->uv[1] + w2 * q->uv[1], o);
				for (i = 0; i < 4; i++) {
					float cl = o[i] < 0 ? 0 : o[i] > 1 ? 1 : o[i];

					r[i] = (uint32_t)(cl * 255.0f + 0.5f);
				}
				buf[(size_t)(y - iy0) * (size_t)bw + (size_t)(x - ix0)] = r[3] << 24 | r[0] << 16 | r[1] << 8 | r[2];
			}
	}
	memset(&g, 0, sizeof(g));
	if (sf_gtex_alloc(&g, bw, bh, 4)) {
		free(buf);
		return;
	}
	sf_twiddle(&g, buf, bw, bh, bw * 4, SF_PX_ARGB8_LE);
	free(buf);
	if (nk) {
		/* kept for the next frames, in place of the oldest */
		sf_gtex_free(&g_glow[slot].g);	/* freed once its scenes are drawn */
		g_glow[slot].g = g;
		g_glow[slot].n = nk;
		g_glow[slot].age = ++g_glow_age;
		memcpy(g_glow[slot].key, key, (size_t)nk * sizeof(float));
		hit = slot;
	}
draw:
	/* one quad over the box, the texture's texels 1:1 */
	memset(&d, 0, sizeof(d));
	d.tex = &g;
	d.clamp_s = d.clamp_t = 1;
	d.atest = 0xe0000000u;
	d.combine = sf_combine(SF_COMB_REPLACE);
	d.isp = isp_for(c, c->blend, c->bsrc, c->bdst, 1, 0);
	{
		float xs[6] = { 0, 1, 0, 1, 1, 0 }, ys[6] = { 0, 0, 1, 0, 1, 1 };
		float su = (float)bw / (float)(1 << g.lw), sv = (float)bh / (float)(1 << g.lh);
		float z = t[0][0].z < 0 ? 0 : t[0][0].z > 1 ? 1 : t[0][0].z;

		for (k = 0; k < 6; k++) {
			float wy = iy0 + ys[k] * bh;

			v[k].x = ix0 + xs[k] * bw;
			v[k].y = c->window ? (float)c->sh - wy : wy;
			v[k].z = z;
			v[k].abgr = 0xffffffffu;
			v[k].u = xs[k] * su;
			v[k].v = ys[k] * sv;
		}
	}
	sf_scene_tris(&d, v, 2);
	if (hit < 0)
		sf_gtex_free(&g);	/* freed once the scene has been drawn (mbx.c) */
}

/* ---- glDraw* ---- */
static int index_at(GLenum itype, const void *idx, int k)
{
	if (!idx)
		return k;
	switch (itype) {
	case GL_UNSIGNED_BYTE: return ((const uint8_t *)idx)[k];
	case GL_UNSIGNED_SHORT: return ((const uint16_t *)idx)[k];
	case GL_UNSIGNED_INT: return (int)((const uint32_t *)idx)[k];
	}
	return k;
}

static void to_window(const struct sf_ctx *c, const struct vout *o, struct wv *w)
{
	const float *p = o->v.p;
	float iw = p[3] != 0 ? 1.0f / p[3] : 1.0f;

	w->x = c->vp[0] + (p[0] * iw + 1) * 0.5f * c->vp[2];
	w->y = c->vp[1] + (p[1] * iw + 1) * 0.5f * c->vp[3];
	w->z = (p[2] * iw + 1) * 0.5f;
	w->w = p[3];
	memcpy(w->c, o->v.c, sizeof(w->c));
	memcpy(w->uv, o->v.uv, sizeof(w->uv));
	memcpy(w->phlc, o->phlc, sizeof(w->phlc));
}

/* the near plane in clip space (w > 0), then to window coordinates */
static int near_clip(const struct sf_ctx *c, const struct vout *v3, struct wv *out)
{
	struct wv a[8], b[8];
	int k, n;

	if (v3[0].v.p[3] > 1e-5f && v3[1].v.p[3] > 1e-5f && v3[2].v.p[3] > 1e-5f) {
		for (k = 0; k < 3; k++)
			to_window(c, &v3[k], &out[k]);
		return 3;
	}
	/* rare (perspective): clip in clip space, then divide */
	for (k = 0; k < 3; k++) {
		const float *p = v3[k].v.p;

		a[k].x = p[0];
		a[k].y = p[1];
		a[k].z = p[2];
		a[k].w = p[3];
		memcpy(a[k].c, v3[k].v.c, sizeof(a[k].c));
		memcpy(a[k].uv, v3[k].v.uv, sizeof(a[k].uv));
		memcpy(a[k].phlc, v3[k].phlc, sizeof(a[k].phlc));
	}
	n = clip_edge(b, a, 3, 3, 1e-5f, 1.0f);
	for (k = 0; k < n; k++) {
		struct vout o;

		memset(&o, 0, sizeof(o));
		o.v.p[0] = b[k].x;
		o.v.p[1] = b[k].y;
		o.v.p[2] = b[k].z;
		o.v.p[3] = b[k].w;
		memcpy(o.v.c, b[k].c, sizeof(o.v.c));
		memcpy(o.v.uv, b[k].uv, sizeof(o.v.uv));
		memcpy(o.phlc, b[k].phlc, sizeof(o.phlc));
		to_window(c, &o, &out[k]);
	}
	return n;
}

static int culled(const struct sf_ctx *c, const struct wv *t)
{
	float area;
	int ccw;

	if (!c->cull)
		return 0;
	if (c->cull_face == GL_FRONT_AND_BACK)
		return 1;
	area = (t[1].x - t[0].x) * (t[2].y - t[0].y) - (t[2].x - t[0].x) * (t[1].y - t[0].y);
	ccw = area > 0;
	if (c->front_face == GL_CW)
		ccw = !ccw;
	return c->cull_face == GL_BACK ? !ccw : ccw;
}

#define VCACHE 4096
static struct vout g_vc[VCACHE];

static void trace_draw(const struct sf_ctx *c, const struct sf_prog *p, const struct pass *ps, int np, int count);

void sf_draw(GLenum mode, int first, int count, int indexed, GLenum itype, const void *idx)
{
	struct sf_ctx *c = sf_cur();
	struct sf_prog *p;
	struct pass ps[MAXP];
	float rect[4];
	int np, j, k, ntri, cached, base = first, glow, ng = 0;
	static struct wv gt[GLOW_MAXT][3];

	if (!c || count <= 0)
		return;
	if (!c->window && !c->scene_target)
		return;		/* a pbuffer: nothing is shown from it */
	p = sf_prog_get(c->prog);
	if (!p || !p->linked)
		return;
	if (mode != GL_TRIANGLES && mode != GL_TRIANGLE_STRIP && mode != GL_TRIANGLE_FAN) {
		static int said;

		if (!said++)
			sf_log("lines and points are not drawn (mode %u)", mode);
		return;
	}
	if (indexed && c->elem_buf) {
		struct sf_buf *b = sf_buf_get(c->elem_buf);
		size_t isz = itype == GL_UNSIGNED_BYTE ? 1 : itype == GL_UNSIGNED_INT ? 4 : 2;

		if (!b || !b->data || (uintptr_t)idx + (size_t)count * isz > (size_t)b->size)
			return;
		idx = b->data + (uintptr_t)idx;
	} else if (indexed && !idx) {
		return;
	}
	if (c->scene_target) {
		struct sf_fbo *f = sf_fbo_get(c->scene_target);

		if (f)
			f->blit_src = blit_of(c, p, mode, first, count, indexed);
	}
	glow = p->fkind == SF_F_GLOW;
	np = glow ? 0 : build_passes(c, p, ps);
	if (!glow && np <= 0)
		return;
	/* the passes after the first draw on the first's pixels, at the same
	 * depth: LESS (GREATER) would fail there, so LEQUAL (GEQUAL), and the
	 * depth is not written again (an app's opaque wallpaper: its glass) */
	for (j = 1; j < np; j++) {
		uint32_t z = (ps[j].d.isp >> 9) & 7u;

		z = z == 1u ? 3u : z == 4u ? 6u : z;
		ps[j].d.isp = (ps[j].d.isp & ~(7u << 9)) | z << 9 | 0x80u;
	}
	/* the rectangle: the viewport (GL does not clip to it, but nothing
	 * outside it is meant to show), the scissor, the target */
	rect[0] = 0;
	rect[1] = 0;
	rect[2] = (float)c->sw;
	rect[3] = (float)c->sh;
	if (c->scissor_test) {
		if (c->sc[0] > rect[0]) rect[0] = (float)c->sc[0];
		if (c->sc[1] > rect[1]) rect[1] = (float)c->sc[1];
		if (c->sc[0] + c->sc[2] < rect[2]) rect[2] = (float)(c->sc[0] + c->sc[2]);
		if (c->sc[1] + c->sc[3] < rect[3]) rect[3] = (float)(c->sc[1] + c->sc[3]);
		if (rect[2] <= rect[0] || rect[3] <= rect[1])
			return;
	}
	/* run the vertex shader once per vertex: the range the draw uses */
	if (indexed) {
		int lo = 1 << 30, hi = -1, x;

		for (k = 0; k < count; k++) {
			x = index_at(itype, idx, k);
			if (x < lo) lo = x;
			if (x > hi) hi = x;
		}
		base = lo;
		cached = hi >= lo && hi - lo + 1 <= VCACHE;
		if (cached)
			for (x = lo; x <= hi; x++)
				vshade(c, p, x, &g_vc[x - lo]);
	} else {
		cached = count <= VCACHE;
		if (cached)
			for (k = 0; k < count; k++)
				vshade(c, p, first + k, &g_vc[k]);
	}
	for (j = 0; j < np; j++)
		g_nout[j] = 0;
	ntri = mode == GL_TRIANGLES ? count / 3 : count - 2;
	for (k = 0; k < ntri; k++) {
		struct vout v3[3];
		struct wv w[8];
		int i3[3], n, e;

		if (mode == GL_TRIANGLES) {
			i3[0] = 3 * k; i3[1] = 3 * k + 1; i3[2] = 3 * k + 2;
		} else if (mode == GL_TRIANGLE_STRIP) {
			if (k & 1) { i3[0] = k + 1; i3[1] = k; i3[2] = k + 2; }
			else { i3[0] = k; i3[1] = k + 1; i3[2] = k + 2; }
		} else {
			i3[0] = 0; i3[1] = k + 1; i3[2] = k + 2;
		}
		for (e = 0; e < 3; e++) {
			int vi = indexed ? index_at(itype, idx, i3[e]) : first + i3[e];

			if (cached)
				v3[e] = g_vc[vi - base];
			else
				vshade(c, p, vi, &v3[e]);
		}
		n = near_clip(c, v3, w);
		if (n < 3)
			continue;
		if (n == 3 && culled(c, w))
			continue;
		for (e = 1; e + 1 < n; e++) {
			struct wv t3[3] = { w[0], w[e], w[e + 1] };

			if (glow) {
				if (ng < GLOW_MAXT)
					memcpy(gt[ng++], t3, sizeof(t3));
				continue;
			}
			put_tri(c, p, ps, np, t3, rect);
		}
		if (g_nout[0] >= (MAXTRI - 8) * 3) {
			/* a long draw: send what there is and go on */
			for (j = 0; j < np; j++) {
				sf_scene_tris(&ps[j].d, g_out[j], g_nout[j] / 3);
				g_nout[j] = 0;
			}
		}
	}
	if (sf_trace_on())
		trace_draw(c, p, ps, glow ? 0 : np, count);
	for (j = 0; j < np; j++)
		if (g_nout[j])
			sf_scene_tris(&ps[j].d, g_out[j], g_nout[j] / 3);
	if (glow && ng)
		glow_draw(c, p, (const struct wv (*)[3])gt, ng, rect);
	c->frame_open = 1;
}

/* ---- SFGL_TRACE ---- */
static int g_tr = -1;
static char *g_trb;
static size_t g_trn, g_trcap;

int sf_trace_on(void)
{
	if (g_tr < 0)
		g_tr = getenv("SFGL_TRACE") != NULL;
	return g_tr;
}

void sf_trace(const char *fmt, ...)
{
	char b[400];
	va_list ap;
	int n;

	if (!sf_trace_on())
		return;
	va_start(ap, fmt);
	n = vsnprintf(b, sizeof(b), fmt, ap);
	va_end(ap);
	if (n <= 0)
		return;
	if ((size_t)n >= sizeof(b))
		n = sizeof(b) - 1;
	if (g_trn + (size_t)n + 1 > g_trcap) {
		size_t cap = g_trcap ? g_trcap * 2 : 65536;
		char *nb;

		while (cap < g_trn + (size_t)n + 1)
			cap *= 2;
		if (cap > (4u << 20) || !(nb = realloc(g_trb, cap)))
			return;
		g_trb = nb;
		g_trcap = cap;
	}
	memcpy(g_trb + g_trn, b, (size_t)n);
	g_trn += (size_t)n;
}

void sf_trace_frame(int w, int h)
{
	char path[64], cmd[128];
	FILE *f;
	int fd;
	ssize_t r;

	if (!sf_trace_on())
		return;
#ifdef SF_ANDROID
	snprintf(path, sizeof(path), "/data/local/tmp/sfgl-trace-%d-%dx%d.txt", (int)getpid(), w, h);
#else
	snprintf(path, sizeof(path), "/tmp/sfgl-trace-%d-%dx%d.txt", (int)getpid(), w, h);
#endif
	cmd[0] = 0;
	fd = open("/proc/self/cmdline", O_RDONLY | O_CLOEXEC);
	if (fd >= 0) {
		r = read(fd, cmd, sizeof(cmd) - 1);
		cmd[r > 0 ? r : 0] = 0;
		close(fd);
	}
	/* every frame, appended, the first 512 KB of each window */
	f = fopen(path, "a");
	if (f) {
		if (ftell(f) < (512L << 10)) {
			static int frame;

			fprintf(f, "%s frame %d\n", cmd, frame++);
			if (g_trn)
				fwrite(g_trb, 1, g_trn, f);
		}
		fclose(f);
	}
	g_trn = 0;
}

static void trace_draw(const struct sf_ctx *c, const struct sf_prog *p, const struct pass *ps, int np, int count)
{
	float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
	const float *uc = U(p, p->u_color);
	int k;

	for (k = 0; k < g_nout[0]; k++) {
		const struct sf_vtx *v = &g_out[0][k];

		if (v->x < x0) x0 = v->x;
		if (v->x > x1) x1 = v->x;
		if (v->y < y0) y0 = v->y;
		if (v->y > y1) y1 = v->y;
	}
	sf_trace("draw tgt %u v%d f%d n%d np%d out%d blend %d %04x %04x depth %d %04x %d cm %d%d%d%d sc %d (%d,%d %dx%d) box %.1f,%.1f-%.1f,%.1f c0 %08x op %.3f col %.3f %.3f %.3f %.3f",
		 c->scene_target, p->vkind, p->fkind, count, np, g_nout[0], c->blend, c->bsrc, c->bdst, c->depth_test,
		 c->depth_func, c->depth_mask, c->cmask[0], c->cmask[1], c->cmask[2], c->cmask[3], c->scissor_test,
		 c->sc[0], c->sc[1], c->sc[2], c->sc[3], x0, y0, x1, y1, g_nout[0] ? g_out[0][0].abgr : 0,
		 U1(p, p->u_opacity, -1), uc[0], uc[1], uc[2], uc[3]);
	for (k = 0; k < np; k++) {
		float u0 = 1e9f, u1 = -1e9f, v0 = 1e9f, v1 = -1e9f;
		int i;

		for (i = 0; i < g_nout[k]; i++) {
			const struct sf_vtx *v = &g_out[k][i];

			if (v->u < u0) u0 = v->u;
			if (v->u > u1) u1 = v->u;
			if (v->v < v0) v0 = v->v;
			if (v->v > v1) v1 = v->v;
		}
		sf_trace(" | isp %08x comb %08x", ps[k].d.isp, ps[k].d.combine);
		if (ps[k].d.tex)
			sf_trace(" tex %dx%d fmt %02x pic %.3fx%.3f uv %.3f..%.3f %.3f..%.3f clamp %d%d", 1 << ps[k].d.tex->lw,
				 1 << ps[k].d.tex->lh, ps[k].d.tex->fmt, ps[k].su, ps[k].sv, u0, u1, v0, v1, ps[k].d.clamp_s,
				 ps[k].d.clamp_t);
	}
	sf_trace("\n");
}

/* glClear: a quad over the scissor box (or the surface) */
void sf_clear(GLbitfield mask)
{
	struct sf_ctx *c = sf_cur();
	struct sf_dstate d;
	struct sf_vtx v[6];
	float x0 = 0, y0 = 0, x1, y1, z = 1;
	uint32_t col;
	int k, colour = (mask & GL_COLOR_BUFFER_BIT) != 0, depth = (mask & GL_DEPTH_BUFFER_BIT) != 0;

	if (!c || (!colour && !depth) || (!c->window && !c->scene_target))
		return;
	if (colour && c->scene_target) {
		struct sf_fbo *f = sf_fbo_get(c->scene_target);

		if (f)
			f->blit_src = 0;
	}
	x1 = (float)c->sw;
	y1 = (float)c->sh;
	sf_trace("clear tgt %u colour %d depth %d (%.3f %.3f %.3f %.3f) sc %d (%d,%d %dx%d) cm %d%d%d%d\n", c->scene_target, colour, depth,
		 c->clear_color[0], c->clear_color[1], c->clear_color[2], c->clear_color[3], c->scissor_test, c->sc[0], c->sc[1],
		 c->sc[2], c->sc[3], c->cmask[0], c->cmask[1], c->cmask[2], c->cmask[3]);
	if (c->scissor_test) {
		x0 = (float)c->sc[0];
		y0 = (float)c->sc[1];
		x1 = (float)(c->sc[0] + c->sc[2]);
		y1 = (float)(c->sc[1] + c->sc[3]);
		if (x0 < 0) x0 = 0;
		if (y0 < 0) y0 = 0;
		if (x1 > c->sw) x1 = (float)c->sw;
		if (y1 > c->sh) y1 = (float)c->sh;
		if (x1 <= x0 || y1 <= y0)
			return;
	}
	if (c->window) {
		float t = y0;

		y0 = (float)c->sh - y1;
		y1 = (float)c->sh - t;
	}
	memset(&d, 0, sizeof(d));
	d.atest = 0xe0000000u;
	d.cmask = colour ? cmask_bits(c) : 0x1e0u;
	/* every channel masked: only depth (bit 8 of the ISP word, as the driver) */
	d.isp = sf_isp(0, GL_ONE, GL_ZERO, GL_ALWAYS, depth && c->depth_mask, 0, 0);
	if (!colour || d.cmask == 0x1e0u)
		d.isp |= 1u << 8;
	else if (d.cmask)
		d.isp |= 1u << 14;
	col = abgr(c->clear_color);
	{
		float xs[6] = { x0, x1, x0, x1, x1, x0 }, ys[6] = { y0, y0, y1, y0, y1, y1 };

		for (k = 0; k < 6; k++) {
			v[k].x = xs[k];
			v[k].y = ys[k];
			v[k].z = z;
			v[k].abgr = col;
			v[k].u = v[k].v = 0;
		}
	}
	sf_scene_tris(&d, v, 2);
	c->frame_open = 1;
}
