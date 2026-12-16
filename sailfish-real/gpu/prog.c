// SPDX-License-Identifier: MIT
/*
 * sfgl's shaders: what a linked program's GLSL is, as the MBX's fixed
 * function can do it. Each shader is matched on its source (shaders.inc:
 * hashes of the ones Sailfish's home screen and apps compile, without whitespace); a shader
 * not in the list is judged by what it uses (texture2D, an opacity, a
 * colour varying) and logged once. The program's attributes and uniforms
 * come from the declarations in the sources.
 */
#include "sfgl.h"

struct sf_known {
	int kind;
	uint64_t hash;		/* FNV-1a of norm(source) */
};
#include "shaders.inc"

/* the source without comments, whitespace and Qt's precision prelude */
static char *norm(const char *s)
{
	static const char pre[] = "#ifndefGL_FRAGMENT_PRECISION_HIGH#definehighpmediump#endif";
	size_t n = strlen(s), k = 0, pl = sizeof(pre) - 1;
	char *o = malloc(n + 1), *p;

	if (!o)
		return NULL;
	while (*s) {
		if (s[0] == '/' && s[1] == '/') {
			while (*s && *s != '\n')
				s++;
		} else if (s[0] == '/' && s[1] == '*') {
			s += 2;
			while (*s && !(s[0] == '*' && s[1] == '/'))
				s++;
			if (*s)
				s += 2;
		} else {
			if (*s != ' ' && *s != '\t' && *s != '\n' && *s != '\r')
				o[k++] = *s;
			s++;
		}
	}
	o[k] = 0;
	p = strstr(o, pre);
	if (p)
		memmove(p, p + pl, strlen(p + pl) + 1);
	return o;
}

/* ---- declarations: "attribute|uniform [precision] type name[n];" ---- */
static GLenum type_of(const char *t)
{
	if (!strcmp(t, "float")) return GL_FLOAT;
	if (!strcmp(t, "vec2")) return GL_FLOAT_VEC2;
	if (!strcmp(t, "vec3")) return GL_FLOAT_VEC3;
	if (!strcmp(t, "vec4")) return GL_FLOAT_VEC4;
	if (!strcmp(t, "mat2")) return GL_FLOAT_MAT2;
	if (!strcmp(t, "mat3")) return GL_FLOAT_MAT3;
	if (!strcmp(t, "mat4")) return GL_FLOAT_MAT4;
	if (!strcmp(t, "sampler2D")) return GL_SAMPLER_2D;
	if (!strcmp(t, "int")) return GL_INT;
	if (!strcmp(t, "bool")) return GL_BOOL;
	return 0;
}

static int word(const char **s, char *out, int max)
{
	int n = 0;

	while (**s == ' ' || **s == '\t' || **s == '\n' || **s == '\r')
		(*s)++;
	while ((**s >= 'a' && **s <= 'z') || (**s >= 'A' && **s <= 'Z') || (**s >= '0' && **s <= '9') || **s == '_') {
		if (n < max - 1)
			out[n++] = **s;
		(*s)++;
	}
	out[n] = 0;
	return n;
}

static void decls(struct sf_prog *p, const char *src)
{
	const char *s = src;
	char w[48], t[48], name[48];

	while (*s) {
		/* "attribute" and "uniform" are reserved words: they only start declarations */
		if (!word(&s, w, sizeof(w))) {
			if (*s)
				s++;
			continue;
		}
		if (strcmp(w, "attribute") && strcmp(w, "uniform"))
			continue;
		if (!word(&s, t, sizeof(t)))
			continue;
		if (!strcmp(t, "lowp") || !strcmp(t, "mediump") || !strcmp(t, "highp"))
			if (!word(&s, t, sizeof(t)))
				continue;
		/* "uniform highp vec2 a, b;" */
		for (;;) {
			int count = 1, i;

			if (!word(&s, name, sizeof(name)))
				break;
			while (*s == ' ')
				s++;
			if (*s == '[') {
				count = atoi(s + 1);
				while (*s && *s != ']')
					s++;
				if (*s)
					s++;
			}
			if (w[0] == 'a') {
				for (i = 0; i < p->nattr && strcmp(p->attr[i], name); i++)
					;
				if (i == p->nattr && p->nattr < SF_MAXA) {
					snprintf(p->attr[p->nattr], sizeof(p->attr[0]), "%s", name);
					p->attr_loc[p->nattr] = -1;
					p->nattr++;
				}
			} else {
				for (i = 0; i < p->nuni && strcmp(p->u[i].name, name); i++)
					;
				if (i == p->nuni && p->nuni < SF_MAXU) {
					struct sf_uniform *u = &p->u[p->nuni++];

					memset(u, 0, sizeof(*u));
					snprintf(u->name, sizeof(u->name), "%s", name);
					u->type = type_of(t);
					u->count = count < 1 ? 1 : count;
				}
			}
			while (*s == ' ')
				s++;
			if (*s == ',') {
				s++;
				continue;
			}
			break;
		}
	}
}

static int uni(const struct sf_prog *p, const char *a, const char *b)
{
	int i;

	for (i = 0; i < p->nuni; i++)
		if (!strcmp(p->u[i].name, a) || (b && !strcmp(p->u[i].name, b)))
			return i;
	return -1;
}

static int uni_type(const struct sf_prog *p, GLenum t, int nth)
{
	int i;

	for (i = 0; i < p->nuni; i++)
		if (p->u[i].type == t && nth-- == 0)
			return i;
	return -1;
}

static int attr(const struct sf_prog *p, const char *const *names)
{
	int i, k;

	for (k = 0; names[k]; k++)
		for (i = 0; i < p->nattr; i++)
			if (!strcmp(p->attr[i], names[k]))
				return i;
	return -1;
}

int sf_prog_parse(struct sf_prog *p, const char *vs, const char *fs)
{
	p->nattr = 0;
	p->nuni = 0;
	decls(p, vs);
	decls(p, fs);
	return 0;
}

static uint64_t fnv1a(const char *s)
{
	uint64_t h = 0xcbf29ce484222325ull;

	for (; *s; s++) {
		h ^= (uint8_t)*s;
		h *= 0x100000001b3ull;
	}
	return h;
}

static int known(const struct sf_known *k, size_t n, const char *src)
{
	char *s = norm(src);
	uint64_t h;
	size_t i;

	if (!s)
		return 0;
	h = fnv1a(s);
	free(s);
	for (i = 0; i < n; i++)
		if (k[i].hash == h)
			return k[i].kind;
	return 0;
}

/* a shader not in the list: what it uses */
static int guess_fs(const char *fs)
{
	int ntex = 0;
	const char *s = fs;

	while ((s = strstr(s, "texture2D")))
		ntex++, s += 9;
	if (strstr(fs, "smoothstep(alphaMin"))
		return SF_F_DFTEXT;
	if (!ntex)
		return strstr(fs, "varying") && strstr(fs, "= color") ? SF_F_VCOLOR : SF_F_UCOLOR;
	if (strstr(fs, ".rgb, 1)") || strstr(fs, ".rgb,1)"))
		return SF_F_TEX_RGB_OP;
	if (strstr(fs, ").a") && strstr(fs, "color"))
		return SF_F_TEXMASK;
	if (strstr(fs, "pacity"))
		return SF_F_TEX_OP;
	return SF_F_TEX;
}

void sf_prog_classify(struct sf_prog *p, const char *vs, const char *fs)
{
	/* (vertexCoordsArray, textureCoordArray: Qt's paint engine, whose blit
	 * grows the native-text glyph caches: without its coordinates every
	 * pixel read texel (0, 0) and the grown cache was empty: a Calculator's
	 * digits went at the first new glyph, kit-20 on the iPod) */
	static const char *const pos[] = { "qt_VertexPosition", "vertexCoord", "vCoord", "qt_Vertex", "vertex", "a_position",
					   "vertexCoordsArray", "aVertexCoord", "aVertex", NULL };
	static const char *const tc[] = { "qt_VertexTexCoord", "tCoord", "qt_MultiTexCoord0", "a_texCoord", "texCoord",
					  "textureCoordArray", "aTexCoord", NULL };
	static const char *const col[] = { "vertexColor", NULL };
	static const char *const ord[] = { "_qt_order", NULL };
	static const char *const off[] = { "vertexOffset", NULL };
	int i;

	p->vkind = known(vs_known, sizeof(vs_known) / sizeof(vs_known[0]), vs);
	if (!p->vkind)
		p->vkind = known(vs_gecko, sizeof(vs_gecko) / sizeof(vs_gecko[0]), vs);
	p->fkind = known(fs_known, sizeof(fs_known) / sizeof(fs_known[0]), fs);
	if (!p->fkind)
		p->fkind = known(fs_gecko, sizeof(fs_gecko) / sizeof(fs_gecko[0]), fs);
	if (!p->vkind) {
		p->vkind = SF_V_UNKNOWN;
		sf_log("a vertex shader not seen before (drawn with its matrix and first texture coordinate):\n%s", vs);
	}
	if (!p->fkind) {
		p->fkind = guess_fs(fs);
		sf_log("a fragment shader not seen before (drawn as kind %d):\n%s", p->fkind, fs);
	}
	p->u_matrix = uni(p, "qt_Matrix", "matrix");
	if (p->u_matrix < 0)
		p->u_matrix = uni(p, "uMatrixProj", NULL);
	if (p->u_matrix < 0)
		p->u_matrix = uni_type(p, GL_FLOAT_MAT4, 0);
	p->u_opacity = uni(p, "qt_Opacity", "opacity");
	if (p->u_opacity < 0)
		p->u_opacity = uni(p, "uLayerOpacity", NULL);
	p->u_color = uni(p, "color", "uRenderColor");
	/* Gecko's layers: quad (the unit square to the layer's rectangle),
	 * the layer's own transform, the render target's offset */
	p->u_quad = uni(p, "uLayerQuadTransform", NULL);
	p->u_layer = uni(p, "uLayerTransform", NULL);
	p->u_rto = uni(p, "uRenderTargetOffset", NULL);
	p->u_zrange = uni(p, "_qt_zRange", NULL);
	p->u_scale = uni(p, "textureScale", "texScale");
	if (p->u_scale < 0)
		p->u_scale = uni(p, "sizeRatio", NULL);
	p->u_offset = uni(p, "texOffset", "offset");
	p->u_pixel = uni(p, "pixelSize", NULL);
	p->u_amin = uni(p, "alphaMin", NULL);
	p->u_amax = uni(p, "alphaMax", NULL);
	p->u_hlc = uni(p, "hlc", NULL);
	p->u_hla = uni(p, "highlightColorAlpha", NULL);
	p->u_wpo = uni(p, "wpo", NULL);
	p->u_ratio = uni(p, "ratio", NULL);
	p->u_galpha = uni(p, "glassAlpha", NULL);
	p->u_gsizeinv = uni(p, "glassTextureSizeInv", NULL);
	p->u_ssizeinv = uni(p, "screenSizeInv", NULL);
	p->u_off2 = uni(p, "offset", NULL);
	p->u_center = uni(p, "centersize", NULL);
	p->u_border = uni(p, "border", NULL);
	p->u_sigma = uni(p, "sigma", NULL);
	p->u_bright = uni(p, "brightness", NULL);
	p->u_dash = uni(p, "dash", NULL);
	p->u_size = uni(p, "size", NULL);
	p->u_slope = uni(p, "slope", NULL);
	p->u_dir = uni(p, "direction", NULL);
	p->u_cfac = uni(p, "clampFactor", NULL);
	p->u_cmin = uni(p, "clampMin", NULL);
	p->u_cmax = uni(p, "clampMax", NULL);
	/* textures: the glass shaders by name, the rest in order */
	p->u_tex[0] = uni(p, "wallpaperTexture", NULL);
	p->u_tex[1] = uni(p, "glassTexture", NULL);
	p->u_tex[2] = uni(p, "maskTexture", NULL);
	if (p->u_tex[0] < 0 && uni(p, "uTexture", NULL) >= 0) {
		/* Gecko: its mask (declared first) is not drawn yet */
		p->u_tex[0] = uni(p, "uTexture", NULL);
		p->u_tex[2] = uni(p, "uMaskTexture", NULL);
	} else if (p->u_tex[0] < 0) {
		for (i = 0; i < 3; i++)
			p->u_tex[i] = uni_type(p, GL_SAMPLER_2D, i);
	}
	p->a_pos = attr(p, pos);
	if (p->a_pos < 0 && p->nattr)
		p->a_pos = 0;
	p->a_tc = attr(p, tc);
	p->a_color = attr(p, col);
	p->a_order = attr(p, ord);
	p->a_offset = attr(p, off);
}
