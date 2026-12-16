// SPDX-License-Identifier: MIT
/*
 * Firefox OS's GL (sfgl with Gecko's conventions, this folder's EGL) on the
 * build machine with sfgl's fake /dev/mbx: the calls Gecko 18's
 * LayerManagerOGL makes on Gonk (a 5-6-5 config for the window, its
 * programs, the FBO test it starts with, a layer drawn from its quad
 * buffer), then the scene the GPU would get, checked. Gecko's shader text is
 * not in this repository: host_test.sh takes it from the engine's libxul.so
 * and hands it over as a file of NUL-ended strings.
 *   sh firefoxos/gpu/host_test.sh ENGINE_TAR_GZ      -> FXGL_HOST_OK
 */
#define main sfgl_host_main
#include "../../sailfish-real/tests/sfgl_host_test.c"
#undef main
#include "android_window.h"

EGLBoolean eglGetConfigAttrib(EGLDisplay, EGLConfig, EGLint, EGLint *);
EGLBoolean eglQuerySurface(EGLDisplay, EGLSurface, EGLint, EGLint *);
const char *eglQueryString(EGLDisplay, EGLint);
void *eglCreateImageKHR(EGLDisplay, EGLContext, EGLenum, EGLClientBuffer, const EGLint *);
void glBlendFuncSeparate(GLenum, GLenum, GLenum, GLenum);
GLenum glCheckFramebufferStatus(GLenum);
void glUniform4f(GLint, GLfloat, GLfloat, GLfloat, GLfloat);

/* where the GPU's vertices land: the projection's float maths, a hair off */
static int near(float a, float b) { return fabsf(a - b) < 0.01f; }

static char *g_src;
static size_t g_srclen;

/* the shader whose source starts with "/" "* NAME *" "/" (Gecko's own) */
static const char *gecko(const char *name)
{
	char want[64];
	size_t i;

	snprintf(want, sizeof(want), "/* %s */", name);
	for (i = 0; i < g_srclen; i += strlen(g_src + i) + 1)
		if (!strncmp(g_src + i, want, strlen(want)))
			return g_src + i;
	printf("  no %s in the engine's shaders\n", name);
	g_bad++;
	return "";
}

static int win_query(const struct ANativeWindow *w, int what, int *v)
{
	(void)w;
	*v = what == NATIVE_WINDOW_WIDTH ? 240 : 432;
	return 0;
}
static int g_refs;
static void win_ref(struct android_native_base_t *b) { (void)b; g_refs++; }
static void win_unref(struct android_native_base_t *b) { (void)b; g_refs--; }

/* LayerManagerOGL::SetupPipeline for 240 x 432: x 0..240 -> -1..1, y flipped, z 0 */
static const float PROJ[16] = { 2.0f / 240, 0, 0, 0, 0, -2.0f / 432, 0, 0, 0, 0, 0, 0, -1, 1, 0, 1 };
static const float IDENT[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
static const float *g_proj = PROJ;	/* the target's projection */

/* a layer as LayerManagerOGL draws it: its quad buffer (corners, then
 * texture coordinates), quad transform = the rectangle, a triangle strip */
static void layer(GLuint p, GLuint vbo, float x, float y, float w, float h, float opacity, const float *transform)
{
	float quad[16] = { w, 0, 0, 0, 0, h, 0, 0, 0, 0, 1, 0, x, y, 0, 1 };

	glUseProgram(p);
	glUniformMatrix4fv(glGetUniformLocation(p, "uMatrixProj"), 1, GL_FALSE, g_proj);
	glUniformMatrix4fv(glGetUniformLocation(p, "uLayerQuadTransform"), 1, GL_FALSE, quad);
	glUniformMatrix4fv(glGetUniformLocation(p, "uLayerTransform"), 1, GL_FALSE, transform);
	glUniform4f(glGetUniformLocation(p, "uRenderTargetOffset"), 0, 0, 0, 0);
	if (glGetUniformLocation(p, "uLayerOpacity") >= 0)
		glUniform1f(glGetUniformLocation(p, "uLayerOpacity"), opacity);
	if (glGetUniformLocation(p, "uTexture") >= 0)
		glUniform1i(glGetUniformLocation(p, "uTexture"), 0);
	glBindBuffer(GL_ARRAY_BUFFER, vbo);
	glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, (const void *)0);
	glEnableVertexAttribArray(0);
	glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 0, (const void *)(8 * sizeof(float)));
	glEnableVertexAttribArray(1);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	glBindBuffer(GL_ARRAY_BUFFER, 0);
}

int main(int argc, char **argv)
{
	static const char *const attrs[] = { "aVertexCoord", "aTexCoord", NULL };
	/* GLContextProviderEGL's config for a 16-bit screen */
	static const EGLint rgb16[] = { EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
					EGL_RED_SIZE, 5, EGL_GREEN_SIZE, 6, EGL_BLUE_SIZE, 5, EGL_ALPHA_SIZE, 0, EGL_NONE };
	static const EGLint cx[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
	static const float quadbuf[] = { 0, 0, 1, 0, 0, 1, 1, 1, 0, 0, 1, 0, 0, 1, 1, 1, 0, 1, 1, 1, 0, 0, 1, 0 };
	static struct ANativeWindow win;	/* zeroed (its const fields stay 0) */
	EGLDisplay d = eglGetDisplay(EGL_DEFAULT_DISPLAY);
	EGLConfig cfgs[8];
	EGLint n = 0, r = 0, g = 0, b = 0, a = -1, vis = 0, w = 0, h = 0;
	EGLSurface s;
	EGLContext c;
	GLuint p_bgra, p_rgbx, p_bgrx, p_color, p_copy, p_mask, vbo, fbo, ftex, tex;
	static uint8_t pic[64 * 32 * 4];
	FILE *f;
	long len;
	int i;

	if (argc != 2 || !(f = fopen(argv[1], "rb"))) {
		printf("usage: fxgl_host_test GECKO_SHADERS (from host_test.sh)\nFXGL_HOST_FAIL\n");
		return 1;
	}
	fseek(f, 0, SEEK_END);
	len = ftell(f);
	fseek(f, 0, SEEK_SET);
	g_src = malloc((size_t)len + 1);
	g_srclen = fread(g_src, 1, (size_t)len, f);
	g_src[g_srclen] = 0;
	fclose(f);

	printf("EGL (Android's window)\n");
	win.common.magic = (int)WINDOW_MAGIC;
	win.common.incRef = win_ref;
	win.common.decRef = win_unref;
	win.query = win_query;
	check(eglInitialize(d, NULL, NULL) == EGL_TRUE, "eglInitialize");
	check(eglChooseConfig(d, rgb16, cfgs, 8, &n) == EGL_TRUE && n >= 1, "Gecko's 16-bit config asked for");
	eglGetConfigAttrib(d, cfgs[0], EGL_RED_SIZE, &r);
	eglGetConfigAttrib(d, cfgs[0], EGL_GREEN_SIZE, &g);
	eglGetConfigAttrib(d, cfgs[0], EGL_BLUE_SIZE, &b);
	eglGetConfigAttrib(d, cfgs[0], EGL_ALPHA_SIZE, &a);
	eglGetConfigAttrib(d, cfgs[0], EGL_NATIVE_VISUAL_ID, &vis);
	check(r == 5 && g == 6 && b == 5 && a == 0 && vis == 4, "first config: 5-6-5, no alpha, visual RGB_565");
	s = eglCreateWindowSurface(d, cfgs[0], &win, NULL);
	c = eglCreateContext(d, cfgs[0], NULL, cx);
	check(s && c && eglMakeCurrent(d, s, s, c) == EGL_TRUE, "window surface, ES 2 context, current");
	eglQuerySurface(d, s, EGL_WIDTH, &w);
	eglQuerySurface(d, s, EGL_HEIGHT, &h);
	check(w == 240 && h == 432 && g_refs == 1, "the window's size from Android, one reference held");
	check(strstr(eglQueryString(d, EGL_EXTENSIONS), "EGL_KHR_image_base") &&
	      eglCreateImageKHR(d, EGL_NO_CONTEXT, 0x3140, &win, NULL) == NULL,
	      "EGL_KHR_image_base listed (Android 4.0's EGL passes on only what its driver lists), every image fails");

	printf("Gecko's programs\n");
	p_bgra = program(gecko("sLayerVS"), gecko("sBGRATextureLayerFS"), attrs);
	p_rgbx = program(gecko("sLayerVS"), gecko("sRGBXTextureLayerFS"), attrs);
	p_bgrx = program(gecko("sLayerVS"), gecko("sBGRXTextureLayerFS"), attrs);
	p_color = program(gecko("sLayerVS"), gecko("sSolidColorLayerFS"), attrs);
	p_copy = program(gecko("sCopyVS"), gecko("sCopy2DFS"), attrs);
	p_mask = program(gecko("sLayerMaskVS"), gecko("sBGRATextureLayerMaskFS"), attrs);
	check(sf_prog_get(p_bgra)->vkind == SF_V_GECKO && sf_prog_get(p_bgra)->fkind == SF_F_TEX_OP, "BGRA layer: texture x opacity");
	check(sf_prog_get(p_rgbx)->fkind == SF_F_TEX_RGB_OP && sf_prog_get(p_bgrx)->fkind == SF_F_TEX_RGB_OP, "RGBX and BGRX layers: opaque texture x opacity");
	check(sf_prog_get(p_color)->fkind == SF_F_UCOLOR, "colour layer: its colour");
	check(sf_prog_get(p_copy)->vkind == SF_V_TEX && sf_prog_get(p_copy)->fkind == SF_F_TEX, "copy: texture, position as given");
	check(sf_prog_get(p_mask)->vkind == SF_V_GECKO && sf_prog_get(p_mask)->fkind == SF_F_TEX_OP &&
	      sf_prog_get(p_mask)->u_tex[0] == glGetUniformLocation(p_mask, "uTexture"), "masked layer: its texture (not the mask)");

	printf("LayerManagerOGL::Initialize\n");
	glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE);
	glEnable(GL_BLEND);
	glGenFramebuffers(1, &fbo);
	glGenTextures(1, &ftex);
	glBindTexture(GL_TEXTURE_2D, ftex);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 5, 3, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
	glBindTexture(GL_TEXTURE_2D, 0);
	glBindFramebuffer(GL_FRAMEBUFFER, fbo);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, ftex, 0);
	check(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE, "a 5 x 3 texture FBO is complete");
	glBindFramebuffer(GL_FRAMEBUFFER, 0);
	glGenBuffers(1, &vbo);
	glBindBuffer(GL_ARRAY_BUFFER, vbo);
	glBufferData(GL_ARRAY_BUFFER, sizeof(quadbuf), quadbuf, GL_STATIC_DRAW);
	glBindBuffer(GL_ARRAY_BUFFER, 0);

	printf("a frame: a picture layer, a half-transparent one, a colour layer\n");
	for (i = 0; i < 64 * 32; i++) {	/* cairo's ARGB32: B, G, R, A in memory */
		pic[4 * i] = 0x10;
		pic[4 * i + 1] = 0x20;
		pic[4 * i + 2] = 0x30;
		pic[4 * i + 3] = 0xff;
	}
	glGenTextures(1, &tex);
	glBindTexture(GL_TEXTURE_2D, tex);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 64, 32, 0, GL_RGBA, GL_UNSIGNED_BYTE, pic);
	{
		struct sf_tex *t = sf_tex_get(tex);
		const struct sf_gtex *gt = t ? sf_tex_gpu(t) : NULL;

		check(gt && texel(gt, 0, 0) == 0xff302010u, "Gecko's B, G, R, A picture kept as it is: texel 0xff302010");
	}
	glViewport(0, 0, 240, 432);
	glClearColor(0, 0, 0, 0);
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D, tex);
	layer(p_bgra, vbo, 20, 30, 100, 50, 1.0f, IDENT);
	{
		/* the same layer moved by its own transform (a CSS translate) */
		float t[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 10, 200, 0, 1 };

		layer(p_bgra, vbo, 20, 30, 100, 50, 0.5f, t);
	}
	glUseProgram(p_color);
	glUniform4f(glGetUniformLocation(p_color, "uRenderColor"), 0.5f, 0, 0, 0.5f);
	layer(p_color, vbo, 0, 400, 240, 32, 1.0f, IDENT);
	eglSwapBuffers(d, s);
	for (i = 0; i < g_ndraws; i++)
		printf("  draw %d: %s %d vertices, x %.1f..%.1f y %.1f..%.1f, colour %08x, combine %08x\n", i,
		       g_draws[i].textured ? "textured" : "colour", g_draws[i].nv, g_draws[i].x0, g_draws[i].x1,
		       g_draws[i].y0, g_draws[i].y1, g_draws[i].abgr, g_draws[i].combine);
	check(g_ndraws == 4, "four draws (the clear, three layers)");
	if (g_ndraws == 4) {
		check(!g_draws[0].textured && near(g_draws[0].x1, 240) && near(g_draws[0].y1, 432) && g_draws[0].abgr == 0,
		      "the clear: the whole panel, transparent black");
		check(g_draws[1].textured && near(g_draws[1].x0, 20) && near(g_draws[1].x1, 120) && near(g_draws[1].y0, 30) &&
		      near(g_draws[1].y1, 80) && g_draws[1].abgr == 0xffffffffu, "the picture at (20, 30), 100 x 50, opaque");
		check(near(g_draws[1].u0, 0) && near(g_draws[1].v0, 0) && near(g_draws[1].u1, 1) && near(g_draws[1].v1, 1),
		      "its whole texture (64 x 32: a power of two, no padding)");
		check(g_draws[2].textured && near(g_draws[2].x0, 30) && near(g_draws[2].y0, 230) && near(g_draws[2].y1, 280) &&
		      g_draws[2].abgr == 0x80808080u, "the moved one at (30, 230), at half opacity (premultiplied)");
		check(!g_draws[3].textured && near(g_draws[3].y0, 400) && near(g_draws[3].y1, 432) &&
		      (g_draws[3].abgr & 0xff) == 0x80 && (g_draws[3].abgr >> 24) == 0x80 &&
		      ((g_draws[3].abgr >> 8) & 0xffff) == 0, "the colour layer: (0.5, 0, 0, 0.5) along the bottom");
	}
	check(g_last_target == 0, "drawn to the panel");

	printf("an intermediate surface twice the screen (an app zooming): drawn at half size\n");
	{
		static const float proj2[16] = { 2.0f / 480, 0, 0, 0, 0, -2.0f / 864, 0, 0, 0, 0, 0, 0, -1, 1, 0, 1 };
		GLuint big, bfbo;
		struct sf_tex *bt;

		glGenTextures(1, &big);
		glBindTexture(GL_TEXTURE_2D, big);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 480, 864, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
		glGenFramebuffers(1, &bfbo);
		glBindFramebuffer(GL_FRAMEBUFFER, bfbo);
		glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, big, 0);
		check(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE, "480 x 864 FBO complete");
		glViewport(0, 0, 480, 864);
		glBindTexture(GL_TEXTURE_2D, tex);
		/* the picture over the right half of it */
		g_proj = proj2;
		layer(p_bgra, vbo, 240, 0, 240, 864, 1.0f, IDENT);
		g_proj = PROJ;
		glBindFramebuffer(GL_FRAMEBUFFER, 0);
		for (i = 0; i < g_ndraws; i++)
			printf("  fbo draw %d: x %.1f..%.1f y %.1f..%.1f (target %u)\n", i, g_draws[i].x0, g_draws[i].x1,
			       g_draws[i].y0, g_draws[i].y1, g_last_target);
		check(g_last_target != 0 && g_ndraws == 1 && near(g_draws[0].x0, 120) && near(g_draws[0].x1, 240) &&
		      near(g_draws[0].y1, 432), "its scene drawn at half size: the right half is x 120..240");
		bt = sf_tex_get(big);
		glViewport(0, 0, 240, 432);
		glBindTexture(GL_TEXTURE_2D, big);
		layer(p_bgra, vbo, 0, 0, 240, 432, 1.0f, IDENT);
		eglSwapBuffers(d, s);
		check(bt && bt->w == 480 && bt->h == 864 && bt->gw == 240 && bt->gh == 432, "its texture: still 480 x 864 to GL, 240 x 432 drawn");
		check(g_ndraws == 1 && near(g_draws[0].u1, 240.0f / 256) && near(g_draws[0].v1, 432.0f / 512),
		      "drawn on the screen from the half-size picture (u to 240/256, v to 432/512)");
	}
	printf(g_bad ? "FXGL_HOST_FAIL\n" : "FXGL_HOST_OK\n");
	return g_bad ? 1 : 0;
}
