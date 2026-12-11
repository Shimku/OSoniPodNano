// SPDX-License-Identifier: MIT
/*
 * sfgl for Sailfish's apps: a Wayland client's window. The app's frame is
 * drawn by the GPU into GPU memory (draw.c, mbx.c), then copied into a
 * shared-memory buffer (wl_shm, as Mesa's software path hands lipstick its
 * frames) and attached to the app's surface. Two buffers; the next frame
 * waits for the compositor's frame callback of the one before (as Mesa's
 * eglSwapBuffers with swap interval 1).
 *
 * libwayland-client is the app's own (already loaded): its functions and
 * interfaces are looked up with dlsym, and the protocol requests built as
 * its headers of that time do (wl_proxy_create, then wl_proxy_marshal with
 * the request's number; Sailfish 1.1.6's libwayland has no
 * wl_proxy_marshal_constructor). Everything of sfgl's is on its own event
 * queue.
 */
#include "sfgl.h"
#include <dlfcn.h>
#include <errno.h>

/* ---- the parts of libwayland-client sfgl uses ---- */
struct wl_proxy;
struct wl_display;
struct wl_event_queue;
struct wl_interface {
	const char *name;
	int version;
	/* methods, events: not read here */
};
/* Mesa 9.2's (wayland-egl-priv.h): what wl_egl_window_create made */
struct wl_egl_window {
	struct wl_proxy *surface;
	int width, height, dx, dy, attached_width, attached_height;
	void *priv;
	void (*resize_callback)(struct wl_egl_window *, void *);
};

static struct {
	void *h;
	struct wl_proxy *(*proxy_create)(struct wl_proxy *, const struct wl_interface *);
	void (*proxy_marshal)(struct wl_proxy *, uint32_t, ...);
	int (*proxy_add_listener)(struct wl_proxy *, void (**)(void), void *);
	void (*proxy_set_queue)(struct wl_proxy *, struct wl_event_queue *);
	void (*proxy_destroy)(struct wl_proxy *);
	struct wl_event_queue *(*create_queue)(struct wl_display *);
	int (*dispatch_queue)(struct wl_display *, struct wl_event_queue *);
	int (*dispatch_queue_pending)(struct wl_display *, struct wl_event_queue *);
	int (*flush)(struct wl_display *);
	const struct wl_interface *registry_if, *shm_if, *shm_pool_if, *buffer_if, *callback_if;
} W;

/* request numbers (wayland.xml) */
#define DISPLAY_SYNC 0
#define DISPLAY_GET_REGISTRY 1
#define REGISTRY_BIND 0
#define SHM_CREATE_POOL 0
#define SHM_POOL_CREATE_BUFFER 0
#define SHM_POOL_DESTROY 1
#define BUFFER_DESTROY 0
#define SURFACE_ATTACH 1
#define SURFACE_DAMAGE 2
#define SURFACE_FRAME 3
#define SURFACE_COMMIT 6
#define SHM_FORMAT_ARGB8888 0

static struct wl_display *g_dpy;
static struct wl_event_queue *g_q;
static struct wl_proxy *g_shm;
static int g_ready = -1;		/* -1 not yet, 0 failed, 1 ready */

static int sym(void **p, const char *n)
{
	*p = dlsym(W.h, n);
	if (!*p)
		sf_log("libwayland-client has no %s", n);
	return *p ? 0 : -1;
}

/* registry: wl_shm */
static void reg_global(void *data, struct wl_proxy *reg, uint32_t name, const char *iface, uint32_t version)
{
	(void)data;
	(void)version;
	if (!strcmp(iface, "wl_shm") && !g_shm) {
		g_shm = W.proxy_create(reg, W.shm_if);
		if (g_shm)
			W.proxy_marshal(reg, REGISTRY_BIND, name, W.shm_if->name, 1u, g_shm);
	}
}

static void reg_remove(void *data, struct wl_proxy *reg, uint32_t name)
{
	(void)data;
	(void)reg;
	(void)name;
}

static void (*const reg_listener[])(void) = { (void (*)(void))reg_global, (void (*)(void))reg_remove };

static void sync_done(void *data, struct wl_proxy *cb, uint32_t t)
{
	(void)t;
	*(int *)data = 1;
	W.proxy_destroy(cb);
}

static void (*const sync_listener[])(void) = { (void (*)(void))sync_done };

/* a round trip on sfgl's queue */
static int roundtrip(void)
{
	struct wl_proxy *cb = W.proxy_create((struct wl_proxy *)g_dpy, W.callback_if);
	int done = 0, r = 0;

	if (!cb)
		return -1;
	W.proxy_set_queue(cb, g_q);
	W.proxy_add_listener(cb, (void (**)(void))sync_listener, &done);
	W.proxy_marshal((struct wl_proxy *)g_dpy, DISPLAY_SYNC, cb);
	while (!done && r >= 0)
		r = W.dispatch_queue(g_dpy, g_q);
	return done ? 0 : -1;
}

int sf_wl_init(void *display)
{
	struct wl_proxy *reg;

	if (g_ready >= 0)
		return g_ready ? 0 : -1;
	g_ready = 0;
	g_dpy = display;
	W.h = dlopen("libwayland-client.so.0", RTLD_NOW | RTLD_GLOBAL);
	if (!W.h) {
		sf_log("no libwayland-client: %s", dlerror());
		return -1;
	}
	if (sym((void **)&W.proxy_create, "wl_proxy_create") || sym((void **)&W.proxy_marshal, "wl_proxy_marshal") ||
	    sym((void **)&W.proxy_add_listener, "wl_proxy_add_listener") || sym((void **)&W.proxy_set_queue, "wl_proxy_set_queue") ||
	    sym((void **)&W.proxy_destroy, "wl_proxy_destroy") || sym((void **)&W.create_queue, "wl_display_create_queue") ||
	    sym((void **)&W.dispatch_queue, "wl_display_dispatch_queue") ||
	    sym((void **)&W.dispatch_queue_pending, "wl_display_dispatch_queue_pending") ||
	    sym((void **)&W.flush, "wl_display_flush") || sym((void **)&W.registry_if, "wl_registry_interface") ||
	    sym((void **)&W.shm_if, "wl_shm_interface") || sym((void **)&W.shm_pool_if, "wl_shm_pool_interface") ||
	    sym((void **)&W.buffer_if, "wl_buffer_interface") || sym((void **)&W.callback_if, "wl_callback_interface"))
		return -1;
	g_q = W.create_queue(g_dpy);
	if (!g_q)
		return -1;
	reg = W.proxy_create((struct wl_proxy *)g_dpy, W.registry_if);
	if (!reg)
		return -1;
	W.proxy_set_queue(reg, g_q);		/* before the request goes: no event can be missed */
	W.proxy_add_listener(reg, (void (**)(void))reg_listener, NULL);
	W.proxy_marshal((struct wl_proxy *)g_dpy, DISPLAY_GET_REGISTRY, reg);
	if (roundtrip() || !g_shm) {
		sf_log("no wl_shm from the compositor");
		return -1;
	}
	g_ready = 1;
	return 0;
}

/* ---- a window's buffers ---- */
struct sf_wlbuf {
	struct wl_proxy *buf;
	int busy;
};
struct sf_wlwin {
	struct wl_egl_window *ew;
	int w, h, stride;
	int fd;
	uint8_t *map;
	size_t size;
	struct sf_wlbuf b[2];
	struct wl_proxy *frame_cb;	/* the last frame's callback, until done */
	int next;
};

static void buf_release(void *data, struct wl_proxy *buf)
{
	(void)buf;
	((struct sf_wlbuf *)data)->busy = 0;
}

static void (*const buf_listener[])(void) = { (void (*)(void))buf_release };

static void frame_done(void *data, struct wl_proxy *cb, uint32_t t)
{
	struct sf_wlwin *w = data;

	(void)t;
	if (w->frame_cb == cb)
		w->frame_cb = NULL;
	W.proxy_destroy(cb);
}

static void (*const frame_listener[])(void) = { (void (*)(void))frame_done };

static void win_free_buffers(struct sf_wlwin *w)
{
	int k;

	for (k = 0; k < 2; k++) {
		if (w->b[k].buf) {
			W.proxy_marshal(w->b[k].buf, BUFFER_DESTROY);
			W.proxy_destroy(w->b[k].buf);
		}
		w->b[k].buf = NULL;
		w->b[k].busy = 0;
	}
	if (w->map)
		munmap(w->map, w->size);
	if (w->fd >= 0)
		close(w->fd);
	w->map = NULL;
	w->fd = -1;
}

/* two buffers of w x h ARGB in one shared-memory pool */
static int win_buffers(struct sf_wlwin *w, int width, int height)
{
	char path[128];
	const char *dir = getenv("XDG_RUNTIME_DIR");
	struct wl_proxy *pool;
	int k;

	win_free_buffers(w);
	w->w = width;
	w->h = height;
	w->stride = width * 4;
	w->size = (size_t)w->stride * (size_t)height * 2u;
	snprintf(path, sizeof(path), "%s/sfgl-XXXXXX", dir ? dir : "/tmp");
	w->fd = mkstemp(path);
	if (w->fd < 0)
		return -1;
	unlink(path);
	if (ftruncate(w->fd, (off_t)w->size) != 0)
		goto fail;
	w->map = mmap(NULL, w->size, PROT_READ | PROT_WRITE, MAP_SHARED, w->fd, 0);
	if (w->map == MAP_FAILED) {
		w->map = NULL;
		goto fail;
	}
	pool = W.proxy_create(g_shm, W.shm_pool_if);
	if (!pool)
		goto fail;
	W.proxy_set_queue(pool, g_q);
	W.proxy_marshal(g_shm, SHM_CREATE_POOL, pool, w->fd, (int32_t)w->size);
	for (k = 0; k < 2; k++) {
		w->b[k].buf = W.proxy_create(pool, W.buffer_if);
		if (!w->b[k].buf)
			break;
		W.proxy_set_queue(w->b[k].buf, g_q);
		W.proxy_add_listener(w->b[k].buf, (void (**)(void))buf_listener, &w->b[k]);
		W.proxy_marshal(pool, SHM_POOL_CREATE_BUFFER, w->b[k].buf, (int32_t)(k * w->stride * height),
				(int32_t)width, (int32_t)height, (int32_t)w->stride, (uint32_t)SHM_FORMAT_ARGB8888);
	}
	W.proxy_marshal(pool, SHM_POOL_DESTROY);
	W.proxy_destroy(pool);
	return w->b[0].buf && w->b[1].buf ? 0 : -1;
fail:
	win_free_buffers(w);
	return -1;
}

struct sf_wlwin *sf_wl_window(void *egl_window)
{
	struct sf_wlwin *w = calloc(1, sizeof(*w));

	if (!w)
		return NULL;
	w->ew = egl_window;
	w->fd = -1;
	return w;
}

void sf_wl_window_free(struct sf_wlwin *w)
{
	if (!w)
		return;
	if (w->frame_cb)
		W.proxy_destroy(w->frame_cb);
	win_free_buffers(w);
	free(w);
}

/* the size the app's window has now (wl_egl_window_resize) */
void sf_wl_size(const struct sf_wlwin *w, int *width, int *height)
{
	*width = w->ew->width > 0 ? w->ew->width : 1;
	*height = w->ew->height > 0 ? w->ew->height : 1;
}

/* the frame in src (rows of sstride bytes, ARGB8888 as the GPU wrote it)
 * to the compositor */
int sf_wl_present(struct sf_wlwin *w, const void *src, int sstride, int width, int height)
{
	struct sf_wlbuf *b;
	int y, k, r = 0;

	if (g_ready != 1)
		return -1;
	if (!w->map || w->w != width || w->h != height) {
		if (win_buffers(w, width, height))
			return -1;
	}
	/* the previous frame's callback first (the compositor's pace) */
	W.dispatch_queue_pending(g_dpy, g_q);
	while (w->frame_cb && r >= 0)
		r = W.dispatch_queue(g_dpy, g_q);
	/* a buffer the compositor is done with */
	for (;;) {
		for (k = 0; k < 2 && w->b[(w->next + k) & 1].busy; k++)
			;
		if (k < 2)
			break;
		if (W.dispatch_queue(g_dpy, g_q) < 0)
			return -1;
	}
	k = (w->next + k) & 1;
	b = &w->b[k];
	for (y = 0; y < height; y++)
		memcpy(w->map + (size_t)k * w->stride * height + (size_t)y * w->stride,
		       (const uint8_t *)src + (size_t)y * sstride, (size_t)width * 4);
	b->busy = 1;
	w->next = k ^ 1;
	W.proxy_marshal(w->ew->surface, SURFACE_ATTACH, b->buf, (int32_t)w->ew->dx, (int32_t)w->ew->dy);
	W.proxy_marshal(w->ew->surface, SURFACE_DAMAGE, 0, 0, (int32_t)width, (int32_t)height);
	w->frame_cb = W.proxy_create(w->ew->surface, W.callback_if);
	if (w->frame_cb) {
		W.proxy_set_queue(w->frame_cb, g_q);
		W.proxy_add_listener(w->frame_cb, (void (**)(void))frame_listener, w);
		W.proxy_marshal(w->ew->surface, SURFACE_FRAME, w->frame_cb);
	}
	W.proxy_marshal(w->ew->surface, SURFACE_COMMIT);
	W.flush(g_dpy);
	w->ew->attached_width = width;
	w->ew->attached_height = height;
	w->ew->dx = w->ew->dy = 0;
	return 0;
}
