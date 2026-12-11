// SPDX-License-Identifier: MIT
/*
 * sfgl on the build machine, with a fake /dev/mbx: the calls Qt Quick makes
 * (EGL setup, programs from Sailfish's own shaders, textures, client arrays
 * and buffer objects, draws, a swap), then the scene words the GPU would get
 * decoded and checked: where the triangles are, which combiner, which colour.
 *   cc -DMBX_OPEN=host_open -DMBX_IOCTL=host_ioctl -DMBX_MMAP=host_mmap \
 *      -DMBX_MUNMAP=host_munmap -I sailfish-real/gpu ... (tests/sfgl_host_test.sh)
 * Ends with SFGL_HOST_OK or SFGL_HOST_FAIL.
 */
#include "sfgl.h"

/* the egl and gl entry points the test calls */
EGLDisplay eglGetDisplay(EGLNativeDisplayType);
EGLBoolean eglInitialize(EGLDisplay, EGLint *, EGLint *);
EGLBoolean eglChooseConfig(EGLDisplay, const EGLint *, EGLConfig *, EGLint, EGLint *);
EGLSurface eglCreateWindowSurface(EGLDisplay, EGLConfig, EGLNativeWindowType, const EGLint *);
EGLContext eglCreateContext(EGLDisplay, EGLConfig, EGLContext, const EGLint *);
EGLBoolean eglMakeCurrent(EGLDisplay, EGLSurface, EGLSurface, EGLContext);
EGLBoolean eglSwapBuffers(EGLDisplay, EGLSurface);
sf_proc eglGetProcAddress(const char *);
GLuint glCreateShader(GLenum);
void glShaderSource(GLuint, GLsizei, const GLchar *const *, const GLint *);
void glCompileShader(GLuint);
void glGetShaderiv(GLuint, GLenum, GLint *);
GLuint glCreateProgram(void);
void glAttachShader(GLuint, GLuint);
void glBindAttribLocation(GLuint, GLuint, const GLchar *);
void glLinkProgram(GLuint);
void glGetProgramiv(GLuint, GLenum, GLint *);
GLint glGetUniformLocation(GLuint, const GLchar *);
GLint glGetAttribLocation(GLuint, const GLchar *);
void glUseProgram(GLuint);
void glCopyTexSubImage2D(GLenum, GLint, GLint, GLint, GLint, GLint, GLsizei, GLsizei);
void glUniformMatrix4fv(GLint, GLsizei, GLboolean, const GLfloat *);
void glUniform1f(GLint, GLfloat);
void glUniform1i(GLint, GLint);
void glUniform2f(GLint, GLfloat, GLfloat);
void glUniform4f(GLint, GLfloat, GLfloat, GLfloat, GLfloat);
void glGenTextures(GLsizei, GLuint *);
void glBindTexture(GLenum, GLuint);
void glTexImage2D(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const GLvoid *);
void glTexParameteri(GLenum, GLenum, GLint);
void glActiveTexture(GLenum);
void glVertexAttribPointer(GLuint, GLint, GLenum, GLboolean, GLsizei, const GLvoid *);
void glEnableVertexAttribArray(GLuint);
void glDisableVertexAttribArray(GLuint);
void glVertexAttrib1f(GLuint, GLfloat);
void glGenBuffers(GLsizei, GLuint *);
void glBindBuffer(GLenum, GLuint);
void glBufferData(GLenum, GLsizeiptr, const GLvoid *, GLenum);
void glViewport(GLint, GLint, GLsizei, GLsizei);
void glClearColor(GLclampf, GLclampf, GLclampf, GLclampf);
void glClear(GLbitfield);
void glEnable(GLenum);
void glDisable(GLenum);
void glBlendFunc(GLenum, GLenum);
void glDepthFunc(GLenum);
void glDepthMask(GLboolean);
void glDrawArrays(GLenum, GLint, GLsizei);
void glDrawElements(GLenum, GLsizei, GLenum, const GLvoid *);
GLenum glGetError(void);
void glGenFramebuffers(GLsizei, GLuint *);
void glBindFramebuffer(GLenum, GLuint);
void glFramebufferTexture2D(GLenum, GLenum, GLenum, GLuint, GLint);

/* ---- the fake /dev/mbx ---- */
#define FAKE_FD 77
#define MAXBO 64
static void *g_bo_mem[MAXBO];
static uint32_t g_bo_size[MAXBO];
static int g_nbo_live, g_nbo_new, g_scenes, g_bad;

struct draw {
	int textured;
	int tex_nonzero;	/* the texture's GPU memory holds something */
	uint32_t isp, combine, w0;
	int nv;
	float x0, y0, x1, y1, z;
	uint32_t abgr;
	float u0, v0, u1, v1;
	float vx[64];		/* the first 64 vertices' x and colour */
	uint32_t vc[64];
};
static struct draw g_draws[256];
static int g_ndraws;
static uint32_t g_last_target;

int host_open(const char *p, int f, ...);
int host_ioctl(int fd, unsigned long req, ...);
void *host_mmap(void *a, size_t len, int prot, int flags, int fd, off_t off);
int host_munmap(void *a, size_t len);
int host_open(const char *p, int f, ...)
{
	(void)f;
	return strcmp(p, "/dev/mbx") ? -1 : FAKE_FD;
}

static float fl(uint32_t w)
{
	union { uint32_t u; float f; } x = { w };
	return x.f;
}

static void decode(const struct nano7_mbx_scene2 *sc)
{
	const uint32_t *w = (const uint32_t *)(uintptr_t)sc->words, *segs = (const uint32_t *)(uintptr_t)sc->segs;
	uint32_t off = 0, s;

	g_ndraws = 0;
	g_last_target = sc->target;
	for (s = 0; s < sc->nsegs; s++) {
		const uint32_t *p = w + off;
		uint32_t n = segs[s], k, hdr = 0, vsz;
		struct draw d;

		off += n;
		if (s == 0)
			continue;	/* the driver's first draw */
		memset(&d, 0, sizeof(d));
		d.textured = p[0] == 0x10000077u;
		if (d.textured) {
			uint32_t va = (p[4] & 0xffffffu) << 7, h = (va - 0x00400000u) >> 20, k2;

			d.isp = p[1];
			d.w0 = p[3];
			d.combine = p[5];
			if (h < MAXBO && g_bo_mem[h])
				for (k2 = 0; k2 < g_bo_size[h] / 4; k2++)
					if (((uint32_t *)g_bo_mem[h])[k2]) {
						d.tex_nonzero = 1;
						break;
					}
			hdr = 9;
			vsz = 6;
		} else {
			d.isp = p[1];
			hdr = 6;
			vsz = 4;
		}
		if (p[hdr] != 0x70000000u || p[hdr + 1] != 0xb00b0800u) {
			printf("  bad draw words at segment %u (%08x %08x)\n", s, p[hdr], p[hdr + 1]);
			g_bad++;
			continue;
		}
		hdr += 2;
		d.nv = (int)((n - hdr) / vsz);
		d.x0 = d.y0 = 1e9f;
		d.x1 = d.y1 = -1e9f;
		d.u0 = d.v0 = 1e9f;
		d.u1 = d.v1 = -1e9f;
		for (k = 0; k < (uint32_t)d.nv; k++) {
			const uint32_t *v = p + hdr + k * vsz;
			float x = fl(v[0]), y = fl(v[1]);

			if (x < d.x0) d.x0 = x;
			if (x > d.x1) d.x1 = x;
			if (y < d.y0) d.y0 = y;
			if (y > d.y1) d.y1 = y;
			d.z = fl(v[2]);
			d.abgr = v[3];
			if (k < 64) {
				d.vx[k] = x;
				d.vc[k] = v[3];
			}
			if (d.textured) {
				float u = fl(v[4]), vv = fl(v[5]);

				if (u < d.u0) d.u0 = u;
				if (u > d.u1) d.u1 = u;
				if (vv < d.v0) d.v0 = vv;
				if (vv > d.v1) d.v1 = vv;
			}
		}
		if (g_ndraws < 256)
			g_draws[g_ndraws++] = d;
	}
}

int host_ioctl(int fd, unsigned long req, ...)
{
	va_list ap;
	void *arg;
	int i;

	va_start(ap, req);
	arg = va_arg(ap, void *);
	va_end(ap);
	if (fd != FAKE_FD)
		return -1;
	if (req == NANO7_MBX_INFO) {
		memset(arg, 0, sizeof(struct nano7_mbx_info));
		return 0;
	}
	if (req == NANO7_MBX_BO_NEW) {
		struct nano7_mbx_bo *b = arg;

		for (i = 1; i < MAXBO && g_bo_mem[i]; i++)
			;
		if (i == MAXBO)
			return -1;
		g_bo_mem[i] = calloc(1, b->size);
		g_bo_size[i] = b->size;
		b->handle = (uint32_t)i;
		b->gpu_va = 0x00400000u + (uint32_t)i * 0x00100000u;
		b->mmap_off = (uint64_t)i << 20;
		g_nbo_live++;
		g_nbo_new++;
		return 0;
	}
	if (req == NANO7_MBX_BO_FREE) {
		uint32_t h = *(uint32_t *)arg;

		if (h && h < MAXBO && g_bo_mem[h]) {
			free(g_bo_mem[h]);
			g_bo_mem[h] = NULL;
			g_nbo_live--;
		}
		return 0;
	}
	if (req == NANO7_MBX_SCENE2) {
		g_scenes++;
		decode(arg);
		return 0;
	}
	return -1;
}

void *host_mmap(void *a, size_t len, int prot, int flags, int fd, off_t off)
{
	uint32_t h = (uint32_t)(off >> 20);

	(void)a; (void)len; (void)prot; (void)flags;
	return fd == FAKE_FD && h < MAXBO && g_bo_mem[h] ? g_bo_mem[h] : MAP_FAILED;
}

int host_munmap(void *a, size_t len)
{
	(void)a; (void)len;
	return 0;
}

/* ---- five of Qt 5.2's own scene graph shaders (qtdeclarative, LGPL-3.0),
 * as Sailfish's Qt compiles them: test input only ---- */
static const char *VS_TEX =
	"uniform highp mat4 qt_Matrix;\nattribute highp vec4 qt_VertexPosition;\nattribute highp vec2 qt_VertexTexCoord;\n"
	"varying highp vec2 qt_TexCoord;\nattribute highp float _qt_order;\nuniform highp float _qt_zRange;\n"
	"void main()\n{\n    qt_TexCoord = qt_VertexTexCoord;\n    gl_Position = qt_Matrix * qt_VertexPosition;\n"
	"    gl_Position.z = (gl_Position.z * _qt_zRange + _qt_order) * gl_Position.w;\n}";
static const char *FS_TEX_OP =
	"#ifndef GL_FRAGMENT_PRECISION_HIGH\n#define highp mediump\n#endif\nvarying highp vec2 qt_TexCoord;\n"
	"uniform sampler2D qt_Texture;\nuniform lowp float qt_Opacity;\nvoid main() {\n"
	"    gl_FragColor = texture2D(qt_Texture, qt_TexCoord) * qt_Opacity;\n}";
static const char *VS_VCOLOR =
	"attribute highp vec4 vertexCoord;\nattribute highp vec4 vertexColor;\n\nuniform highp mat4 matrix;\n"
	"uniform highp float opacity;\n\nvarying lowp vec4 color;\n\nattribute highp float _qt_order;\n"
	"uniform highp float _qt_zRange;\nvoid main()\n{\n    gl_Position = matrix * vertexCoord;\n"
	"    color = vertexColor * opacity;\n    gl_Position.z = (gl_Position.z * _qt_zRange + _qt_order) * gl_Position.w;\n}";
static const char *FS_VCOLOR =
	"#ifndef GL_FRAGMENT_PRECISION_HIGH\n#define highp mediump\n#endif\nvarying lowp vec4 color;\n\nvoid main()\n{\n"
	"    gl_FragColor = color;\n}";
static const char *VS_DF =
	"uniform highp mat4 matrix;\nuniform highp vec2 textureScale;\n\nattribute highp vec4 vCoord;\n"
	"attribute highp vec2 tCoord;\n\nvarying highp vec2 sampleCoord;\n\nattribute highp float _qt_order;\n"
	"uniform highp float _qt_zRange;\nvoid main()\n{\n     sampleCoord = tCoord * textureScale;\n"
	"     gl_Position = matrix * vCoord;\n    gl_Position.z = (gl_Position.z * _qt_zRange + _qt_order) * gl_Position.w;\n}";
static const char *FS_DF =
	"#ifndef GL_FRAGMENT_PRECISION_HIGH\n#define highp mediump\n#endif\nvarying highp vec2 sampleCoord;\n\n"
	"uniform mediump sampler2D _qt_texture;\nuniform lowp vec4 color;\nuniform mediump float alphaMin;\n"
	"uniform mediump float alphaMax;\n\nvoid main()\n{\n    gl_FragColor = color * smoothstep(alphaMin,\n"
	"                                      alphaMax,\n                                      texture2D(_qt_texture, sampleCoord).a);\n}";

static const char *VS_TEXMASK =
	"uniform highp mat4 matrix;\nuniform highp vec2 textureScale;\n\nattribute highp vec4 vCoord;\n"
	"attribute highp vec2 tCoord;\n\nvarying highp vec2 sampleCoord;\n\nvoid main()\n{\n"
	"     sampleCoord = tCoord * textureScale;\n     gl_Position = matrix * vCoord;\n}";
static const char *FS_TEXMASK =
	"#ifndef GL_FRAGMENT_PRECISION_HIGH\n#define highp mediump\n#endif\nvarying highp vec2 sampleCoord;\n\n"
	"uniform lowp sampler2D _qt_texture;\nuniform lowp vec4 color;\n\nvoid main()\n{\n"
	"    gl_FragColor = color * texture2D(_qt_texture, sampleCoord).a;\n}";

/* a texel of a twiddled texture (as mbx.c's sf_twiddle_sub places it) */
static uint32_t texel(const struct sf_gtex *t, unsigned X, unsigned Y)
{
	int lw = t->lw, lh = t->lh, m = lw < lh ? lw : lh, b;
	unsigned i = 0;

	for (b = 0; b < m; b++)
		i |= ((Y >> b) & 1u) << (2 * b) | ((X >> b) & 1u) << (2 * b + 1);
	if (lw > m)
		i |= (X >> m) << (2 * m);
	else if (lh > m)
		i |= (Y >> m) << (2 * m);
	return ((const uint32_t *)t->m.map)[i];
}

static GLuint program(const char *vs, const char *fs, const char *const *attrs)
{
	GLuint v = glCreateShader(GL_VERTEX_SHADER), f = glCreateShader(GL_FRAGMENT_SHADER), p = glCreateProgram();
	GLint ok = 0;
	int i;

	glShaderSource(v, 1, &vs, NULL);
	glCompileShader(v);
	glGetShaderiv(v, GL_COMPILE_STATUS, &ok);
	if (!ok) { printf("  vertex shader did not compile\n"); g_bad++; }
	glShaderSource(f, 1, &fs, NULL);
	glCompileShader(f);
	glGetShaderiv(f, GL_COMPILE_STATUS, &ok);
	if (!ok) { printf("  fragment shader did not compile\n"); g_bad++; }
	glAttachShader(p, v);
	glAttachShader(p, f);
	for (i = 0; attrs[i]; i++)
		glBindAttribLocation(p, (GLuint)i, attrs[i]);
	glLinkProgram(p);
	ok = 0;
	glGetProgramiv(p, GL_LINK_STATUS, &ok);
	if (!ok) { printf("  program did not link\n"); g_bad++; }
	return p;
}

static void check(int cond, const char *what)
{
	printf("  %s %s\n", cond ? "ok  " : "FAIL", what);
	if (!cond)
		g_bad++;
}

/* Qt's projection for a 240 x 432 window: x 0..240 -> -1..1, y 0..432 -> 1..-1 */
static const float ORTHO[16] = { 2.0f / 240, 0, 0, 0, 0, -2.0f / 432, 0, 0, 0, 0, -1, 0, -1, 1, 0, 1 };

int main(void)
{
	static const char *const tex_attrs[] = { "qt_VertexPosition", "qt_VertexTexCoord", "_qt_order", NULL };
	static const char *const col_attrs[] = { "vertexCoord", "vertexColor", "_qt_order", NULL };
	static const char *const df_attrs[] = { "vCoord", "tCoord", "_qt_order", NULL };
	EGLDisplay d = eglGetDisplay(EGL_DEFAULT_DISPLAY);
	EGLConfig cfg;
	EGLint n = 0;
	static const EGLint ca[] = { EGL_RED_SIZE, 8, EGL_DEPTH_SIZE, 24, EGL_STENCIL_SIZE, 8, EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
				     EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT, EGL_NONE };
	static const EGLint cx[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
	EGLSurface s;
	EGLContext c;
	GLuint pt, pc, pd, tex, dft, vbo, ibo;
	static uint8_t rgba[64 * 64 * 4], alpha[32 * 16];
	int i, bos;

	printf("EGL\n");
	check(eglInitialize(d, NULL, NULL) == EGL_TRUE, "eglInitialize");
	check(eglChooseConfig(d, ca, &cfg, 1, &n) == EGL_TRUE && n == 1, "eglChooseConfig: one config");
	s = eglCreateWindowSurface(d, cfg, NULL, NULL);
	c = eglCreateContext(d, cfg, NULL, cx);
	check(s && c && eglMakeCurrent(d, s, s, c) == EGL_TRUE, "window surface, ES 2 context, current");
	check(eglGetProcAddress("glDrawElements") != NULL && eglGetProcAddress("glMapBufferOES") == NULL,
	      "eglGetProcAddress: core yes, unknown extension no");

	printf("programs\n");
	pt = program(VS_TEX, FS_TEX_OP, tex_attrs);
	pc = program(VS_VCOLOR, FS_VCOLOR, col_attrs);
	pd = program(VS_DF, FS_DF, df_attrs);
	check(sf_prog_get(pt) && sf_prog_get(pt)->vkind == SF_V_TEX && sf_prog_get(pt)->fkind == SF_F_TEX_OP, "texture x opacity recognised");
	check(sf_prog_get(pc) && sf_prog_get(pc)->vkind == SF_V_VCOLOR && sf_prog_get(pc)->fkind == SF_F_VCOLOR, "vertex colour recognised");
	check(sf_prog_get(pd) && sf_prog_get(pd)->fkind == SF_F_DFTEXT, "distance field text recognised");
	check(glGetAttribLocation(pt, "qt_VertexTexCoord") == 1 && glGetUniformLocation(pt, "qt_Opacity") >= 0 &&
	      glGetUniformLocation(pt, "nothing") == -1, "attribute and uniform locations");

	printf("a frame\n");
	for (i = 0; i < 64 * 64; i++) {
		rgba[4 * i] = 0xff;
		rgba[4 * i + 1] = (uint8_t)i;
		rgba[4 * i + 3] = 0xff;
	}
	glGenTextures(1, &tex);
	glBindTexture(GL_TEXTURE_2D, tex);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 64, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
	glViewport(0, 0, 240, 432);
	glClearColor(0, 0, 0, 1);
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
	glEnable(GL_DEPTH_TEST);
	glDepthFunc(GL_LESS);
	glDepthMask(GL_TRUE);
	/* a 100 x 100 picture at (20, 30), as Qt draws images: a triangle strip */
	glUseProgram(pt);
	glUniformMatrix4fv(glGetUniformLocation(pt, "qt_Matrix"), 1, GL_FALSE, ORTHO);
	glUniform1f(glGetUniformLocation(pt, "qt_Opacity"), 1.0f);
	glUniform1f(glGetUniformLocation(pt, "_qt_zRange"), 0.0f);
	glUniform1i(glGetUniformLocation(pt, "qt_Texture"), 0);
	{
		static const float v[] = { 20, 30, 0, 0, 120, 30, 1, 0, 20, 130, 0, 1, 120, 130, 1, 1 };

		glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 16, v);
		glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 16, v + 2);
		glEnableVertexAttribArray(0);
		glEnableVertexAttribArray(1);
		glDisableVertexAttribArray(2);
		glVertexAttrib1f(2, 0.25f);
		glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	}
	/* coloured rectangles from buffer objects, half transparent, indexed */
	glUseProgram(pc);
	glUniformMatrix4fv(glGetUniformLocation(pc, "matrix"), 1, GL_FALSE, ORTHO);
	glUniform1f(glGetUniformLocation(pc, "opacity"), 0.5f);
	glUniform1f(glGetUniformLocation(pc, "_qt_zRange"), 0.0f);
	glEnable(GL_BLEND);
	glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
	glDepthMask(GL_FALSE);
	{
		static const float v[] = { 0, 400, 0, 0, 240, 400, 0, 0, 0, 432, 0, 0, 240, 432, 0, 0 };
		static const uint8_t col[] = { 255, 0, 0, 255, 255, 0, 0, 255, 255, 0, 0, 255, 255, 0, 0, 255 };
		static const uint16_t idx[] = { 0, 1, 2, 2, 1, 3 };
		uint8_t buf[sizeof(v) + sizeof(col)];

		memcpy(buf, v, sizeof(v));
		memcpy(buf + sizeof(v), col, sizeof(col));
		glGenBuffers(1, &vbo);
		glBindBuffer(GL_ARRAY_BUFFER, vbo);
		glBufferData(GL_ARRAY_BUFFER, sizeof(buf), buf, GL_STATIC_DRAW);
		glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 16, (const void *)0);	/* (x, y): w is 1, as Qt sends it */
		glVertexAttribPointer(1, 4, GL_UNSIGNED_BYTE, GL_TRUE, 4, (const void *)sizeof(v));
		glEnableVertexAttribArray(0);
		glEnableVertexAttribArray(1);
		glVertexAttrib1f(2, 0.5f);
		glGenBuffers(1, &ibo);
		glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo);
		glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(idx), idx, GL_STATIC_DRAW);
		glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, (const void *)0);
		glBindBuffer(GL_ARRAY_BUFFER, 0);
		glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
	}
	/* a glyph from a distance-field cache (GL_ALPHA) */
	for (i = 0; i < 32 * 16; i++)
		alpha[i] = (uint8_t)(i % 32 * 8);
	glGenTextures(1, &dft);
	glBindTexture(GL_TEXTURE_2D, dft);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_ALPHA, 32, 16, 0, GL_ALPHA, GL_UNSIGNED_BYTE, alpha);
	glUseProgram(pd);
	glUniformMatrix4fv(glGetUniformLocation(pd, "matrix"), 1, GL_FALSE, ORTHO);
	glUniform2f(glGetUniformLocation(pd, "textureScale"), 1.0f / 32, 1.0f / 16);
	glUniform4f(glGetUniformLocation(pd, "color"), 1, 1, 1, 1);
	glUniform1f(glGetUniformLocation(pd, "alphaMin"), 0.4f);
	glUniform1f(glGetUniformLocation(pd, "alphaMax"), 0.6f);
	glUniform1i(glGetUniformLocation(pd, "_qt_texture"), 0);
	bos = g_nbo_live;
	{
		static const float v[] = { 50, 200, 0, 0, 82, 200, 32, 0, 50, 216, 0, 16, 82, 216, 32, 16 };

		glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 16, v);
		glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 16, v + 2);
		glEnableVertexAttribArray(1);
		glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	}
	check(g_nbo_live == bos + 1, "the glyph cache's coverage copy made (one GPU texture)");
	check(g_scenes == 0, "nothing sent before the swap");
	eglSwapBuffers(d, s);
	check(g_scenes == 1 && g_last_target == 0, "one scene to the panel at the swap");
	check(glGetError() == GL_NO_ERROR, "no GL error");

	printf("what the GPU got (%d draws)\n", g_ndraws);
	for (i = 0; i < g_ndraws; i++) {
		struct draw *x = &g_draws[i];

		printf("  draw %d: %s isp %08x comb %08x  %d vertices  x %.1f..%.1f y %.1f..%.1f z %.3f colour %08x uv %.3f..%.3f %.3f..%.3f\n",
		       i, x->textured ? "tex" : "col", x->isp, x->combine, x->nv, x->x0, x->x1, x->y0, x->y1, x->z, x->abgr,
		       x->u0, x->u1, x->v0, x->v1);
	}
	check(g_ndraws == 4, "4 draws: clear, picture, rectangles, glyph");
	check(g_ndraws == 4 && (g_draws[2].isp & 0x00400000u) && (g_draws[1].isp & 0x00400000u),
	      "colours interpolated (Gouraud, ISP bit 22)");
	if (g_ndraws == 4) {
		struct draw *cl = &g_draws[0], *pic = &g_draws[1], *rc = &g_draws[2], *gl = &g_draws[3];

		check(!cl->textured && cl->x0 == 0 && cl->x1 == 240 && cl->y0 == 0 && cl->y1 == 432 && cl->abgr == 0xff000000u,
		      "clear: the whole panel, black");
#define NEAR(a, b) (fabsf((a) - (b)) < 0.01f)
		check(pic->textured && pic->nv == 6 && NEAR(pic->x0, 20) && NEAR(pic->x1, 120) && NEAR(pic->y0, 30) && NEAR(pic->y1, 130),
		      "picture: 2 triangles at (20, 30)-(120, 130), y down as on the panel");
		check(pic->combine == 0x86084610u && pic->abgr == 0xffffffffu, "picture: texture x (1, 1, 1, 1)");
		check(NEAR(pic->u0, 0) && NEAR(pic->u1, 1) && NEAR(pic->v0, 0) && NEAR(pic->v1, 1), "picture: 64 x 64 texture, uv 0..1");
		check((pic->isp >> 9 & 7) == 1 && !(pic->isp & 0x80), "picture: depth LESS with depth write");
		check(fabsf(pic->z - 0.625f) < 1e-4f, "picture: depth from _qt_order (0.25 -> 0.625)");
		check(!rc->textured && rc->nv == 6 && NEAR(rc->y0, 400) && NEAR(rc->y1, 432) && rc->abgr == 0x80000080u,
		      "rectangles: bottom strip, red x 0.5 opacity (premultiplied)");
		check((rc->isp & 0x2000) && (rc->isp >> 29) == 1 && (rc->isp >> 26 & 7) == 5 && (rc->isp & 0x80),
		      "rectangles: blend ONE, ONE_MINUS_SRC_ALPHA, no depth write");
		check(gl->textured && gl->combine == 0x86084610u && gl->abgr == 0xffffffffu &&
		      NEAR(gl->x0, 50) && NEAR(gl->x1, 82) && NEAR(gl->y0, 200) && NEAR(gl->y1, 216),
		      "glyph: colour x coverage (MODULATE: no previous-stage source, black on the chip), at (50, 200)-(82, 216)");
	}
	{
		struct sf_tex *st = sf_tex_get(dft);
		int k, ok = 0;

		for (k = 0; st && k < SF_NCONV; k++)
			if (st->conv_kind[k] == 1 && st->conv[k].m.map) {
				uint32_t full = texel(&st->conv[k], 31, 0), mid = texel(&st->conv[k], 16, 3), none = texel(&st->conv[k], 2, 5);

				printf("  coverage texels %08x %08x %08x\n", full, mid, none);
				ok = full == 0xffffffffu && (mid >> 24) > 100 && (mid >> 24) < 160 && mid == (mid >> 24) * 0x01010101u &&
				     none == 0;
			}
		check(ok, "glyph: its coverage as premultiplied white (a, a, a, a): smoothstep 0.4..0.6");
	}

	printf("a framebuffer object in the middle of the frame\n");
	{
		GLuint fb, ft;
		int before;

		glUseProgram(pt);
		glDisable(GL_BLEND);
		glBindTexture(GL_TEXTURE_2D, tex);
		{
			static const float v[] = { 0, 0, 0, 0, 10, 0, 1, 0, 0, 10, 0, 1, 10, 10, 1, 1 };

			glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 16, v);
			glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 16, v + 2);
			glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);	/* the window's frame has begun */
		}
		glGenTextures(1, &ft);
		glBindTexture(GL_TEXTURE_2D, ft);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 64, 32, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
		glGenFramebuffers(1, &fb);
		glBindFramebuffer(GL_FRAMEBUFFER, fb);
		glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, ft, 0);
		glViewport(0, 0, 64, 32);
		before = g_scenes;
		glBindTexture(GL_TEXTURE_2D, tex);
		{
			static const float v[] = { 0, 0, 0, 0, 64, 0, 1, 0, 0, 32, 0, 1, 64, 32, 1, 1 };

			glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 16, v);
			glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 16, v + 2);
			glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
		}
		glBindFramebuffer(GL_FRAMEBUFFER, 0);
		check(g_scenes == before + 1 && g_last_target != 0 && g_ndraws == 1, "the FBO's own scene, to its GPU memory");
		glViewport(0, 0, 240, 432);
		glBindTexture(GL_TEXTURE_2D, ft);
		{
			static const float v[] = { 100, 100, 0, 0, 164, 100, 1, 0, 100, 132, 0, 1, 164, 132, 1, 1 };

			glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 16, v);
			glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 16, v + 2);
			glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);	/* drawing with what it drew */
		}
		eglSwapBuffers(d, s);
		check(g_last_target == 0 && g_ndraws == 2, "the window's frame kept: both of its draws at the swap");
	}
	printf("a small texture the GPU drew (an FBO's 7 x 7, Silica's glass): its CPU copy not uploaded over it\n");
	{
		GLuint fb, ft;
		struct sf_tex *st;
		uint32_t h;
		int k2, nz = 0;

		glGenTextures(1, &ft);
		glBindTexture(GL_TEXTURE_2D, ft);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 7, 7, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
		glGenFramebuffers(1, &fb);
		glBindFramebuffer(GL_FRAMEBUFFER, fb);
		glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, ft, 0);
		glViewport(0, 0, 7, 7);
		glClear(GL_COLOR_BUFFER_BIT);
		glBindFramebuffer(GL_FRAMEBUFFER, 0);
		h = g_last_target;
		if (h && h < MAXBO && g_bo_mem[h])	/* what the GPU drew there */
			for (k2 = 0; k2 < 16 * 7; k2++)
				((uint32_t *)g_bo_mem[h])[k2] = 0x08080808u;
		glViewport(0, 0, 240, 432);
		glUseProgram(pt);
		glBindTexture(GL_TEXTURE_2D, ft);
		for (k2 = 0; k2 < 2; k2++) {
			static const float v[] = { 10, 10, 0, 0, 17, 10, 1, 0, 10, 17, 0, 1, 17, 17, 1, 1 };

			glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 16, v);
			glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 16, v + 2);
			glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);	/* two draws with it */
		}
		st = sf_tex_get(ft);
		if (st && st->g.m.map)
			for (k2 = 0; k2 < 64; k2++)
				nz += ((const uint32_t *)st->g.m.map)[k2] == 0x08080808u;
		eglSwapBuffers(d, s);
		printf("  texels as drawn: %d of 64\n", nz);
		check(nz >= 49, "the texture holds what the GPU drew, after two draws with it");
	}
	printf("Silica's glow (computed on the CPU, drawn as a texture)\n");
	{
		/* a test program of the glow's kind (the real shader is Jolla's:
		 * matched by its hash; here the kind is set by hand) */
		static const char *vs = "attribute highp vec4 vertex; attribute highp vec2 a_texCoord; uniform highp mat4 qt_Matrix;"
					" varying highp vec2 v_texCoord; void main() { v_texCoord = a_texCoord; gl_Position = qt_Matrix * vertex; }";
		static const char *fs = "uniform lowp vec4 color; uniform lowp vec2 centersize; uniform lowp float border;"
					" uniform mediump float sigma; uniform lowp float qt_Opacity; uniform lowp float brightness;"
					" uniform mediump vec3 dash; uniform lowp float size; varying highp vec2 v_texCoord;"
					" void main() { gl_FragColor = color * texture2D(x, v_texCoord); }";
		static const char *const ga[] = { "vertex", "a_texCoord", NULL };
		static const float v[] = { 100, 100, 0, 0, 140, 100, 1, 0, 100, 120, 0, 1, 140, 120, 1, 1 };
		GLuint pg = program(vs, fs, ga);
		struct sf_prog *pp = sf_prog_get(pg);

		if (pp) {
			pp->vkind = SF_V_GLOW;
			pp->fkind = SF_F_GLOW;
		}
		glUseProgram(pg);
		glUniformMatrix4fv(glGetUniformLocation(pg, "qt_Matrix"), 1, GL_FALSE, ORTHO);
		glUniform4f(glGetUniformLocation(pg, "color"), 0.5f, 0.6f, 0.7f, 0.8f);
		glUniform2f(glGetUniformLocation(pg, "centersize"), 0.2f, 0.2f);
		glUniform1f(glGetUniformLocation(pg, "border"), 0.5f);
		glUniform1f(glGetUniformLocation(pg, "sigma"), 0.3f);
		glUniform1f(glGetUniformLocation(pg, "qt_Opacity"), 1.0f);
		glUniform1f(glGetUniformLocation(pg, "brightness"), 1.0f);
		glUniform1f(glGetUniformLocation(pg, "size"), 8.0f);
		glEnable(GL_BLEND);
		glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
		glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 16, v);
		glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 16, v + 2);
		glEnableVertexAttribArray(0);
		glEnableVertexAttribArray(1);
		glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
		eglSwapBuffers(d, s);
		check(g_ndraws == 1 && g_draws[0].textured && g_draws[0].combine == sf_combine(SF_COMB_REPLACE),
		      "one textured draw, the texture as it is");
		if (g_ndraws == 1) {
			struct draw *x = &g_draws[0];

			printf("  draw: x %.1f..%.1f y %.1f..%.1f\n", x->x0, x->x1, x->y0, x->y1);
			check(NEAR(x->x0, 100) && NEAR(x->x1, 140) && NEAR(x->y0, 100) && NEAR(x->y1, 120), "over the item's box (100, 100)-(140, 120)");
			check(x->tex_nonzero, "the glow is in its texture");
			check((x->isp & 0x2000) && (x->isp >> 29) == 1 && (x->isp >> 26 & 7) == 5, "blended as Qt asks (premultiplied)");
		}
		{
			int nb = g_nbo_new;

			glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
			eglSwapBuffers(d, s);
			check(g_ndraws == 1 && g_draws[0].tex_nonzero && g_nbo_new == nb,
			      "the same glow in the next frame: its kept texture (no GPU memory made)");
			glUniform1f(glGetUniformLocation(pg, "brightness"), 0.5f);
			glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
			eglSwapBuffers(d, s);
			check(g_ndraws == 1 && g_draws[0].tex_nonzero && g_nbo_new == nb + 1, "a changed glow: computed again");
		}
	}
	printf("textures read past their edge (GL_CLAMP_TO_EDGE; Silica's app wallpaper)\n");
	{
		struct sf_gtex ga, gb;
		static uint32_t pic[17 * 17];
		int k2;

		for (k2 = 0; k2 < 17 * 17; k2++)
			pic[k2] = 0xff000000u | (uint32_t)(k2 + 1);
		memset(&ga, 0, sizeof(ga));
		memset(&gb, 0, sizeof(gb));
		if (!sf_gtex_alloc(&ga, 17, 17, 4) && !sf_gtex_alloc(&gb, 17, 17, 4)) {
			sf_twiddle_all(&ga, pic, 17, 17, 17 * 4, SF_PX_ARGB8_LE);
			sf_twiddle(&gb, pic, 17, 17, 17 * 4, SF_PX_ARGB8_LE);
			check(texel(&ga, 4, 7) == pic[7 * 17 + 4] && texel(&gb, 4, 7) == pic[7 * 17 + 4], "the picture itself, both ways");
			check(texel(&ga, 30, 30) == pic[16 * 17 + 16] && texel(&ga, 30, 3) == pic[3 * 17 + 16] &&
			      texel(&ga, 2, 28) == pic[16 * 17 + 2], "sf_twiddle_all: every texel past it is its nearest edge texel");
			check(texel(&gb, 17, 17) == pic[16 * 17 + 16] && texel(&gb, 30, 30) == 0,
			      "sf_twiddle as before: the next row and column only");
		}
		sf_gtex_free(&ga);
		sf_gtex_free(&gb);
	}
	printf("Qt's native text (glyph mask): known by its hash, coordinates scaled\n");
	{
		static const char *const ta[] = { "vCoord", "tCoord", NULL };
		static const float v[] = { 20, 300, 0, 0, 52, 300, 32, 0, 20, 316, 0, 16, 52, 316, 32, 16 };
		static uint8_t a8[32 * 16];
		GLuint pt = program(VS_TEXMASK, FS_TEXMASK, ta), tt;
		struct sf_prog *pp = sf_prog_get(pt);

		memset(a8, 200, sizeof(a8));
		check(pp && pp->vkind == SF_V_DFTEXT && pp->fkind == SF_F_TEXMASK, "vertex and fragment shader known");
		glGenTextures(1, &tt);
		glActiveTexture(GL_TEXTURE0);
		glBindTexture(GL_TEXTURE_2D, tt);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_ALPHA, 32, 16, 0, GL_ALPHA, GL_UNSIGNED_BYTE, a8);
		glUseProgram(pt);
		glUniformMatrix4fv(glGetUniformLocation(pt, "matrix"), 1, GL_FALSE, ORTHO);
		glUniform2f(glGetUniformLocation(pt, "textureScale"), 1.0f / 32, 1.0f / 16);
		glUniform4f(glGetUniformLocation(pt, "color"), 1, 1, 1, 1);
		glUniform1i(glGetUniformLocation(pt, "_qt_texture"), 0);
		glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 16, v);
		glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 16, v + 2);
		glEnableVertexAttribArray(0);
		glEnableVertexAttribArray(1);
		glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
		eglSwapBuffers(d, s);
		if (g_ndraws >= 1)
			printf("  draw: u %.3f..%.3f v %.3f..%.3f\n", g_draws[0].u0, g_draws[0].u1, g_draws[0].v0, g_draws[0].v1);
		check(g_ndraws == 1 && NEAR(g_draws[0].u0, 0) && NEAR(g_draws[0].u1, 1) && NEAR(g_draws[0].v0, 0) && NEAR(g_draws[0].v1, 1),
		      "texture coordinates 0..1 (tCoord x textureScale)");
		{
			struct sf_tex *st = sf_tex_get(tt);
			int k, ok = 0;

			for (k = 0; st && k < SF_NCONV; k++)
				if (st->conv_kind[k] == 2 && st->conv[k].m.map)
					ok = texel(&st->conv[k], 5, 5) == 0xc8c8c8c8u;
			check(g_ndraws == 1 && g_draws[0].combine == 0x86084610u && g_draws[0].abgr == 0xffffffffu && ok,
			      "colour x coverage: MODULATE with the coverage as premultiplied white");
		}
	}
	printf("text sizes and glyph caches grown through an FBO (Qt's way)\n");
	{
		static const char *const da[] = { "vCoord", "tCoord", NULL };
		static uint8_t a8[32 * 16];
		GLuint pt = program(VS_TEXMASK, FS_TEXMASK, da), tt, fb, ft;
		struct sf_tex *st;
		uint32_t h;
		int k2, copies = 0, ok = 0;

		for (k2 = 0; k2 < 32 * 16; k2++)
			a8[k2] = (uint8_t)(k2 % 32 * 8);
		/* the distance field program (pd) at two text sizes: two copies;
		 * the first size again: no third */
		glUseProgram(pd);
		glGenTextures(1, &tt);
		glActiveTexture(GL_TEXTURE0);
		glBindTexture(GL_TEXTURE_2D, tt);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_ALPHA, 32, 16, 0, GL_ALPHA, GL_UNSIGNED_BYTE, a8);
		for (k2 = 0; k2 < 3; k2++) {
			static const float v[] = { 50, 200, 0, 0, 82, 200, 32, 0, 50, 216, 0, 16, 82, 216, 32, 16 };

			glUniform1f(glGetUniformLocation(pd, "alphaMin"), k2 == 1 ? 0.46f : 0.25f);
			glUniform1f(glGetUniformLocation(pd, "alphaMax"), k2 == 1 ? 0.54f : 0.71f);
			glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 16, v);
			glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 16, v + 2);
			glEnableVertexAttribArray(0);
			glEnableVertexAttribArray(1);
			glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
		}
		eglSwapBuffers(d, s);
		st = sf_tex_get(tt);
		for (k2 = 0; st && k2 < SF_NCONV; k2++)
			copies += st->conv_kind[k2] == 1 && st->conv[k2].m.map;
		check(copies == 2, "small and large text of one font: a coverage copy each (the large one sharp), reused after");
		/* the cache grown: the old texture drawn into an FBO, then copied
		 * into the new one with glCopyTexSubImage2D */
		glGenTextures(1, &ft);
		glBindTexture(GL_TEXTURE_2D, ft);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 32, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
		glGenFramebuffers(1, &fb);
		glBindFramebuffer(GL_FRAMEBUFFER, fb);
		glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, ft, 0);
		glViewport(0, 0, 32, 16);
		glClear(GL_COLOR_BUFFER_BIT);
		{
			/* the old cache drawn into the FBO as Qt's paint engine does:
			 * clip-space positions, no matrix (test shaders with its
			 * attribute names) */
			static const char *bvs = "attribute highp vec2 textureCoordArray; varying highp vec2 textureCoords;"
						 " attribute highp vec4 vertexCoordsArray;"
						 " void main(void) { gl_Position = vertexCoordsArray; textureCoords = textureCoordArray; }";
			static const char *bfs = "varying highp vec2 textureCoords; uniform sampler2D imageTexture;"
						 " void main() { gl_FragColor = texture2D(imageTexture, textureCoords); }";
			static const char *const ba[] = { "vertexCoordsArray", "textureCoordArray", NULL };
			static const float pos[] = { -1, -1, 1, -1, 1, 1, -1, 1 }, uv[] = { 0, 0, 1, 0, 1, 1, 0, 1 };
			GLuint pb = program(bvs, bfs, ba);

			glUseProgram(pb);
			glBindTexture(GL_TEXTURE_2D, tt);
			glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, pos);
			glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 0, uv);
			glEnableVertexAttribArray(0);
			glEnableVertexAttribArray(1);
			glDrawArrays(GL_TRIANGLE_FAN, 0, 4);
		}
		glBindTexture(GL_TEXTURE_2D, tt);
		glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, 32, 16);	/* sends the FBO's scene first */
		h = g_last_target;
		{
			struct draw *x = g_ndraws ? &g_draws[g_ndraws - 1] : NULL;

			if (x)
				printf("  blit: x %.1f..%.1f y %.1f..%.1f u %.3f..%.3f v %.3f..%.3f\n", x->x0, x->x1, x->y0, x->y1,
				       x->u0, x->u1, x->v0, x->v1);
			check(x && x->textured && NEAR(x->x0, 0) && NEAR(x->x1, 32) && NEAR(x->y0, 0) && NEAR(x->y1, 16) &&
			      NEAR(x->u0, 0) && NEAR(x->u1, 1) && NEAR(x->v0, 0) && NEAR(x->v1, 1),
			      "the paint engine's blit (textureCoordArray, no matrix): the whole FBO, the whole old texture");
		}
		st = sf_tex_get(tt);
		check(st && st->cpu, "the glyph cache keeps its CPU copy through the copy");
		/* what the GPU drew (the fake draws nothing): written now, copied again */
		if (h && h < MAXBO && g_bo_mem[h])
			for (k2 = 0; k2 < 32 * 16; k2++)
				((uint32_t *)g_bo_mem[h])[k2] = 0x50000000u;
		glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, 32, 16);
		glBindFramebuffer(GL_FRAMEBUFFER, 0);
		glViewport(0, 0, 240, 432);
		check(st && st->cpu && st->cpu[0] == 0x50 && st->cpu[32 * 16 - 1] == 0x50 && st->g_dirty,
		      "the copy's alpha into the CPU copy (uploaded when next drawn)");
		glUseProgram(pt);
		glUniformMatrix4fv(glGetUniformLocation(pt, "matrix"), 1, GL_FALSE, ORTHO);
		glUniform2f(glGetUniformLocation(pt, "textureScale"), 1.0f / 32, 1.0f / 16);
		glUniform4f(glGetUniformLocation(pt, "color"), 1, 1, 1, 1);
		{
			static const float v[] = { 20, 300, 0, 0, 52, 300, 32, 0, 20, 316, 0, 16, 52, 316, 32, 16 };

			glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 16, v);
			glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 16, v + 2);
			glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
		}
		eglSwapBuffers(d, s);
		for (k2 = 0; st && k2 < SF_NCONV; k2++)
			if (st->conv_kind[k2] == 2 && st->conv[k2].m.map)
				ok = texel(&st->conv[k2], 7, 7) == 0x50505050u;
		check(ok, "then drawn as text: the copied coverage, premultiplied white");
	}
	printf("a glyph cache wider than the screen grown, as Qt does it (blending off, old into new)\n");
	{
		static const char *bvs = "attribute highp vec2 textureCoordArray; varying highp vec2 textureCoords;"
					 " attribute highp vec4 vertexCoordsArray;"
					 " void main(void) { gl_Position = vertexCoordsArray; textureCoords = textureCoordArray; }";
		static const char *bfs = "varying highp vec2 textureCoords; uniform sampler2D imageTexture;"
					 " void main() { gl_FragColor = texture2D(imageTexture, textureCoords); }";
		static const char *const ba[] = { "vertexCoordsArray", "textureCoordArray", NULL };
		static const float pos[] = { -1, -1, 1, -1, 1, 1, -1, 1 }, uv[] = { 0, 0, 1, 0, 1, 1, 0, 1 };
		static uint8_t old[512 * 64];
		GLuint pb = program(bvs, bfs, ba), to, tn, tmp, fb;
		struct sf_tex *st;
		int k2, same = 0;

		for (k2 = 0; k2 < 512 * 64; k2++)
			old[k2] = (uint8_t)(k2 * 7 + 3);
		glGenTextures(1, &to);
		glBindTexture(GL_TEXTURE_2D, to);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_ALPHA, 512, 64, 0, GL_ALPHA, GL_UNSIGNED_BYTE, old);
		glGenTextures(1, &tn);
		glBindTexture(GL_TEXTURE_2D, tn);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_ALPHA, 512, 128, 0, GL_ALPHA, GL_UNSIGNED_BYTE, NULL);
		glGenFramebuffers(1, &fb);
		glBindFramebuffer(GL_FRAMEBUFFER, fb);
		glGenTextures(1, &tmp);
		glBindTexture(GL_TEXTURE_2D, tmp);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 512, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
		glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tmp, 0);
		glBindTexture(GL_TEXTURE_2D, to);
		glDisable(GL_BLEND);
		glDisable(GL_DEPTH_TEST);
		glViewport(0, 0, 512, 64);
		glUseProgram(pb);
		glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, pos);
		glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 0, uv);
		glEnableVertexAttribArray(0);
		glEnableVertexAttribArray(1);
		glDrawArrays(GL_TRIANGLE_FAN, 0, 4);
		glBindTexture(GL_TEXTURE_2D, tn);
		glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 0, 0, 512, 64);
		glBindFramebuffer(GL_FRAMEBUFFER, 0);
		glViewport(0, 0, 240, 432);
		st = sf_tex_get(tn);
		for (k2 = 0; st && st->cpu && k2 < 512 * 64; k2++)
			same += st->cpu[k2] == old[k2];
		check(same == 512 * 64 && st->cpu[512 * 64] == 0 && st->cpu[512 * 128 - 1] == 0,
		      "512 x 64 (wider than the screen): every old glyph texel in the new cache, the new rows empty");
		glEnable(GL_BLEND);
	}
	printf("Silica's glass in an app's window (no opacity): alpha 1\n");
	{
		/* test shaders of the kind (the real ones are Silica's: matched by
		 * their hash; here the kinds are set by hand) */
		static const char *vs = "uniform highp mat4 qt_Matrix; uniform highp vec2 offset; uniform highp vec2 sizeRatio;"
					" attribute highp vec4 qt_Vertex; attribute highp vec2 qt_MultiTexCoord0; varying highp vec2 tc;"
					" void main() { tc = qt_MultiTexCoord0; gl_Position = qt_Matrix * qt_Vertex; }";
		static const char *fs = "uniform sampler2D wallpaperTexture; uniform sampler2D glassTexture;"
					" uniform highp vec2 glassTextureSizeInv; uniform lowp float qt_Opacity; varying highp vec2 tc;"
					" void main() { gl_FragColor = texture2D(wallpaperTexture, tc) + texture2D(glassTexture, tc); }";
		static const char *const wa[] = { "qt_Vertex", "qt_MultiTexCoord0", NULL };
		static const float v[] = { 0, 0, 0, 0, 240, 0, 1, 0, 0, 432, 0, 1, 240, 432, 1, 1 };
		static uint32_t px[16 * 16];
		GLuint pw = program(vs, fs, wa), tw[2];
		struct sf_prog *pp = sf_prog_get(pw);
		int k2;

		for (k2 = 0; k2 < 16 * 16; k2++)
			px[k2] = 0xff808080u;
		if (pp) {
			pp->vkind = SF_V_OFFRATIO;
			pp->fkind = SF_F_GLASS2_1;
		}
		glGenTextures(2, tw);
		for (k2 = 0; k2 < 2; k2++) {
			glActiveTexture(GL_TEXTURE0 + (GLenum)k2);
			glBindTexture(GL_TEXTURE_2D, tw[k2]);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 16, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
		}
		glActiveTexture(GL_TEXTURE0);
		glUseProgram(pw);
		glUniformMatrix4fv(glGetUniformLocation(pw, "qt_Matrix"), 1, GL_FALSE, ORTHO);
		glUniform2f(glGetUniformLocation(pw, "offset"), 0, 0);
		glUniform2f(glGetUniformLocation(pw, "sizeRatio"), 1, 1);
		glUniform2f(glGetUniformLocation(pw, "glassTextureSizeInv"), 1.0f / 16, -1.0f / 16);
		glUniform1f(glGetUniformLocation(pw, "qt_Opacity"), 0.5f);
		glUniform1i(glGetUniformLocation(pw, "wallpaperTexture"), 0);
		glUniform1i(glGetUniformLocation(pw, "glassTexture"), 1);
		glDisable(GL_BLEND);
		glEnable(GL_DEPTH_TEST);	/* as Qt draws an opaque item: LESS, depth written */
		glDepthFunc(GL_LESS);
		glDepthMask(GL_TRUE);
		glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 16, v);
		glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 16, v + 2);
		glEnableVertexAttribArray(0);
		glEnableVertexAttribArray(1);
		glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
		eglSwapBuffers(d, s);
		glDisable(GL_DEPTH_TEST);
		if (g_ndraws >= 1)
			printf("  draws %d, first colour %08x\n", g_ndraws, g_draws[0].abgr);
		check(g_ndraws == 2 && (g_draws[0].abgr >> 24) == 0xff && (g_draws[0].abgr & 0xff) >= 0x65 && (g_draws[0].abgr & 0xff) <= 0x67,
		      "wallpaper x 0.4, alpha 1 whatever qt_Opacity (0.5 here); then the glass added");
		check(g_ndraws == 2 && (g_draws[0].isp >> 9 & 7) == 1 && !(g_draws[0].isp & 0x80) &&
		      (g_draws[1].isp >> 9 & 7) == 3 && (g_draws[1].isp & 0x80),
		      "first pass LESS with depth written, the glass LEQUAL without (same depth: not rejected)");
	}
	printf("Silica's opacity ramp (fading text): clamped, cut where the level reaches 1\n");
	{
		/* test shaders of the kind (the real ones are Silica's: matched by
		 * their hash; here the kinds are set by hand) */
		static const char *vs = "attribute highp vec4 qt_Vertex; attribute highp vec2 qt_MultiTexCoord0; uniform highp mat4 qt_Matrix;"
					" uniform lowp float slope; uniform lowp float offset; uniform int direction; varying highp vec2 vTC;"
					" void main() { vTC = qt_MultiTexCoord0; gl_Position = qt_Matrix * qt_Vertex; }";
		static const char *fs = "uniform sampler2D source; uniform lowp float qt_Opacity; uniform lowp float clampFactor;"
					" uniform lowp float clampMin; uniform lowp float clampMax; varying highp vec2 vTC;"
					" void main() { gl_FragColor = texture2D(source, vTC) * qt_Opacity; }";
		static const char *const ra[] = { "qt_Vertex", "qt_MultiTexCoord0", NULL };
		static const float v[] = { 0, 0, 0, 0, 100, 0, 1, 0, 0, 20, 0, 1, 100, 20, 1, 1 };
		static uint32_t px[16 * 16];
		GLuint pr = program(vs, fs, ra), tr;
		struct sf_prog *pp = sf_prog_get(pr);
		int k2, good = 1, mid = 0;

		for (k2 = 0; k2 < 16 * 16; k2++)
			px[k2] = 0xffffffffu;
		if (pp) {
			pp->vkind = SF_V_RAMP;
			pp->fkind = SF_F_RAMP;
		}
		glGenTextures(1, &tr);
		glActiveTexture(GL_TEXTURE0);
		glBindTexture(GL_TEXTURE_2D, tr);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 16, 16, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
		glUseProgram(pr);
		glUniformMatrix4fv(glGetUniformLocation(pr, "qt_Matrix"), 1, GL_FALSE, ORTHO);
		glUniform1f(glGetUniformLocation(pr, "slope"), 2.0f);
		glUniform1f(glGetUniformLocation(pr, "offset"), 0.5f);
		glUniform1i(glGetUniformLocation(pr, "direction"), 0);
		glUniform1f(glGetUniformLocation(pr, "clampFactor"), 0.0f);
		glUniform1f(glGetUniformLocation(pr, "clampMin"), 0.0f);
		glUniform1f(glGetUniformLocation(pr, "clampMax"), 1.0f);
		glUniform1f(glGetUniformLocation(pr, "qt_Opacity"), 1.0f);
		glUniform1i(glGetUniformLocation(pr, "source"), 0);
		glEnable(GL_BLEND);
		glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
		glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 16, v);
		glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 16, v + 2);
		glEnableVertexAttribArray(0);
		glEnableVertexAttribArray(1);
		glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
		eglSwapBuffers(d, s);
		if (g_ndraws == 1) {
			struct draw *x = &g_draws[0];

			for (k2 = 0; k2 < x->nv && k2 < 64; k2++) {
				float u = x->vx[k2] / 100.0f, want = u <= 0.5f ? 1.0f : 2.0f - 2.0f * u;
				int a = (int)(x->vc[k2] >> 24), wa = (int)(want * 255.0f + 0.5f);

				if (a < wa - 1 || a > wa + 1 || (x->vc[k2] & 0xff) != (uint32_t)a)
					good = 0;
				if (NEAR(x->vx[k2], 50))
					mid = 1;
			}
			printf("  draw: %d vertices, x %.1f..%.1f\n", x->nv, x->x0, x->x1);
		}
		check(g_ndraws == 1 && g_draws[0].combine == sf_combine(SF_COMB_MODULATE), "one draw: texture x the vertices' colour");
		check(good, "each vertex: clamp(2 - 2u, 0, 1) (premultiplied)");
		check(mid && g_ndraws == 1 && g_draws[0].nv == 18, "cut at x = 50: each triangle in two pieces, six triangles (none empty)");
	}
	printf(g_bad ? "SFGL_HOST_FAIL (%d)\n" : "SFGL_HOST_OK\n", g_bad);
	return g_bad != 0;
}
