// SPDX-License-Identifier: MIT
/*
 * n7gl's start: which of its jobs this process gets.
 *
 * Android's EGL loader opens this library in every process that draws with
 * GL, in place of Android's software GL (libagl), which stage 1 copied to
 * /system/lib/egl/n7agl.so. Each exported EGL and GL function is a stub
 * (forward.S, from names.txt: libagl's own list) that jumps through a
 * table. The table is filled at the first call:
 *  - in SurfaceFlinger, when /dev/mbx answers: n7gl's own functions (egl.c,
 *    gl.c) for what it has, a no-op for the rest (named in the log);
 *  - in an app on the list stage 1 writes (/system/etc/n7gl-apps.txt, from
 *    the iPod's Android/gpu-apps; Angry Birds when there is none), when
 *    /dev/mbx answers: the same, in app mode (its window's frames drawn by
 *    the GPU and handed to Android in the window's own buffers, egl.c);
 *  - anywhere else, or when the GPU does not answer: libagl's functions, so
 *    those processes draw exactly as before.
 */
#include "n7gl.h"

#define AGL "/system/lib/egl/n7agl.so"
extern void *n7_tab[];			/* forward.S's table */
extern const char *const n7_names[];	/* impl.c (generated) */
extern void *const n7_impls[];
extern const int n7_count;
extern void *const n7_miss[];		/* impl.c: one stub a name, n7_missing() */
static n7_mutex_t g_lock;
static volatile int g_ready;
int n7_gpu_mode;

int vsnprintf(char *, size_t, const char *, __builtin_va_list);

void n7_log(int prio, const char *fmt, ...)
{
	char msg[200], k[224];
	__builtin_va_list ap;
	int fd, n;

	__builtin_va_start(ap, fmt);
	vsnprintf(msg, sizeof(msg), fmt, ap);
	__builtin_va_end(ap);
	__android_log_print(prio, "n7gl", "%s", msg);
	/* and the kernel log (the iPod's USB log and the emulator's tests read it) */
	n = snprintf(k, sizeof(k), "<%d>n7gl: %s\n", prio >= LOG_WARN ? 4 : 6, msg);
	if (n <= 0)
		return;
	if (n >= (int)sizeof(k))
		n = (int)sizeof(k) - 1;
	fd = open("/dev/kmsg", O_WRONLY);
	if (fd >= 0) {
		if (write(fd, k, (size_t)n) < 0)
			n = 0;
		close(fd);
	}
}

static int n7_ignore(void)
{
	return 0;
}

/* A child of zygote chooses again. Android 4.4's zygote loads the GL
 * driver before it forks the apps (ZygoteInit.preloadOpenGL): it chose
 * libagl there (it is not on the list), and every app would have kept that
 * choice (NanoEmu, 9 Dec: Angry Birds never got app mode). After a fork the
 * table is emptied, so the child's first call resolves it again, by the
 * child's own name, which zygote has set by then. */
static char g_proc[96];		/* this process (its cmdline's first word) */

static void n7_child(void)
{
	int i;

	for (i = 0; i < n7_count; i++)
		n7_tab[i] = NULL;
	g_proc[0] = 0;
	n7_gpu_mode = 0;
	g_lock.value = 0;
	g_ready = 0;
}

/* pthread_atfork is looked up, not linked: 2.3's C library has none (n7gl
 * then did not load at all and 2.3 had no screen; NanoEmu, 9 Dec), and its
 * zygote does not load GL before forking anyway. Looked up at the first
 * call (n7_resolve), not in a constructor: 2.3's linker hangs on a dlopen
 * made while it loads a library (SurfaceFlinger never started) */
static void watch_forks(void)
{
	static int done;
	void *c;
	int (*af)(void (*)(void), void (*)(void), void (*)(void));

	if (done)
		return;
	done = 1;
	c = dlopen("libc.so", RTLD_NOW);
	af = c ? (int (*)(void (*)(void), void (*)(void), void (*)(void)))dlsym(c, "pthread_atfork") : NULL;
	if (af)
		af(NULL, NULL, n7_child);
}

/* in app mode a function n7gl does not have: named in the log, once */
int n7_missing(int i)
{
	static uint8_t said[256];

	if (i >= 0 && i < n7_count && i < 256 && !said[i]) {
		said[i] = 1;
		n7_log(LOG_INFO, "%s called: not in n7gl, ignored", n7_names[i]);
	}
	return 0;
}

static const char *proc_name(void)
{
	int fd, n;

	if (g_proc[0])
		return g_proc;
	fd = open("/proc/self/cmdline", O_RDONLY);
	if (fd < 0)
		return g_proc;
	n = (int)read(fd, g_proc, sizeof(g_proc) - 1);
	close(fd);
	g_proc[n > 0 ? n : 0] = 0;
	return g_proc;
}

static int is_surfaceflinger(void)
{
	return !strcmp(proc_name(), "/system/bin/surfaceflinger");
}

/* an app on stage 1's list: one package name a line ('#' lines left out) */
#define APPS "/system/etc/n7gl-apps.txt"
static int app_listed(void)
{
	char l[2048], *p, *e;
	const char *me = proc_name();
	int fd, n;

	if (!me[0] || me[0] == '/')
		return 0;
	fd = open(APPS, O_RDONLY);
	if (fd < 0)
		return 0;
	n = (int)read(fd, l, sizeof(l) - 1);
	close(fd);
	if (n <= 0)
		return 0;
	l[n] = 0;
	for (p = l; *p; p = e) {
		for (e = p; *e && *e != '\n'; e++)
			;
		if (*e)
			*e++ = 0;
		while (*p == ' ' || *p == '\t')
			p++;
		n = (int)strlen(p);
		while (n > 0 && (p[n - 1] == '\r' || p[n - 1] == ' ' || p[n - 1] == '\t'))
			p[--n] = 0;
		if (n > 0 && p[0] != '#' && !strcmp(p, me))
			return 1;
	}
	return 0;
}

void *n7_impl(const char *name)
{
	int i;

	for (i = 0; i < n7_count; i++)
		if (!strcmp(n7_names[i], name))
			return n7_impls[i];
	return NULL;
}

__attribute__((visibility("hidden"))) void n7_resolve(void)
{
	int i, missing = 0;
	void *agl = NULL;

	pthread_mutex_lock(&g_lock);
	if (g_ready) {
		pthread_mutex_unlock(&g_lock);
		return;
	}
	watch_forks();
	if (is_surfaceflinger()) {
		if (n7_gpu_open() == 0) {
			n7_gpu_mode = 1;
		} else {
			n7_log(LOG_WARN, "SurfaceFlinger draws with software GL");
		}
	} else if (app_listed()) {
		if (n7_gpu_open() == 0)
			n7_gpu_mode = 2;
		else
			n7_log(LOG_WARN, "%s draws with software GL (no GPU)", proc_name());
	}
	if (n7_gpu_mode) {
		char list[400];
		int k = 0;

		n7_scene_reset();
		list[0] = 0;
		for (i = 0; i < n7_count; i++) {
			n7_tab[i] = n7_impls[i];
			if (!n7_tab[i]) {
				/* SurfaceFlinger: what it calls is known; an app: named
				 * in the log when it calls one */
				n7_tab[i] = n7_gpu_mode == 2 ? n7_miss[i] : (void *)n7_ignore;
				missing++;
			}
		}
		for (i = 0; i < n7_count && k < (int)sizeof(list) - 40; i++)
			if (!n7_impls[i])
				k += snprintf(list + k, sizeof(list) - k, "%s ", n7_names[i]);
		n7_log(LOG_INFO, "%s draws with the GPU (%d functions, %d left out)",
		       n7_gpu_mode == 2 ? proc_name() : "SurfaceFlinger", n7_count - missing, missing);
		if (missing)
			n7_log(LOG_INFO, "left out: %s", list);
	} else {
		agl = dlopen(AGL, RTLD_NOW);
		if (!agl)
			n7_log(LOG_ERROR, "cannot open %s: %s", AGL, dlerror());
		for (i = 0; i < n7_count; i++) {
			n7_tab[i] = agl ? dlsym(agl, n7_names[i]) : NULL;
			if (!n7_tab[i])
				n7_tab[i] = (void *)n7_ignore;
		}
	}
	__sync_synchronize();
	g_ready = 1;
	pthread_mutex_unlock(&g_lock);
}

/* ---- a window's buffer into a texture ---- */
static const struct gralloc_module_t *g_gralloc;

const struct gralloc_module_t *n7_gralloc(void)
{
	if (!g_gralloc && hw_get_module("gralloc", (const struct hw_module_t **)&g_gralloc) != 0) {
		n7_log(LOG_ERROR, "no gralloc module");
		g_gralloc = NULL;
	}
	return g_gralloc;
}

int n7_upload_buffer(struct n7_gtex *t, struct ANativeWindowBuffer *b, int *w, int *h)
{
	void *p = NULL;
	int lw, lh, bpp, f = b->format, r;

	switch (f) {
	case HAL_PIXEL_FORMAT_RGBA_8888: case HAL_PIXEL_FORMAT_RGBX_8888: case HAL_PIXEL_FORMAT_BGRA_8888:
	case HAL_PIXEL_FORMAT_RGB_888: case HAL_PIXEL_FORMAT_RGB_565:
		break;
	default: {
		static int said;

		if (said++ < 4)
			n7_log(LOG_WARN, "window buffer format %d not drawn", f);
		return -1;
	}
	}
	if (b->width <= 0 || b->height <= 0 || b->width > 2048 || b->height > 2048)
		return -1;
	if (!g_gralloc && hw_get_module("gralloc", (const struct hw_module_t **)&g_gralloc) != 0) {
		n7_log(LOG_ERROR, "no gralloc module");
		g_gralloc = NULL;
		return -1;
	}
	for (lw = 3; (1 << lw) < b->width; lw++)
		;
	for (lh = 3; (1 << lh) < b->height; lh++)
		;
	/* opaque buffers (RGBX, RGB, RGB565) as RGB565 in GPU memory: half the
	 * memory and the copying, and nothing lost on the RGB565 screen */
	bpp = f == HAL_PIXEL_FORMAT_RGBA_8888 || f == HAL_PIXEL_FORMAT_BGRA_8888 ? 4 : 2;
	if (n7_gtex_alloc(t, lw, lh, bpp))
		return -1;
	r = g_gralloc->lock(g_gralloc, b->handle, GRALLOC_USAGE_SW_READ_OFTEN, 0, 0, b->width, b->height, &p);
	if (r || !p) {
		static int said;

		if (said++ < 4)
			n7_log(LOG_WARN, "gralloc lock failed (%d)", r);
		return -1;
	}
	n7_twiddle(t, p, b->width, b->height, b->stride * n7_src_bpp(f), f);
	g_gralloc->unlock(g_gralloc, b->handle);
	*w = b->width;
	*h = b->height;
	return 0;
}
