// SPDX-License-Identifier: MIT
/*
 * n7gl's EGL 1.4, for SurfaceFlinger: one display, four configs (RGB565,
 * RGBA8888, RGBX8888, BGRA8888, no depth, OpenGL ES 1.x only), contexts,
 * window and pbuffer surfaces and EGLImages of Android's window buffers.
 *
 * In app mode (main.c, an app on stage 1's list) each config is there twice,
 * without depth and with 16 bits of it (GLSurfaceView's default asks for
 * that; the GPU's depth is per tile, it costs no memory), they say they
 * render OpenGL ES 2.0 too, and a window surface is the app's own window: at
 * eglSwapBuffers the GPU draws the frame into a buffer of GPU memory, which
 * is then copied into the buffer the window gives (dequeue, gralloc lock,
 * queue), as Android's software GL does with the frame it drew itself.
 *
 * The window surface is SurfaceFlinger's framebuffer window. Its buffers
 * are never drawn into: the GPU draws Android's RGB565 frame itself, the
 * one fb565_lite copies to the panel (mbx.c's MBX_FB565 target), at each
 * eglSwapBuffers. The buffers' content is not kept between frames
 * (EGL_BUFFER_DESTROYED, no swap rectangle), so SurfaceFlinger draws every
 * frame whole, which the GPU does at no cost to the CPU.
 */
#include "n7gl.h"

#define CTX_MAGIC 0x6e37636fu
#define SURF_MAGIC 0x6e377366u
#define IMG_MAGIC 0x6e37696du
#define DPY ((EGLDisplay)1)

struct cfg { int r, g, b, a, visual; };
static const struct cfg cfgs[] = {
	{ 5, 6, 5, 0, HAL_PIXEL_FORMAT_RGB_565 },
	{ 8, 8, 8, 8, HAL_PIXEL_FORMAT_RGBA_8888 },
	{ 8, 8, 8, 0, HAL_PIXEL_FORMAT_RGBX_8888 },
	{ 8, 8, 8, 8, HAL_PIXEL_FORMAT_BGRA_8888 },
};
#define NCFG ((int)(sizeof(cfgs) / sizeof(cfgs[0])))
/* app mode: each config twice, without depth and with 16 bits of it: apps'
 * choosers ask for either, some exactly (Angry Birds' port: 5-6-5, no
 * alpha, depth 0, stencil 0, equal; GLSurfaceView's own: depth 16 or more) */
static int ncfg(void)
{
	return n7_gpu_mode == 2 ? 2 * NCFG : NCFG;
}

struct ectx {
	uint32_t magic;
	int cfg, ever, gone;
	struct n7_ctx *gl;
};
struct esurf {
	uint32_t magic;
	int cfg, window, w, h, gone, current;
	struct ANativeWindow *win;
	/* app mode: the frame in GPU memory (fmt: 1 RGB565, 0xe ARGB8888) */
	struct n7_gtex tgt;
	uint32_t tstride;
	int tw, th, tfmt;
};
struct eimg {
	uint32_t magic;
	int refs;			/* EGL's own + textures' */
	struct ANativeWindowBuffer *buf;
};

static int g_err = EGL_SUCCESS;
static struct ectx *g_ctx;
static struct esurf *g_draw, *g_read;

static EGLBoolean fail(int e)
{
	g_err = e;
	return EGL_FALSE;
}

/* app mode: a game's EGL calls that set up and take down its drawing
 * (not the per-frame ones), with the thread, in the log: what a game does
 * when it is left and brought back. The first 24 of each kind. */
#define TRACE(...) do { static int n_; if (n7_gpu_mode == 2 && n_++ < 24) n7_log(LOG_INFO, __VA_ARGS__); } while (0)

static int cfg_index(EGLConfig c)
{
	int i = (int)(intptr_t)c - 1;

	return i >= 0 && i < ncfg() ? i : -1;
}

static int cfg_attr(int i, EGLint a, EGLint *v)
{
	const struct cfg *c = &cfgs[i % NCFG];

	switch (a) {
	case EGL_BUFFER_SIZE: *v = c->r + c->g + c->b + c->a; break;
	case EGL_RED_SIZE: *v = c->r; break;
	case EGL_GREEN_SIZE: *v = c->g; break;
	case EGL_BLUE_SIZE: *v = c->b; break;
	case EGL_ALPHA_SIZE: *v = c->a; break;
	case EGL_DEPTH_SIZE: *v = i >= NCFG ? 16 : 0; break;
	case EGL_STENCIL_SIZE: case EGL_LEVEL: case EGL_SAMPLES:
	case EGL_SAMPLE_BUFFERS: case EGL_LUMINANCE_SIZE: case EGL_ALPHA_MASK_SIZE:
	case EGL_TRANSPARENT_RED_VALUE: case EGL_TRANSPARENT_GREEN_VALUE: case EGL_TRANSPARENT_BLUE_VALUE:
		*v = 0; break;
	case EGL_CONFIG_CAVEAT: case EGL_TRANSPARENT_TYPE: *v = EGL_NONE; break;
	case EGL_CONFIG_ID: *v = i + 1; break;
	case EGL_MAX_PBUFFER_WIDTH: case EGL_MAX_PBUFFER_HEIGHT: *v = 2048; break;
	case EGL_MAX_PBUFFER_PIXELS: *v = 2048 * 2048; break;
	case EGL_NATIVE_RENDERABLE: *v = EGL_TRUE; break;
	case EGL_NATIVE_VISUAL_ID: case EGL_NATIVE_VISUAL_TYPE: *v = c->visual; break;
	case EGL_SURFACE_TYPE: *v = EGL_WINDOW_BIT | EGL_PBUFFER_BIT; break;
	case EGL_BIND_TO_TEXTURE_RGB: case EGL_BIND_TO_TEXTURE_RGBA: *v = EGL_FALSE; break;
	case EGL_MIN_SWAP_INTERVAL: case EGL_MAX_SWAP_INTERVAL: *v = 1; break;
	case EGL_COLOR_BUFFER_TYPE: *v = EGL_RGB_BUFFER; break;
	case EGL_RENDERABLE_TYPE: case EGL_CONFORMANT: *v = n7_gpu_mode == 2 ? EGL_OPENGL_ES_BIT | 4 : EGL_OPENGL_ES_BIT; break;
	case EGL_RECORDABLE_ANDROID: case EGL_FRAMEBUFFER_TARGET_ANDROID: *v = EGL_TRUE; break;
	default: return 0;
	}
	return 1;
}

static int cfg_match(int i, const EGLint *al)
{
	for (; al && al[0] != EGL_NONE; al += 2) {
		EGLint a = al[0], want = al[1], have;

		if (want == EGL_DONT_CARE || a == EGL_MAX_PBUFFER_WIDTH || a == EGL_MAX_PBUFFER_HEIGHT ||
		    a == EGL_MAX_PBUFFER_PIXELS)
			continue;
		if (!cfg_attr(i, a, &have))
			return 0;	/* an attribute this config does not know */
		switch (a) {
		case EGL_BUFFER_SIZE: case EGL_RED_SIZE: case EGL_GREEN_SIZE: case EGL_BLUE_SIZE:
		case EGL_ALPHA_SIZE: case EGL_DEPTH_SIZE: case EGL_STENCIL_SIZE: case EGL_SAMPLES:
		case EGL_SAMPLE_BUFFERS: case EGL_LUMINANCE_SIZE: case EGL_ALPHA_MASK_SIZE:
			if (have < want)
				return 0;
			break;
		case EGL_SURFACE_TYPE: case EGL_RENDERABLE_TYPE: case EGL_CONFORMANT:
			if ((have & want) != want)
				return 0;
			break;
		default:
			if (have != want)
				return 0;
		}
	}
	return 1;
}

/* ---- displays and configs ---- */
EGLDisplay n7i_eglGetDisplay(EGLNativeDisplayType d) { (void)d; return DPY; }
EGLBoolean n7i_eglInitialize(EGLDisplay d, EGLint *major, EGLint *minor)
{
	TRACE("egl: Initialize (thread %d)", gettid());
	if (d != DPY)
		return fail(EGL_BAD_DISPLAY);
	if (major) *major = 1;
	if (minor) *minor = 4;
	return EGL_TRUE;
}
EGLBoolean n7i_eglTerminate(EGLDisplay d)
{
	TRACE("egl: Terminate (thread %d)", gettid());
	return d == DPY ? EGL_TRUE : fail(EGL_BAD_DISPLAY);
}
EGLint n7i_eglGetError(void) { int e = g_err; g_err = EGL_SUCCESS; return e; }
const char *n7i_eglQueryString(EGLDisplay d, EGLint name)
{
	if (d != DPY) {
		g_err = EGL_BAD_DISPLAY;
		return NULL;
	}
	switch (name) {
	case EGL_VENDOR: return "OSoniPodNano";
	case EGL_VERSION: return "1.4 n7gl";
	case EGL_EXTENSIONS: return "EGL_KHR_image_base EGL_ANDROID_image_native_buffer";
	case EGL_CLIENT_APIS: return "OpenGL_ES";
	}
	g_err = EGL_BAD_PARAMETER;
	return NULL;
}
EGLBoolean n7i_eglGetConfigs(EGLDisplay d, EGLConfig *c, EGLint size, EGLint *num)
{
	int i, n = 0;

	if (d != DPY)
		return fail(EGL_BAD_DISPLAY);
	if (!num)
		return fail(EGL_BAD_PARAMETER);
	for (i = 0; i < ncfg(); i++) {
		if (c && n >= size)
			break;
		if (c)
			c[n] = (EGLConfig)(intptr_t)(i + 1);
		n++;
	}
	*num = n;
	return EGL_TRUE;
}
EGLBoolean n7i_eglChooseConfig(EGLDisplay d, const EGLint *al, EGLConfig *c, EGLint size, EGLint *num)
{
	int i, n = 0;

	if (d != DPY)
		return fail(EGL_BAD_DISPLAY);
	if (!num)
		return fail(EGL_BAD_PARAMETER);
	for (i = 0; i < ncfg(); i++) {
		if (!cfg_match(i, al))
			continue;
		if (c && n >= size)
			break;
		if (c)
			c[n] = (EGLConfig)(intptr_t)(i + 1);
		n++;
	}
	*num = n;
	return EGL_TRUE;
}
EGLBoolean n7i_eglGetConfigAttrib(EGLDisplay d, EGLConfig c, EGLint a, EGLint *v)
{
	int i = cfg_index(c);

	if (d != DPY)
		return fail(EGL_BAD_DISPLAY);
	if (i < 0)
		return fail(EGL_BAD_CONFIG);
	if (!v || !cfg_attr(i, a, v))
		return fail(EGL_BAD_ATTRIBUTE);
	return EGL_TRUE;
}

/* ---- contexts ---- */
EGLContext n7i_eglCreateContext(EGLDisplay d, EGLConfig c, EGLContext share, const EGLint *al)
{
	struct ectx *x;
	int i = cfg_index(c);

	(void)share;
	if (d != DPY) {
		g_err = EGL_BAD_DISPLAY;
		return EGL_NO_CONTEXT;
	}
	if (i < 0) {
		g_err = EGL_BAD_CONFIG;
		return EGL_NO_CONTEXT;
	}
	/* OpenGL ES 1.x only; in app mode a request for 2.0 is taken too: an
	 * app that asks for it but draws with 1.x (Angry Birds' port: its
	 * config chooser wants 2.0, its code is 1.x) then works, as Android's
	 * EGL fills both of its tables from this one driver */
	for (; al && al[0] != EGL_NONE; al += 2)
		if (al[0] == EGL_CONTEXT_CLIENT_VERSION && al[1] != 1 && !(n7_gpu_mode == 2 && al[1] == 2)) {
			g_err = EGL_BAD_CONFIG;
			return EGL_NO_CONTEXT;
		}
	x = calloc(1, sizeof(*x));
	if (!x || !(x->gl = n7_ctx_new())) {
		free(x);
		g_err = EGL_BAD_ALLOC;
		return EGL_NO_CONTEXT;
	}
	x->magic = CTX_MAGIC;
	x->cfg = i;
	TRACE("egl: CreateContext config %d -> %p (thread %d)", i + 1, (void *)x, gettid());
	return x;
}

static struct ectx *ctx_of(EGLContext c)
{
	struct ectx *x = c;

	return x && x->magic == CTX_MAGIC ? x : NULL;
}

static struct esurf *surf_of(EGLSurface s)
{
	struct esurf *x = s;

	return x && x->magic == SURF_MAGIC ? x : NULL;
}

static void ctx_destroy(struct ectx *x)
{
	x->magic = 0;
	n7_ctx_free(x->gl);
	free(x);
}

static void surf_destroy(struct esurf *s)
{
	s->magic = 0;
	n7_gtex_free(&s->tgt);
	if (s->win)
		s->win->common.decRef(&s->win->common);
	free(s);
}

EGLBoolean n7i_eglDestroyContext(EGLDisplay d, EGLContext c)
{
	struct ectx *x = ctx_of(c);

	if (d != DPY)
		return fail(EGL_BAD_DISPLAY);
	TRACE("egl: DestroyContext %p%s (thread %d)", c, !x ? " (not a context)" : x == g_ctx ? " (current: later)" : "", gettid());
	if (!x)
		return fail(EGL_BAD_CONTEXT);
	if (x == g_ctx)
		x->gone = 1;	/* freed when it stops being current */
	else
		ctx_destroy(x);
	return EGL_TRUE;
}

EGLBoolean n7i_eglQueryContext(EGLDisplay d, EGLContext c, EGLint a, EGLint *v)
{
	struct ectx *x = ctx_of(c);

	if (d != DPY)
		return fail(EGL_BAD_DISPLAY);
	if (!x || !v)
		return fail(EGL_BAD_CONTEXT);
	switch (a) {
	case EGL_CONFIG_ID: *v = x->cfg + 1; break;
	case EGL_CONTEXT_CLIENT_TYPE: *v = EGL_OPENGL_ES_API; break;
	case EGL_CONTEXT_CLIENT_VERSION: *v = 1; break;
	case EGL_RENDER_BUFFER: *v = EGL_BACK_BUFFER; break;
	default: return fail(EGL_BAD_ATTRIBUTE);
	}
	return EGL_TRUE;
}

/* ---- surfaces ---- */
static void win_size(struct esurf *s)
{
	int w = 0, h = 0;

	if (s->win && s->win->query(s->win, NATIVE_WINDOW_WIDTH, &w) == 0 &&
	    s->win->query(s->win, NATIVE_WINDOW_HEIGHT, &h) == 0 && w > 0 && h > 0) {
		s->w = w;
		s->h = h;
	}
}

EGLSurface n7i_eglCreateWindowSurface(EGLDisplay d, EGLConfig c, EGLNativeWindowType w, const EGLint *al)
{
	struct ANativeWindow *win = (struct ANativeWindow *)w;
	struct esurf *s;
	int i = cfg_index(c);

	(void)al;
	if (d != DPY || i < 0) {
		g_err = d != DPY ? EGL_BAD_DISPLAY : EGL_BAD_CONFIG;
		return EGL_NO_SURFACE;
	}
	if (!win || win->common.magic != (int)ANDROID_NATIVE_WINDOW_MAGIC) {
		g_err = EGL_BAD_NATIVE_WINDOW;
		return EGL_NO_SURFACE;
	}
	s = calloc(1, sizeof(*s));
	if (!s) {
		g_err = EGL_BAD_ALLOC;
		return EGL_NO_SURFACE;
	}
	s->magic = SURF_MAGIC;
	s->cfg = i;
	s->window = 1;
	s->win = win;
	win->common.incRef(&win->common);
	s->w = 240;
	s->h = 432;
	win_size(s);
	/* app mode: the window's buffers are written by the CPU (the frame is
	 * copied in), as Android's software GL asks (NATIVE_WINDOW_SET_USAGE) */
	if (n7_gpu_mode == 2 && win->perform)
		win->perform(win, 0, GRALLOC_USAGE_SW_READ_OFTEN | GRALLOC_USAGE_SW_WRITE_OFTEN);
	n7_log(LOG_INFO, "window surface %dx%d, config %d", s->w, s->h, i + 1);
	return s;
}

EGLSurface n7i_eglCreatePbufferSurface(EGLDisplay d, EGLConfig c, const EGLint *al)
{
	struct esurf *s;
	int i = cfg_index(c);

	if (d != DPY || i < 0) {
		g_err = d != DPY ? EGL_BAD_DISPLAY : EGL_BAD_CONFIG;
		return EGL_NO_SURFACE;
	}
	s = calloc(1, sizeof(*s));
	if (!s) {
		g_err = EGL_BAD_ALLOC;
		return EGL_NO_SURFACE;
	}
	s->magic = SURF_MAGIC;
	s->cfg = i;
	s->w = s->h = 1;
	for (; al && al[0] != EGL_NONE; al += 2) {
		if (al[0] == EGL_WIDTH)
			s->w = al[1];
		else if (al[0] == EGL_HEIGHT)
			s->h = al[1];
	}
	return s;
}

EGLSurface n7i_eglCreatePixmapSurface(EGLDisplay d, EGLConfig c, EGLNativePixmapType p, const EGLint *al)
{
	(void)d; (void)c; (void)p; (void)al;
	g_err = EGL_BAD_MATCH;
	return EGL_NO_SURFACE;
}

EGLSurface n7i_eglCreatePbufferFromClientBuffer(EGLDisplay d, EGLenum t, EGLClientBuffer b, EGLConfig c, const EGLint *al)
{
	(void)d; (void)t; (void)b; (void)c; (void)al;
	g_err = EGL_BAD_PARAMETER;
	return EGL_NO_SURFACE;
}

EGLBoolean n7i_eglDestroySurface(EGLDisplay d, EGLSurface sf)
{
	struct esurf *s = surf_of(sf);

	if (d != DPY)
		return fail(EGL_BAD_DISPLAY);
	TRACE("egl: DestroySurface %p%s (thread %d)", sf, !s ? " (not a surface)" : (s == g_draw || s == g_read) ? " (current: later)" : "", gettid());
	if (!s)
		return fail(EGL_BAD_SURFACE);
	if (s == g_draw || s == g_read)
		s->gone = 1;
	else
		surf_destroy(s);
	return EGL_TRUE;
}

EGLBoolean n7i_eglQuerySurface(EGLDisplay d, EGLSurface sf, EGLint a, EGLint *v)
{
	struct esurf *s = surf_of(sf);

	if (d != DPY)
		return fail(EGL_BAD_DISPLAY);
	if (!s || !v)
		return fail(EGL_BAD_SURFACE);
	if (s->window)
		win_size(s);
	switch (a) {
	case EGL_WIDTH: *v = s->w; break;
	case EGL_HEIGHT: *v = s->h; break;
	case EGL_CONFIG_ID: *v = s->cfg + 1; break;
	case EGL_SWAP_BEHAVIOR: *v = EGL_BUFFER_DESTROYED; break;
	case EGL_RENDER_BUFFER: *v = EGL_BACK_BUFFER; break;
	case EGL_HORIZONTAL_RESOLUTION: case EGL_VERTICAL_RESOLUTION: *v = EGL_UNKNOWN; break;
	case EGL_PIXEL_ASPECT_RATIO: *v = EGL_DISPLAY_SCALING; break;
	case EGL_TEXTURE_FORMAT: case EGL_TEXTURE_TARGET: *v = EGL_NO_TEXTURE; break;
	case EGL_MIPMAP_TEXTURE: case EGL_MIPMAP_LEVEL: case EGL_LARGEST_PBUFFER: *v = 0; break;
	case EGL_MULTISAMPLE_RESOLVE: *v = 0x309A; break;	/* EGL_MULTISAMPLE_RESOLVE_DEFAULT */
	default: return fail(EGL_BAD_ATTRIBUTE);
	}
	return EGL_TRUE;
}

EGLBoolean n7i_eglSurfaceAttrib(EGLDisplay d, EGLSurface sf, EGLint a, EGLint v)
{
	if (d != DPY)
		return fail(EGL_BAD_DISPLAY);
	if (!surf_of(sf))
		return fail(EGL_BAD_SURFACE);
	/* the frame is drawn whole each time: no preserved buffers */
	if (a == EGL_SWAP_BEHAVIOR && v == EGL_BUFFER_PRESERVED)
		return fail(EGL_BAD_MATCH);
	return EGL_TRUE;
}

EGLBoolean n7i_eglBindTexImage(EGLDisplay d, EGLSurface s, EGLint b) { (void)d; (void)s; (void)b; return fail(EGL_BAD_MATCH); }
EGLBoolean n7i_eglReleaseTexImage(EGLDisplay d, EGLSurface s, EGLint b) { (void)d; (void)s; (void)b; return fail(EGL_BAD_MATCH); }
EGLBoolean n7i_eglCopyBuffers(EGLDisplay d, EGLSurface s, EGLNativePixmapType p) { (void)d; (void)s; (void)p; return fail(EGL_BAD_NATIVE_PIXMAP); }
EGLBoolean n7i_eglSwapInterval(EGLDisplay d, EGLint i) { (void)i; return d == DPY ? EGL_TRUE : fail(EGL_BAD_DISPLAY); }

/* ---- current ---- */
static void unbind_current(void)
{
	struct esurf *d = g_draw, *r = g_read;
	struct ectx *c = g_ctx;

	g_draw = g_read = NULL;
	g_ctx = NULL;
	n7_ctx_bind(NULL, 0, 0, 0, 0);
	if (d && d->gone)
		surf_destroy(d);
	if (r && r != d && r->gone)
		surf_destroy(r);
	if (c && c->gone)
		ctx_destroy(c);
}

EGLBoolean n7i_eglMakeCurrent(EGLDisplay d, EGLSurface draw, EGLSurface read, EGLContext c)
{
	struct ectx *x = ctx_of(c);
	struct esurf *s = surf_of(draw), *r = surf_of(read);

	TRACE("egl: MakeCurrent %p %p %p (thread %d; was %p %p)", draw, read, c, gettid(), (void *)g_draw, (void *)g_ctx);
	if (d != DPY)
		return fail(EGL_BAD_DISPLAY);
	if (c == EGL_NO_CONTEXT) {
		if (draw != EGL_NO_SURFACE || read != EGL_NO_SURFACE)
			return fail(EGL_BAD_MATCH);
		unbind_current();
		return EGL_TRUE;
	}
	if (!x)
		return fail(EGL_BAD_CONTEXT);
	if (!s || !r)
		return fail(EGL_BAD_SURFACE);
	if (g_ctx != x || g_draw != s || g_read != r) {
		struct esurf *od = g_draw, *orr = g_read;
		struct ectx *oc = g_ctx;

		g_ctx = x;
		g_draw = s;
		g_read = r;
		if (od && od != s && od != r && od->gone)
			surf_destroy(od);
		if (orr && orr != od && orr != s && orr != r && orr->gone)
			surf_destroy(orr);
		if (oc && oc != x && oc->gone)
			ctx_destroy(oc);
	}
	if (s->window)
		win_size(s);
	n7_ctx_bind(x->gl, s->w, s->h, !x->ever, s->window);
	x->ever = 1;
	return EGL_TRUE;
}

EGLContext n7i_eglGetCurrentContext(void) { return g_ctx; }
EGLSurface n7i_eglGetCurrentSurface(EGLint which) { return which == EGL_READ ? g_read : g_draw; }
EGLDisplay n7i_eglGetCurrentDisplay(void) { return g_ctx ? DPY : EGL_NO_DISPLAY; }
EGLBoolean n7i_eglReleaseThread(void)
{
	TRACE("egl: ReleaseThread (thread %d)", gettid());
	unbind_current();
	return EGL_TRUE;
}
EGLBoolean n7i_eglWaitGL(void) { return EGL_TRUE; }
EGLBoolean n7i_eglWaitNative(EGLint e) { (void)e; return EGL_TRUE; }
EGLBoolean n7i_eglWaitClient(void) { return EGL_TRUE; }
EGLBoolean n7i_eglBindAPI(EGLenum api) { return api == EGL_OPENGL_ES_API ? EGL_TRUE : fail(EGL_BAD_PARAMETER); }
EGLenum n7i_eglQueryAPI(void) { return EGL_OPENGL_ES_API; }

/* app mode: one frame into the window: the GPU draws it into s->tgt, then
 * it is copied into the buffer the window gives (its rows top first, as
 * the GPU's) */
static void row_out(uint8_t *d, const uint8_t *s, int w, int hal, int tfmt)
{
	int x;

	if (tfmt == 1 || hal == HAL_PIXEL_FORMAT_BGRA_8888) {
		memcpy(d, s, (size_t)w * (tfmt == 1 ? 2 : 4));
		return;
	}
	for (x = 0; x < w; x++, d += 4, s += 4) {	/* ARGB (B, G, R, A bytes) to RGBA */
		d[0] = s[2];
		d[1] = s[1];
		d[2] = s[0];
		d[3] = hal == HAL_PIXEL_FORMAT_RGBX_8888 ? 0xff : s[3];
	}
}

static int app_swap(struct esurf *s)
{
	const struct gralloc_module_t *g = n7_gralloc();
	struct ANativeWindowBuffer *b = NULL;
	int hal = HAL_PIXEL_FORMAT_RGB_565, tfmt, bpp, y, w, h, r;
	void *p = NULL;
	static int said;

	win_size(s);
	if (s->win->query(s->win, NATIVE_WINDOW_FORMAT, &hal) != 0)
		hal = HAL_PIXEL_FORMAT_RGB_565;
	tfmt = hal == HAL_PIXEL_FORMAT_RGB_565 ? 1 : 0xe;
	bpp = tfmt == 1 ? 2 : 4;
	if (!s->tgt.bo || s->tw != s->w || s->th != s->h || s->tfmt != tfmt) {
		s->tstride = (uint32_t)((s->w + 15) & ~15) * (uint32_t)bpp;
		/* a row more than the frame: a strip that starts inside a row
		 * (n7_scene_run_big) still has its whole height inside, as the
		 * kernel checks */
		if (n7_bo_alloc(&s->tgt, s->tstride * (uint32_t)(s->h + 1))) {
			if (said++ < 4)
				n7_log(LOG_WARN, "no GPU memory for a %dx%d window", s->w, s->h);
			return -1;
		}
		memset(s->tgt.map, 0, s->tgt.bytes);
		s->tw = s->w;
		s->th = s->h;
		s->tfmt = tfmt;
		n7_log(LOG_INFO, "app window %dx%d, format %d", s->w, s->h, hal);
	}
	n7_frame_to(s->tgt.bo, s->tstride, (uint32_t)tfmt, s->w, s->h);
	if (!g || s->win->dequeueBuffer_old(s->win, &b) != 0 || !b) {
		if (said++ < 4)
			n7_log(LOG_WARN, "the window gave no buffer");
		return -1;
	}
	if (s->win->lockBuffer_old)
		s->win->lockBuffer_old(s->win, b);
	r = g->lock(g, b->handle, GRALLOC_USAGE_SW_WRITE_OFTEN, 0, 0, b->width, b->height, &p);
	if (r == 0 && p) {
		int dbpp = b->format == HAL_PIXEL_FORMAT_RGB_565 ? 2 : 4;

		w = b->width < s->w ? b->width : s->w;
		h = b->height < s->h ? b->height : s->h;
		if ((dbpp == 2) != (tfmt == 1)) {
			if (said++ < 4)
				n7_log(LOG_WARN, "window buffer format %d, frame drawn as %d", b->format, hal);
		} else {
			for (y = 0; y < h; y++)
				row_out((uint8_t *)p + (size_t)y * b->stride * dbpp,
					(const uint8_t *)s->tgt.map + (size_t)y * s->tstride, w, b->format, tfmt);
		}
		g->unlock(g, b->handle);
	} else if (said++ < 4) {
		n7_log(LOG_WARN, "gralloc lock of the window's buffer failed (%d)", r);
	}
	r = s->win->queueBuffer_old(s->win, b);
	{
		/* the frames a second, in the log every 10 s */
		static unsigned frames;
		static long t0;
		struct n7_timeval tv;

		frames++;
		if (gettimeofday(&tv, NULL) == 0) {
			if (!t0) {
				t0 = tv.sec;
				frames = 0;
			} else if (tv.sec - t0 >= 10) {
				n7_log(LOG_INFO, "%u frames in %ld s (%u.%u a second), %u KB of GPU memory", frames, tv.sec - t0,
				       frames / (unsigned)(tv.sec - t0), frames * 10u / (unsigned)(tv.sec - t0) % 10u,
				       (unsigned)(n7_gpu_bytes / 1024u));
				frames = 0;
				t0 = tv.sec;
			}
		}
	}
	return r;
}

EGLBoolean n7i_eglSwapBuffers(EGLDisplay d, EGLSurface sf)
{
	struct esurf *s = surf_of(sf);

	if (d != DPY)
		return fail(EGL_BAD_DISPLAY);
	if (!s) {
		TRACE("egl: SwapBuffers %p: not a surface (thread %d)", sf, gettid());
		return fail(EGL_BAD_SURFACE);
	}
	if (s->window && s != g_draw)
		TRACE("egl: SwapBuffers %p: not the current surface (thread %d)", sf, gettid());
	if (s->window && s == g_draw) {
		if (n7_gpu_mode == 2)
			app_swap(s);
		else
			n7_frame_done();
	}
	return EGL_TRUE;
}

/* ---- images ---- */
EGLImageKHR n7i_eglCreateImageKHR(EGLDisplay d, EGLContext c, EGLenum target, EGLClientBuffer buf, const EGLint *al)
{
	struct ANativeWindowBuffer *b = (struct ANativeWindowBuffer *)buf;
	struct eimg *im;

	(void)al;
	if (d != DPY) {
		g_err = EGL_BAD_DISPLAY;
		return EGL_NO_IMAGE_KHR;
	}
	if (c != EGL_NO_CONTEXT || target != EGL_NATIVE_BUFFER_ANDROID || !b ||
	    b->common.magic != (int)ANDROID_NATIVE_BUFFER_MAGIC) {
		g_err = EGL_BAD_PARAMETER;
		return EGL_NO_IMAGE_KHR;
	}
	im = calloc(1, sizeof(*im));
	if (!im) {
		g_err = EGL_BAD_ALLOC;
		return EGL_NO_IMAGE_KHR;
	}
	im->magic = IMG_MAGIC;
	im->refs = 1;
	im->buf = b;
	b->common.incRef(&b->common);
	return im;
}

void n7_image_ref(void *image, int ref)
{
	struct eimg *im = image;

	if (!im || im->magic != IMG_MAGIC)
		return;
	if (ref) {
		im->refs++;
		return;
	}
	if (--im->refs == 0) {
		im->magic = 0;
		im->buf->common.decRef(&im->buf->common);
		free(im);
	}
}

struct ANativeWindowBuffer *n7_image_buffer(void *image)
{
	struct eimg *im = image;

	return im && im->magic == IMG_MAGIC ? im->buf : NULL;
}

EGLBoolean n7i_eglDestroyImageKHR(EGLDisplay d, EGLImageKHR image)
{
	struct eimg *im = image;

	if (d != DPY)
		return fail(EGL_BAD_DISPLAY);
	if (!im || im->magic != IMG_MAGIC)
		return fail(EGL_BAD_PARAMETER);
	n7_image_ref(im, 0);
	return EGL_TRUE;
}

/* fence sync is not offered (EGL_EXTENSIONS), so these are not called */
EGLSyncKHR n7i_eglCreateSyncKHR(EGLDisplay d, EGLenum t, const EGLint *al) { (void)d; (void)t; (void)al; g_err = EGL_BAD_ATTRIBUTE; return EGL_NO_SYNC_KHR; }
EGLBoolean n7i_eglDestroySyncKHR(EGLDisplay d, EGLSyncKHR s) { (void)d; (void)s; return EGL_TRUE; }
EGLint n7i_eglClientWaitSyncKHR(EGLDisplay d, EGLSyncKHR s, EGLint f, EGLTimeKHR t) { (void)d; (void)s; (void)f; (void)t; return 0x30F6; }
EGLBoolean n7i_eglGetSyncAttribKHR(EGLDisplay d, EGLSyncKHR s, EGLint a, EGLint *v) { (void)d; (void)s; (void)a; (void)v; return fail(EGL_BAD_PARAMETER); }
EGLBoolean n7i_eglLockSurfaceKHR(EGLDisplay d, EGLSurface s, const EGLint *al) { (void)d; (void)s; (void)al; return fail(EGL_BAD_ACCESS); }
EGLBoolean n7i_eglUnlockSurfaceKHR(EGLDisplay d, EGLSurface s) { (void)d; (void)s; return fail(EGL_BAD_ACCESS); }

/* main.c's table: our own function for a name, or NULL */
void *n7_impl(const char *name);
void *n7i_eglGetProcAddress(const char *name)
{
	return name ? n7_impl(name) : NULL;
}
