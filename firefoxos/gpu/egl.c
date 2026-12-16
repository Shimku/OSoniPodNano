// SPDX-License-Identifier: MIT
/*
 * EGL for Firefox OS (b2g, Gecko 18) on the iPod nano's GPU: Android's EGL
 * loader (/system/lib/libEGL.so, egl.cfg "0 0 android") loads this as
 * /system/lib/egl/libGLES_android.so, and the GL under it is sfgl's
 * (sailfish-real/gpu: gl.c, prog.c, draw.c, mbx.c, built with SF_ANDROID).
 *
 * One display, two configurations (RGB565, which Gecko takes on the nano's
 * 16-bit screen, and RGBA8888), OpenGL ES 2.0 contexts, a window surface
 * that is the panel (Gecko's window is Android's framebuffer window; its
 * buffers are never drawn into: the GPU draws the panel at eglSwapBuffers),
 * pbuffers that draw nowhere (Gecko's shared context only makes itself
 * current). No EGLImages (eglCreateImageKHR is there and fails): Gecko then
 * uploads its layers with glTexImage2D.
 *
 * Without a working GPU (no /dev/mbx, or the kernel has counted 20 failed
 * frames since the iPod started) eglInitialize fails and Gecko draws in
 * software, as before. If the GPU fails 20 frames in a row, b2g ends
 * (mbx.c), init starts it again, and it then draws in software.
 */
#include "sfgl.h"
#include "android_window.h"

#define EAPI(ret, name, args) SF_EXPORT ret name args
#define DPY ((EGLDisplay)1)

struct cfg { int r, g, b, a, visual; };
static const struct cfg cfgs[] = {
	{ 5, 6, 5, 0, HAL_PIXEL_FORMAT_RGB_565 },
	{ 8, 8, 8, 8, HAL_PIXEL_FORMAT_RGBA_8888 },
};
#define NCFG ((int)(sizeof(cfgs) / sizeof(cfgs[0])))
#define CFG(i) ((EGLConfig)&cfgs[i])

struct sf_surface {
	int window;		/* 1 the panel, 0 a pbuffer */
	int cfg;
	int w, h;
	struct ANativeWindow *win;
};

static int g_init;
/* one thread draws (b2g's main thread) */
static EGLint g_err = EGL_SUCCESS;
static struct sf_surface *g_draw, *g_read;
static struct sf_ctx *g_ctx;

static EGLBoolean fail(EGLint e)
{
	g_err = e;
	return EGL_FALSE;
}

static int dpy_ok(EGLDisplay d)
{
	if (d != DPY) {
		g_err = EGL_BAD_DISPLAY;
		return 0;
	}
	if (!g_init) {
		g_err = EGL_NOT_INITIALIZED;
		return 0;
	}
	return 1;
}

static int cfg_index(EGLConfig c)
{
	int i;

	for (i = 0; i < NCFG; i++)
		if (c == CFG(i))
			return i;
	return -1;
}

static EGLint cfg_attr(int i, EGLint a)
{
	const struct cfg *c = &cfgs[i];

	switch (a) {
	case EGL_BUFFER_SIZE: return c->r + c->g + c->b + c->a;
	case EGL_RED_SIZE: return c->r;
	case EGL_GREEN_SIZE: return c->g;
	case EGL_BLUE_SIZE: return c->b;
	case EGL_ALPHA_SIZE: return c->a;
	case EGL_CONFIG_ID: return i + 1;
	case EGL_NATIVE_VISUAL_ID: return c->visual;
	case EGL_NATIVE_RENDERABLE: return EGL_TRUE;
	case EGL_SURFACE_TYPE: return EGL_WINDOW_BIT | EGL_PBUFFER_BIT;
	case EGL_RENDERABLE_TYPE: case EGL_CONFORMANT: return EGL_OPENGL_ES2_BIT;
	case EGL_COLOR_BUFFER_TYPE: return EGL_RGB_BUFFER;
	case EGL_CONFIG_CAVEAT: case EGL_TRANSPARENT_TYPE: return EGL_NONE;
	case EGL_MAX_PBUFFER_WIDTH: return SF_SW;
	case EGL_MAX_PBUFFER_HEIGHT: return SF_SH;
	case EGL_MAX_PBUFFER_PIXELS: return SF_SW * SF_SH;
	case EGL_MIN_SWAP_INTERVAL: return 0;
	case EGL_MAX_SWAP_INTERVAL: return 1;
	}
	return 0;
}

EAPI(EGLDisplay, eglGetDisplay, (EGLNativeDisplayType d))
{
	(void)d;
	return DPY;
}

EAPI(EGLBoolean, eglInitialize, (EGLDisplay d, EGLint *major, EGLint *minor))
{
	if (d != DPY)
		return fail(EGL_BAD_DISPLAY);
	pthread_mutex_lock(&sf_lock);
	if (!g_init) {
		if (sf_gpu_open() != 0) {
			pthread_mutex_unlock(&sf_lock);
			sf_log("no GPU: Firefox OS draws in software");
			return fail(EGL_NOT_INITIALIZED);
		}
		g_init = 1;
		sf_scene_begin();
		sf_log("Firefox OS draws with the GPU (PowerVR MBX Lite)");
	}
	pthread_mutex_unlock(&sf_lock);
	if (major)
		*major = 1;
	if (minor)
		*minor = 4;
	g_err = EGL_SUCCESS;
	return EGL_TRUE;
}

EAPI(EGLBoolean, eglTerminate, (EGLDisplay d)) { return d == DPY ? EGL_TRUE : fail(EGL_BAD_DISPLAY); }

EAPI(const char *, eglQueryString, (EGLDisplay d, EGLint name))
{
	if (!dpy_ok(d))
		return NULL;
	switch (name) {
	case EGL_VENDOR: return "OSoniPodNano";
	case EGL_VERSION: return "1.4 sfgl";
	/* Android 4.0's EGL lists an extension only if its driver does, and
	 * Gecko on Gonk calls eglCreateImageKHR for its layers' pictures
	 * whether or not it found it (TextureImageEGL::CreateBackingSurface: b2g
	 * ended at its first frame, calling a null pointer). Listed, it always
	 * fails (below), and Gecko then uploads with glTexImage2D */
	case EGL_EXTENSIONS: return "EGL_KHR_image EGL_KHR_image_base EGL_ANDROID_image_native_buffer";
	case EGL_CLIENT_APIS: return "OpenGL_ES";
	}
	g_err = EGL_BAD_PARAMETER;
	return NULL;
}

/* no images of Android's buffers: the GPU reads only its own twiddled copies,
 * and a copy made here would not see what Gecko draws into the buffer later */
EAPI(void *, eglCreateImageKHR, (EGLDisplay d, EGLContext c, EGLenum target, EGLClientBuffer b, const EGLint *al))
{
	(void)c; (void)target; (void)b; (void)al;
	if (dpy_ok(d))
		g_err = EGL_BAD_PARAMETER;
	return NULL;
}

EAPI(EGLBoolean, eglDestroyImageKHR, (EGLDisplay d, void *image))
{
	(void)image;
	return dpy_ok(d) ? fail(EGL_BAD_PARAMETER) : EGL_FALSE;
}

EAPI(EGLBoolean, eglGetConfigs, (EGLDisplay d, EGLConfig *c, EGLint size, EGLint *num))
{
	int i, n = 0;

	if (!dpy_ok(d))
		return EGL_FALSE;
	if (!num)
		return fail(EGL_BAD_PARAMETER);
	for (i = 0; i < NCFG; i++) {
		if (c && n < size)
			c[n] = CFG(i);
		if (!c || n < size)
			n++;
	}
	*num = n;
	return EGL_TRUE;
}

static int cfg_match(int i, const EGLint *al)
{
	for (; al && al[0] != EGL_NONE; al += 2) {
		EGLint a = al[0], v = al[1];

		if (v == EGL_DONT_CARE)
			continue;
		switch (a) {
		case EGL_RED_SIZE: case EGL_GREEN_SIZE: case EGL_BLUE_SIZE: case EGL_ALPHA_SIZE:
		case EGL_BUFFER_SIZE:
			if (v > cfg_attr(i, a))
				return 0;
			break;
		case EGL_DEPTH_SIZE: case EGL_STENCIL_SIZE: case EGL_SAMPLE_BUFFERS: case EGL_SAMPLES:
			if (v > 0)
				return 0;
			break;
		case EGL_SURFACE_TYPE: case EGL_RENDERABLE_TYPE: case EGL_CONFORMANT:
			if (v & ~cfg_attr(i, a))
				return 0;
			break;
		case EGL_CONFIG_ID: case EGL_NATIVE_VISUAL_ID:
			if (v != cfg_attr(i, a))
				return 0;
			break;
		}
	}
	return 1;
}

EAPI(EGLBoolean, eglChooseConfig, (EGLDisplay d, const EGLint *al, EGLConfig *c, EGLint size, EGLint *num))
{
	int i, n = 0;

	if (!dpy_ok(d))
		return EGL_FALSE;
	if (!num)
		return fail(EGL_BAD_PARAMETER);
	for (i = 0; i < NCFG; i++) {
		if (!cfg_match(i, al))
			continue;
		if (c && n < size)
			c[n] = CFG(i);
		if (!c || n < size)
			n++;
	}
	*num = n;
	return EGL_TRUE;
}

EAPI(EGLBoolean, eglGetConfigAttrib, (EGLDisplay d, EGLConfig c, EGLint a, EGLint *v))
{
	int i = cfg_index(c);

	if (!dpy_ok(d))
		return EGL_FALSE;
	if (i < 0)
		return fail(EGL_BAD_CONFIG);
	if (v)
		*v = cfg_attr(i, a);
	return EGL_TRUE;
}

EAPI(EGLSurface, eglCreateWindowSurface, (EGLDisplay d, EGLConfig c, EGLNativeWindowType w, const EGLint *al))
{
	struct ANativeWindow *win = w;
	struct sf_surface *s;
	int i = cfg_index(c), v;

	(void)al;
	if (!dpy_ok(d))
		return EGL_NO_SURFACE;
	if (i < 0) {
		g_err = EGL_BAD_CONFIG;
		return EGL_NO_SURFACE;
	}
	if (!win || win->common.magic != (int)WINDOW_MAGIC) {
		g_err = EGL_BAD_NATIVE_WINDOW;
		return EGL_NO_SURFACE;
	}
	s = calloc(1, sizeof(*s));
	if (!s) {
		g_err = EGL_BAD_ALLOC;
		return EGL_NO_SURFACE;
	}
	s->window = 1;
	s->cfg = i;
	s->win = win;
	win->common.incRef(&win->common);
	s->w = SF_SW;
	s->h = SF_SH;
	if (win->query && win->query(win, NATIVE_WINDOW_WIDTH, &v) == 0 && v > 0 && v <= SF_SW)
		s->w = v;
	if (win->query && win->query(win, NATIVE_WINDOW_HEIGHT, &v) == 0 && v > 0 && v <= SF_SH)
		s->h = v;
	sf_log("window surface %dx%d (the panel), config %d", s->w, s->h, i + 1);
	return s;
}

EAPI(EGLSurface, eglCreatePbufferSurface, (EGLDisplay d, EGLConfig c, const EGLint *al))
{
	struct sf_surface *s;
	int i = cfg_index(c);

	if (!dpy_ok(d))
		return EGL_NO_SURFACE;
	if (i < 0) {
		g_err = EGL_BAD_CONFIG;
		return EGL_NO_SURFACE;
	}
	s = calloc(1, sizeof(*s));
	if (!s) {
		g_err = EGL_BAD_ALLOC;
		return EGL_NO_SURFACE;
	}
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

EAPI(EGLSurface, eglCreatePixmapSurface, (EGLDisplay d, EGLConfig c, EGLNativePixmapType p, const EGLint *a)) { (void)d; (void)c; (void)p; (void)a; g_err = EGL_BAD_MATCH; return EGL_NO_SURFACE; }
EAPI(EGLSurface, eglCreatePbufferFromClientBuffer, (EGLDisplay d, EGLenum t, EGLClientBuffer b, EGLConfig c, const EGLint *a)) { (void)d; (void)t; (void)b; (void)c; (void)a; g_err = EGL_BAD_PARAMETER; return EGL_NO_SURFACE; }

EAPI(EGLBoolean, eglDestroySurface, (EGLDisplay d, EGLSurface sf))
{
	struct sf_surface *s = sf;

	if (!dpy_ok(d))
		return EGL_FALSE;
	if (!s)
		return fail(EGL_BAD_SURFACE);
	if (s == g_draw || s == g_read)
		return EGL_TRUE;	/* still current: kept (a small leak at most) */
	if (s->win)
		s->win->common.decRef(&s->win->common);
	free(s);
	return EGL_TRUE;
}

EAPI(EGLBoolean, eglQuerySurface, (EGLDisplay d, EGLSurface sf, EGLint a, EGLint *v))
{
	struct sf_surface *s = sf;

	if (!dpy_ok(d))
		return EGL_FALSE;
	if (!s || !v)
		return fail(EGL_BAD_SURFACE);
	switch (a) {
	case EGL_WIDTH: *v = s->w; break;
	case EGL_HEIGHT: *v = s->h; break;
	case EGL_CONFIG_ID: *v = s->cfg + 1; break;
	case EGL_RENDER_BUFFER: *v = EGL_BACK_BUFFER; break;
	case EGL_SWAP_BEHAVIOR: *v = EGL_BUFFER_DESTROYED; break;
	default: *v = 0;
	}
	return EGL_TRUE;
}

EAPI(EGLBoolean, eglSurfaceAttrib, (EGLDisplay d, EGLSurface s, EGLint a, EGLint v)) { (void)d; (void)s; (void)a; (void)v; return EGL_TRUE; }
EAPI(EGLBoolean, eglBindTexImage, (EGLDisplay d, EGLSurface s, EGLint b)) { (void)d; (void)s; (void)b; return fail(EGL_BAD_MATCH); }
EAPI(EGLBoolean, eglReleaseTexImage, (EGLDisplay d, EGLSurface s, EGLint b)) { (void)d; (void)s; (void)b; return fail(EGL_BAD_MATCH); }
EAPI(EGLBoolean, eglSwapInterval, (EGLDisplay d, EGLint i)) { (void)i; return d == DPY ? EGL_TRUE : fail(EGL_BAD_DISPLAY); }
EAPI(EGLBoolean, eglBindAPI, (EGLenum api)) { return api == EGL_OPENGL_ES_API ? EGL_TRUE : fail(EGL_BAD_PARAMETER); }
EAPI(EGLenum, eglQueryAPI, (void)) { return EGL_OPENGL_ES_API; }
EAPI(EGLBoolean, eglWaitClient, (void)) { return EGL_TRUE; }
EAPI(EGLBoolean, eglWaitGL, (void)) { return EGL_TRUE; }
EAPI(EGLBoolean, eglWaitNative, (EGLint e)) { (void)e; return EGL_TRUE; }
EAPI(EGLBoolean, eglCopyBuffers, (EGLDisplay d, EGLSurface s, EGLNativePixmapType p)) { (void)d; (void)s; (void)p; return fail(EGL_BAD_NATIVE_PIXMAP); }

EAPI(EGLContext, eglCreateContext, (EGLDisplay d, EGLConfig c, EGLContext share, const EGLint *al))
{
	struct sf_ctx *x;
	int version = 1;

	(void)share;		/* objects are shared by every context anyway */
	if (!dpy_ok(d))
		return EGL_NO_CONTEXT;
	if (cfg_index(c) < 0) {
		g_err = EGL_BAD_CONFIG;
		return EGL_NO_CONTEXT;
	}
	for (; al && al[0] != EGL_NONE; al += 2)
		if (al[0] == EGL_CONTEXT_CLIENT_VERSION)
			version = al[1];
	if (version != 2) {
		g_err = EGL_BAD_MATCH;
		return EGL_NO_CONTEXT;
	}
	x = malloc(sizeof(*x));
	if (!x) {
		g_err = EGL_BAD_ALLOC;
		return EGL_NO_CONTEXT;
	}
	sf_ctx_init(x);
	return x;
}

EAPI(EGLBoolean, eglDestroyContext, (EGLDisplay d, EGLContext c))
{
	if (!dpy_ok(d))
		return EGL_FALSE;
	if (!c)
		return fail(EGL_BAD_CONTEXT);
	if (c == g_ctx)
		return EGL_TRUE;	/* still current: kept */
	free(c);
	return EGL_TRUE;
}

EAPI(EGLBoolean, eglMakeCurrent, (EGLDisplay d, EGLSurface draw, EGLSurface read, EGLContext ctx))
{
	struct sf_ctx *c = ctx;
	struct sf_surface *s = draw;

	if (d != DPY)
		return fail(EGL_BAD_DISPLAY);
	pthread_mutex_lock(&sf_lock);
	g_ctx = c;
	g_draw = s;
	g_read = read;
	sf_set_current(c);
	if (c && s) {
		c->win_w = s->w;
		c->win_h = s->h;
		c->win_is_window = s->window;
		c->wl = NULL;
		if (!c->scene_target)
			sf_bind_surface(c, s->w, s->h, s->window);
	}
	pthread_mutex_unlock(&sf_lock);
	return EGL_TRUE;
}

EAPI(EGLBoolean, eglSwapBuffers, (EGLDisplay d, EGLSurface sf))
{
	struct sf_surface *s = sf;

	if (!dpy_ok(d))
		return EGL_FALSE;
	if (!s)
		return fail(EGL_BAD_SURFACE);
	if (s->window && g_ctx) {
		pthread_mutex_lock(&sf_lock);
		sf_swap();
		pthread_mutex_unlock(&sf_lock);
	}
	return EGL_TRUE;
}

EAPI(EGLContext, eglGetCurrentContext, (void)) { return g_ctx; }
EAPI(EGLDisplay, eglGetCurrentDisplay, (void)) { return g_ctx ? DPY : EGL_NO_DISPLAY; }
EAPI(EGLSurface, eglGetCurrentSurface, (EGLint which)) { return which == EGL_READ ? g_read : g_draw; }

EAPI(EGLBoolean, eglQueryContext, (EGLDisplay d, EGLContext c, EGLint a, EGLint *v))
{
	if (!dpy_ok(d))
		return EGL_FALSE;
	if (!c || !v)
		return fail(EGL_BAD_CONTEXT);
	switch (a) {
	case EGL_CONFIG_ID: *v = 1; break;
	case EGL_CONTEXT_CLIENT_TYPE: *v = EGL_OPENGL_ES_API; break;
	case EGL_CONTEXT_CLIENT_VERSION: *v = 2; break;
	case EGL_RENDER_BUFFER: *v = EGL_BACK_BUFFER; break;
	default: return fail(EGL_BAD_ATTRIBUTE);
	}
	return EGL_TRUE;
}

EAPI(EGLBoolean, eglReleaseThread, (void))
{
	pthread_mutex_lock(&sf_lock);
	g_ctx = NULL;
	g_draw = g_read = NULL;
	sf_set_current(NULL);
	pthread_mutex_unlock(&sf_lock);
	return EGL_TRUE;
}

EAPI(EGLint, eglGetError, (void))
{
	EGLint e = g_err;

	g_err = EGL_SUCCESS;
	return e;
}

EAPI(sf_proc, eglGetProcAddress, (const char *name))
{
	int i;

	if (!name)
		return NULL;
	for (i = 0; i < sf_nprocs; i++)
		if (!strcmp(sf_procs[i].name, name))
			return sf_procs[i].fn;
	return NULL;
}

#ifdef SF_ANDROID
/* Finding a crash (FXGL_SEGV set in b2g's environment, as an FX_DEBUG image
 * does): Android 4.0's debuggerd here gives up on b2g, so a crash's PC and
 * LR go to the log with the library each is in, then the crash goes on as
 * before. Bionic's ARM signal structures (the kernel's own) */
struct fx_sigaction {
	void (*action)(int, void *, void *);
	unsigned long mask;
	unsigned long flags;
	void (*restorer)(void);
};
int sigaction(int, const struct fx_sigaction *, struct fx_sigaction *);
#define FX_SA_SIGINFO 4u
#define FX_SA_RESETHAND 0x80000000u

static void fx_where(const char *what, uint32_t a)
{
	static char buf[256 << 10];	/* b2g's maps are long: about 1500 lines */
	char *p, *e;
	int fd = open("/proc/self/maps", O_RDONLY), n = 0, r;

	if (fd >= 0) {
		while (n < (int)sizeof(buf) - 1 && (r = (int)read(fd, buf + n, sizeof(buf) - 1 - n)) > 0)
			n += r;
		close(fd);
	}
	buf[n] = 0;
	/* "lo-hi perms offset dev inode path": the line holding a */
	for (p = buf; *p; p = e + 1) {
		uint32_t lo = 0, hi = 0, off = 0;
		char *q = p, *path;

		e = strchr(p, '\n');
		if (!e)
			break;
		*e = 0;
		while (*q && *q != '-') { lo = lo * 16 + (uint32_t)(*q <= '9' ? *q - '0' : (*q | 32) - 'a' + 10); q++; }
		if (*q) q++;
		while (*q && *q != ' ') { hi = hi * 16 + (uint32_t)(*q <= '9' ? *q - '0' : (*q | 32) - 'a' + 10); q++; }
		while (*q == ' ') q++;
		while (*q && *q != ' ') q++;	/* perms */
		while (*q == ' ') q++;
		while (*q && *q != ' ') { off = off * 16 + (uint32_t)(*q <= '9' ? *q - '0' : (*q | 32) - 'a' + 10); q++; }
		if (a >= lo && a < hi) {
			path = strchr(q, '/');
			sf_log("crash: %s %08x = %s + %08x", what, a, path ? path : "?", a - lo + off);
			return;
		}
	}
	sf_log("crash: %s %08x (no mapping)", what, a);
}

static void fx_crash(int sig, void *info, void *uc)
{
	const uint32_t *mc = (const uint32_t *)((const uint8_t *)uc + 20);	/* uc_mcontext */

	sf_log("crash: signal %d at %08x (thread %d)", sig, ((const uint32_t *)info)[3], gettid());
	fx_where("pc", mc[18]);
	fx_where("lr", mc[17]);
}

__attribute__((constructor)) static void fx_loaded(void)
{
	static const struct fx_sigaction sa = { fx_crash, 0, FX_SA_SIGINFO | FX_SA_RESETHAND, NULL };

	if (getenv("FXGL_SEGV")) {
		sigaction(11, &sa, NULL);
		sigaction(7, &sa, NULL);
		sigaction(4, &sa, NULL);
	}
}
#endif

/* sfgl's Wayland windows are for Sailfish's apps only: none here */
int sf_wl_init(void *display) { (void)display; return -1; }
struct sf_wlwin *sf_wl_window(void *egl_window) { (void)egl_window; return NULL; }
void sf_wl_window_free(struct sf_wlwin *w) { (void)w; }
void sf_wl_size(const struct sf_wlwin *w, int *width, int *height) { (void)w; *width = SF_SW; *height = SF_SH; }
int sf_wl_present(struct sf_wlwin *w, const void *src, int sstride, int width, int height)
{
	(void)w; (void)src; (void)sstride; (void)width; (void)height;
	return -1;
}
void sf_reexec_without(const char *why) { sf_log("%s", why); }
