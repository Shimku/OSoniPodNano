/* SPDX-License-Identifier: MIT */
/* Android's window as an EGL driver sees it (system/window.h, the same from
 * 4.0 to 4.4; as in android/gpu/n7gl.h): for egl.c and its host test */
#ifndef FX_ANDROID_WINDOW_H
#define FX_ANDROID_WINDOW_H
struct android_native_base_t {
	int magic, version;
	void *reserved[4];
	void (*incRef)(struct android_native_base_t *);
	void (*decRef)(struct android_native_base_t *);
};
struct ANativeWindow {
	struct android_native_base_t common;
	const uint32_t flags;
	const int minSwapInterval, maxSwapInterval;
	const float xdpi, ydpi;
	intptr_t oem[4];
	int (*setSwapInterval)(struct ANativeWindow *, int);
	int (*dequeueBuffer_old)(struct ANativeWindow *, void **);
	int (*lockBuffer_old)(struct ANativeWindow *, void *);
	int (*queueBuffer_old)(struct ANativeWindow *, void *);
	int (*query)(const struct ANativeWindow *, int what, int *value);
	int (*perform)(struct ANativeWindow *, int operation, ...);
	int (*cancelBuffer_old)(struct ANativeWindow *, void *);
};
#define WINDOW_MAGIC (((unsigned)'_' << 24) | ((unsigned)'w' << 16) | ((unsigned)'n' << 8) | (unsigned)'d')
#define NATIVE_WINDOW_WIDTH 0
#define NATIVE_WINDOW_HEIGHT 1
#define HAL_PIXEL_FORMAT_RGBA_8888 1
#define HAL_PIXEL_FORMAT_RGB_565 4

#endif
