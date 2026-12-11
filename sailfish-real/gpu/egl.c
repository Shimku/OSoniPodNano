// SPDX-License-Identifier: MIT
/*
 * sfgl's EGL, as Qt's eglfs platform plugin uses it: one display, one
 * configuration (RGBA8888, depth 24, stencil 8), a window surface that is
 * the panel (the GPU draws it at eglSwapBuffers), pbuffers that draw
 * nowhere (Qt's offscreen surfaces only make a context current), OpenGL
 * ES 2.0 contexts.
 *
 * Without a working GPU eglInitialize ends the process with
 * SF_EXIT_GPU_FAILED: sfreal's init then starts lipstick again without
 * sfgl (with Mesa, as before). The library's constructor takes
 * LD_LIBRARY_PATH (what put sfgl in front of Mesa) out of the environment,
 * so lipstick's children use Mesa.
 */
#include "sfgl.h"
#include <errno.h>

struct sf_surface {
	int type;		/* 1 window (the panel), 2 pbuffer, 3 an app's Wayland window */
	int w, h;
	struct sf_wlwin *wl;
};

#define DPY ((EGLDisplay)1)
static int g_cfg_tag;
#define CFG ((EGLConfig)&g_cfg_tag)
static int g_init;
static void *g_native;		/* a Wayland display (an app), or NULL (lipstick on the panel) */
static __thread EGLint t_err = EGL_SUCCESS;
static __thread struct sf_surface *t_draw, *t_read;
static __thread struct sf_ctx *t_ctx;

#define EAPI(ret, name, args) SF_EXPORT ret name args

__attribute__((constructor)) static void sfgl_loaded(void)
{
	unsetenv("LD_LIBRARY_PATH");
}

/* the same program again, from the start: without LD_LIBRARY_PATH (taken
 * out above) it gets Mesa, as without sfgl */
void sf_reexec_without(const char *why)
{
	static char buf[4096];
	char *argv[64];
	int fd = open("/proc/self/cmdline", O_RDONLY | O_CLOEXEC), n, i, k = 0;

	sf_log("%s: starting again without the GPU", why);
	if (fd < 0)
		return;
	n = (int)read(fd, buf, sizeof(buf) - 1);
	close(fd);
	if (n <= 0)
		return;
	buf[n] = 0;
	for (i = 0; i < n && k < 63; i += (int)strlen(buf + i) + 1)
		argv[k++] = buf + i;
	argv[k] = NULL;
	execv("/proc/self/exe", argv);
	sf_log("could not start again (%d)", errno);
}

static EGLBoolean fail(EGLint e)
{
	t_err = e;
	return EGL_FALSE;
}

static int dpy_ok(EGLDisplay d)
{
	if (d != DPY) {
		t_err = EGL_BAD_DISPLAY;
		return 0;
	}
	if (!g_init) {
		t_err = EGL_NOT_INITIALIZED;
		return 0;
	}
	return 1;
}

EAPI(EGLDisplay, eglGetDisplay, (EGLNativeDisplayType d))
{
	/* Qt's eglfs (lipstick) asks for the default display; its Wayland
	 * client (an app) hands its wl_display */
	if (d)
		g_native = d;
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
			sf_reexec_without("no GPU");
			_exit(SF_EXIT_GPU_FAILED);	/* lipstick's function in nano-sfreal.conf then */
		}
		if (g_native && sf_wl_init(g_native) != 0) {
			pthread_mutex_unlock(&sf_lock);
			sf_reexec_without("no Wayland for sfgl");
			_exit(SF_EXIT_GPU_FAILED);
		}
		g_init = 1;
		sf_scene_begin();
		sf_log("%s draws with the GPU (PowerVR MBX Lite)", g_native ? "an app" : "lipstick");
	}
	pthread_mutex_unlock(&sf_lock);
	if (major)
		*major = 1;
	if (minor)
		*minor = 4;
	t_err = EGL_SUCCESS;
	return EGL_TRUE;
}

EAPI(EGLBoolean, eglTerminate, (EGLDisplay d)) { return d == DPY ? EGL_TRUE : fail(EGL_BAD_DISPLAY); }

EAPI(const char *, eglQueryString, (EGLDisplay d, EGLint name))
{
	if (d != DPY && name != EGL_EXTENSIONS) {
		t_err = EGL_BAD_DISPLAY;
		return NULL;
	}
	switch (name) {
	case EGL_VENDOR: return "OSoniPodNano";
	case EGL_VERSION: return "1.4 sfgl";
	case EGL_EXTENSIONS: return "";
	case EGL_CLIENT_APIS: return "OpenGL_ES";
	}
	t_err = EGL_BAD_PARAMETER;
	return NULL;
}

static EGLint cfg_attr(EGLint a)
{
	switch (a) {
	case EGL_BUFFER_SIZE: return 32;
	case EGL_RED_SIZE: case EGL_GREEN_SIZE: case EGL_BLUE_SIZE: case EGL_ALPHA_SIZE: return 8;
	case EGL_DEPTH_SIZE: return 24;
	case EGL_STENCIL_SIZE: return 8;
	case EGL_CONFIG_ID: return 1;
	case EGL_SURFACE_TYPE: return EGL_WINDOW_BIT | EGL_PBUFFER_BIT;
	case EGL_RENDERABLE_TYPE: case EGL_CONFORMANT: return EGL_OPENGL_ES2_BIT;
	case EGL_COLOR_BUFFER_TYPE: return EGL_RGB_BUFFER;
	case EGL_CONFIG_CAVEAT: case EGL_TRANSPARENT_TYPE: return EGL_NONE;
	case EGL_MAX_PBUFFER_WIDTH: return SF_SW;
	case EGL_MAX_PBUFFER_HEIGHT: return SF_SH;
	case EGL_MAX_PBUFFER_PIXELS: return SF_SW * SF_SH;
	case EGL_MAX_SWAP_INTERVAL: return 1;
	}
	return 0;
}

EAPI(EGLBoolean, eglGetConfigs, (EGLDisplay d, EGLConfig *cfgs, EGLint size, EGLint *num))
{
	if (!dpy_ok(d))
		return EGL_FALSE;
	if (!num)
		return fail(EGL_BAD_PARAMETER);
	*num = 1;
	if (cfgs) {
		if (size < 1)
			*num = 0;
		else
			cfgs[0] = CFG;
	}
	return EGL_TRUE;
}

EAPI(EGLBoolean, eglChooseConfig, (EGLDisplay d, const EGLint *attrs, EGLConfig *cfgs, EGLint size, EGLint *num))
{
	int ok = 1;

	if (!dpy_ok(d))
		return EGL_FALSE;
	if (!num)
		return fail(EGL_BAD_PARAMETER);
	/* one configuration: it fits unless an attribute asks for more than it has */
	for (; attrs && attrs[0] != EGL_NONE; attrs += 2) {
		EGLint a = attrs[0], v = attrs[1];

		if (v == EGL_DONT_CARE)
			continue;
		switch (a) {
		case EGL_RED_SIZE: case EGL_GREEN_SIZE: case EGL_BLUE_SIZE: case EGL_ALPHA_SIZE:
		case EGL_DEPTH_SIZE: case EGL_STENCIL_SIZE: case EGL_BUFFER_SIZE:
			if (v > cfg_attr(a))
				ok = 0;
			break;
		case EGL_SURFACE_TYPE: case EGL_RENDERABLE_TYPE:
			if (v & ~cfg_attr(a))
				ok = 0;
			break;
		case EGL_SAMPLE_BUFFERS: case EGL_SAMPLES:
			if (v > 0)
				ok = 0;
			break;
		}
	}
	*num = ok ? 1 : 0;
	if (ok && cfgs && size > 0)
		cfgs[0] = CFG;
	return EGL_TRUE;
}

EAPI(EGLBoolean, eglGetConfigAttrib, (EGLDisplay d, EGLConfig c, EGLint a, EGLint *v))
{
	if (!dpy_ok(d))
		return EGL_FALSE;
	if (c != CFG)
		return fail(EGL_BAD_CONFIG);
	if (v)
		*v = cfg_attr(a);
	return EGL_TRUE;
}

EAPI(EGLSurface, eglCreateWindowSurface, (EGLDisplay d, EGLConfig c, EGLNativeWindowType w, const EGLint *attrs))
{
	struct sf_surface *s;

	(void)w;
	(void)attrs;
	if (!dpy_ok(d))
		return EGL_NO_SURFACE;
	if (c != CFG) {
		t_err = EGL_BAD_CONFIG;
		return EGL_NO_SURFACE;
	}
	s = calloc(1, sizeof(*s));
	if (!s) {
		t_err = EGL_BAD_ALLOC;
		return EGL_NO_SURFACE;
	}
	if (g_native) {
		/* an app: w is its wl_egl_window */
		s->type = 3;
		s->wl = w ? sf_wl_window(w) : NULL;
		if (!s->wl) {
			free(s);
			t_err = EGL_BAD_NATIVE_WINDOW;
			return EGL_NO_SURFACE;
		}
		sf_wl_size(s->wl, &s->w, &s->h);
		return s;
	}
	s->type = 1;
	s->w = SF_SW;
	s->h = SF_SH;
	sf_log("window surface %dx%d (the panel)", s->w, s->h);
	return s;
}

EAPI(EGLSurface, eglCreatePbufferSurface, (EGLDisplay d, EGLConfig c, const EGLint *attrs))
{
	struct sf_surface *s;

	if (!dpy_ok(d))
		return EGL_NO_SURFACE;
	(void)c;
	s = calloc(1, sizeof(*s));
	if (!s) {
		t_err = EGL_BAD_ALLOC;
		return EGL_NO_SURFACE;
	}
	s->type = 2;
	s->w = s->h = 1;
	for (; attrs && attrs[0] != EGL_NONE; attrs += 2) {
		if (attrs[0] == EGL_WIDTH)
			s->w = attrs[1];
		else if (attrs[0] == EGL_HEIGHT)
			s->h = attrs[1];
	}
	return s;
}

EAPI(EGLSurface, eglCreatePixmapSurface, (EGLDisplay d, EGLConfig c, EGLNativePixmapType p, const EGLint *a)) { (void)d; (void)c; (void)p; (void)a; t_err = EGL_BAD_MATCH; return EGL_NO_SURFACE; }
EAPI(EGLSurface, eglCreatePbufferFromClientBuffer, (EGLDisplay d, EGLenum t, EGLClientBuffer b, EGLConfig c, const EGLint *a)) { (void)d; (void)t; (void)b; (void)c; (void)a; t_err = EGL_BAD_PARAMETER; return EGL_NO_SURFACE; }

EAPI(EGLBoolean, eglDestroySurface, (EGLDisplay d, EGLSurface s))
{
	if (!dpy_ok(d))
		return EGL_FALSE;
	if (!s)
		return fail(EGL_BAD_SURFACE);
	if (s == t_draw || s == t_read)
		return EGL_TRUE;	/* still current: kept (a small leak at most) */
	if (((struct sf_surface *)s)->wl)
		sf_wl_window_free(((struct sf_surface *)s)->wl);
	free(s);
	return EGL_TRUE;
}

EAPI(EGLBoolean, eglQuerySurface, (EGLDisplay d, EGLSurface s, EGLint a, EGLint *v))
{
	struct sf_surface *sf = s;

	if (!dpy_ok(d))
		return EGL_FALSE;
	if (!sf || !v)
		return fail(EGL_BAD_SURFACE);
	switch (a) {
	case EGL_WIDTH: *v = sf->w; break;
	case EGL_HEIGHT: *v = sf->h; break;
	case EGL_CONFIG_ID: *v = 1; break;
	case EGL_RENDER_BUFFER: *v = EGL_BACK_BUFFER; break;
	case EGL_SWAP_BEHAVIOR: *v = EGL_BUFFER_DESTROYED; break;
	default: *v = 0;
	}
	return EGL_TRUE;
}

EAPI(EGLBoolean, eglSurfaceAttrib, (EGLDisplay d, EGLSurface s, EGLint a, EGLint v)) { (void)d; (void)s; (void)a; (void)v; return EGL_TRUE; }
EAPI(EGLBoolean, eglBindTexImage, (EGLDisplay d, EGLSurface s, EGLint b)) { (void)d; (void)s; (void)b; return fail(EGL_BAD_MATCH); }
EAPI(EGLBoolean, eglReleaseTexImage, (EGLDisplay d, EGLSurface s, EGLint b)) { (void)d; (void)s; (void)b; return fail(EGL_BAD_MATCH); }
EAPI(EGLBoolean, eglSwapInterval, (EGLDisplay d, EGLint i)) { (void)d; (void)i; return EGL_TRUE; }
EAPI(EGLBoolean, eglBindAPI, (EGLenum api)) { return api == EGL_OPENGL_ES_API ? EGL_TRUE : fail(EGL_BAD_PARAMETER); }
EAPI(EGLenum, eglQueryAPI, (void)) { return EGL_OPENGL_ES_API; }
EAPI(EGLBoolean, eglWaitClient, (void)) { return EGL_TRUE; }
EAPI(EGLBoolean, eglWaitGL, (void)) { return EGL_TRUE; }
EAPI(EGLBoolean, eglWaitNative, (EGLint e)) { (void)e; return EGL_TRUE; }
EAPI(EGLBoolean, eglCopyBuffers, (EGLDisplay d, EGLSurface s, EGLNativePixmapType p)) { (void)d; (void)s; (void)p; return fail(EGL_BAD_NATIVE_PIXMAP); }

EAPI(EGLContext, eglCreateContext, (EGLDisplay d, EGLConfig c, EGLContext share, const EGLint *attrs))
{
	struct sf_ctx *x;
	int version = 1;

	(void)share;		/* objects are shared by every context anyway */
	if (!dpy_ok(d))
		return EGL_NO_CONTEXT;
	if (c != CFG) {
		t_err = EGL_BAD_CONFIG;
		return EGL_NO_CONTEXT;
	}
	for (; attrs && attrs[0] != EGL_NONE; attrs += 2)
		if (attrs[0] == EGL_CONTEXT_CLIENT_VERSION)
			version = attrs[1];
	if (version != 2) {
		t_err = EGL_BAD_MATCH;
		return EGL_NO_CONTEXT;
	}
	x = malloc(sizeof(*x));
	if (!x) {
		t_err = EGL_BAD_ALLOC;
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
	if (c == t_ctx)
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
	t_ctx = c;
	t_draw = s;
	t_read = read;
	sf_set_current(c);
	if (c && s) {
		if (s->wl)
			sf_wl_size(s->wl, &s->w, &s->h);
		c->win_w = s->w;
		c->win_h = s->h;
		c->win_is_window = s->type == 1 || s->type == 3;
		c->wl = s->wl;
		if (!c->scene_target)
			sf_bind_surface(c, s->w, s->h, c->win_is_window);
	}
	pthread_mutex_unlock(&sf_lock);
	return EGL_TRUE;
}

EAPI(EGLBoolean, eglSwapBuffers, (EGLDisplay d, EGLSurface s))
{
	struct sf_surface *sf = s;

	if (!dpy_ok(d))
		return EGL_FALSE;
	if (!sf)
		return fail(EGL_BAD_SURFACE);
	if ((sf->type == 1 || sf->type == 3) && t_ctx) {
		pthread_mutex_lock(&sf_lock);
		sf_swap();
		/* the app's window may have a new size from now on */
		if (sf->wl) {
			sf_wl_size(sf->wl, &sf->w, &sf->h);
			t_ctx->win_w = sf->w;
			t_ctx->win_h = sf->h;
			if (!t_ctx->scene_target) {
				t_ctx->sw = sf->w;
				t_ctx->sh = sf->h;
			}
		}
		pthread_mutex_unlock(&sf_lock);
	}
	return EGL_TRUE;
}

EAPI(EGLContext, eglGetCurrentContext, (void)) { return t_ctx; }
EAPI(EGLDisplay, eglGetCurrentDisplay, (void)) { return t_ctx ? DPY : EGL_NO_DISPLAY; }
EAPI(EGLSurface, eglGetCurrentSurface, (EGLint which)) { return which == EGL_READ ? t_read : t_draw; }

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
	t_ctx = NULL;
	t_draw = t_read = NULL;
	sf_set_current(NULL);
	pthread_mutex_unlock(&sf_lock);
	return EGL_TRUE;
}

EAPI(EGLint, eglGetError, (void))
{
	EGLint e = t_err;

	t_err = EGL_SUCCESS;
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
