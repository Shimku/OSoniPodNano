/* SPDX-License-Identifier: MIT */
/*
 * n7gl: EGL and OpenGL ES 1.1 for Android's SurfaceFlinger on the iPod
 * nano 7G's GPU (PowerVR MBX Lite, /dev/mbx). See README.md.
 *
 * Built without the NDK: these are the few bionic (32-bit ARM, softfp)
 * declarations it uses, the Khronos values it needs, and Android's window
 * and buffer structures as they are from 4.0 to 4.4 (system/window.h,
 * hardware/gralloc.h, hardware/hardware.h).
 */
#ifndef N7GL_H
#define N7GL_H

typedef unsigned int size_t;
typedef int ssize_t;
typedef long off_t;
typedef unsigned char uint8_t;
typedef unsigned short uint16_t;
typedef unsigned int uint32_t;
typedef int int32_t;
typedef short int16_t;
typedef signed char int8_t;
typedef unsigned long long uint64_t;
typedef int intptr_t;
typedef unsigned int uintptr_t;
#define NULL ((void *)0)
#define N7_UNUSED __attribute__((unused))

/* ---- bionic ---- */
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);
void *memcpy(void *, const void *, size_t);
void *memset(void *, int, size_t);
int memcmp(const void *, const void *, size_t);
size_t strlen(const char *);
int strcmp(const char *, const char *);
int strncmp(const char *, const char *, size_t);
int snprintf(char *, size_t, const char *, ...);
int open(const char *, int, ...);
int close(int);
ssize_t read(int, void *, size_t);
ssize_t write(int, const void *, size_t);
int ioctl(int, int, ...);
void _exit(int) __attribute__((noreturn));
void *mmap(void *, size_t, int, int, int, off_t);
int munmap(void *, size_t);
void *dlopen(const char *, int);
void *dlsym(void *, const char *);
const char *dlerror(void);
typedef struct { volatile int value; } n7_mutex_t;
int pthread_mutex_lock(n7_mutex_t *);
int pthread_mutex_unlock(n7_mutex_t *);
int pthread_key_create(int *, void (*)(void *));
void *pthread_getspecific(int);
int pthread_setspecific(int, const void *);
struct n7_timeval { long sec, usec; };
int gettimeofday(struct n7_timeval *, void *);
int gettid(void);
int __android_log_print(int, const char *, const char *, ...);
#define O_RDONLY 0
#define O_WRONLY 1
#define O_RDWR 2
#define PROT_READ 1
#define PROT_WRITE 2
#define MAP_SHARED 1
#define MAP_FAILED ((void *)-1)
#define RTLD_NOW 0
#define LOG_INFO 4
#define LOG_WARN 5
#define LOG_ERROR 6

/* ---- Android: hardware.h, gralloc.h, window.h ---- */
typedef const struct native_handle *buffer_handle_t;
struct hw_module_t {
	uint32_t tag;
	uint16_t module_api_version, hal_api_version;
	const char *id, *name, *author;
	void *methods, *dso;
	uint32_t reserved[32 - 7];
};
int hw_get_module(const char *id, const struct hw_module_t **module);
struct gralloc_module_t {
	struct hw_module_t common;
	int (*registerBuffer)(const struct gralloc_module_t *, buffer_handle_t);
	int (*unregisterBuffer)(const struct gralloc_module_t *, buffer_handle_t);
	int (*lock)(const struct gralloc_module_t *, buffer_handle_t, int usage, int l, int t, int w, int h,
		    void **vaddr);
	int (*unlock)(const struct gralloc_module_t *, buffer_handle_t);
	int (*perform)(const struct gralloc_module_t *, int, ...);
	void *reserved_proc[7];
};
#define GRALLOC_USAGE_SW_READ_OFTEN 0x3
#define GRALLOC_USAGE_SW_WRITE_OFTEN 0x30

struct android_native_base_t {
	int magic, version;
	void *reserved[4];
	void (*incRef)(struct android_native_base_t *);
	void (*decRef)(struct android_native_base_t *);
};
#define N7_MAGIC(a, b, c, d) (((unsigned)(a) << 24) | ((unsigned)(b) << 16) | ((unsigned)(c) << 8) | (unsigned)(d))
#define ANDROID_NATIVE_WINDOW_MAGIC N7_MAGIC('_', 'w', 'n', 'd')
#define ANDROID_NATIVE_BUFFER_MAGIC N7_MAGIC('_', 'b', 'f', 'r')
struct ANativeWindowBuffer {
	struct android_native_base_t common;
	int width, height, stride, format, usage;
	void *reserved[2];
	buffer_handle_t handle;
	void *reserved_proc[8];
};
struct ANativeWindow {
	struct android_native_base_t common;
	const uint32_t flags;
	const int minSwapInterval, maxSwapInterval;
	const float xdpi, ydpi;
	intptr_t oem[4];
	int (*setSwapInterval)(struct ANativeWindow *, int);
	int (*dequeueBuffer_old)(struct ANativeWindow *, struct ANativeWindowBuffer **);
	int (*lockBuffer_old)(struct ANativeWindow *, struct ANativeWindowBuffer *);
	int (*queueBuffer_old)(struct ANativeWindow *, struct ANativeWindowBuffer *);
	int (*query)(const struct ANativeWindow *, int what, int *value);
	int (*perform)(struct ANativeWindow *, int operation, ...);
	int (*cancelBuffer_old)(struct ANativeWindow *, struct ANativeWindowBuffer *);
};
#define NATIVE_WINDOW_WIDTH 0
#define NATIVE_WINDOW_HEIGHT 1
#define NATIVE_WINDOW_FORMAT 2
/* pixel formats (graphics.h) */
#define HAL_PIXEL_FORMAT_RGBA_8888 1
#define HAL_PIXEL_FORMAT_RGBX_8888 2
#define HAL_PIXEL_FORMAT_RGB_888 3
#define HAL_PIXEL_FORMAT_RGB_565 4
#define HAL_PIXEL_FORMAT_BGRA_8888 5
#define HAL_PIXEL_FORMAT_RGBA_5551 6
#define HAL_PIXEL_FORMAT_RGBA_4444 7

/* ---- EGL 1.4 ---- */
typedef int EGLint;
typedef unsigned int EGLBoolean;
typedef unsigned int EGLenum;
typedef void *EGLDisplay, *EGLConfig, *EGLSurface, *EGLContext, *EGLClientBuffer, *EGLImageKHR, *EGLSyncKHR;
typedef void *EGLNativeDisplayType, *EGLNativeWindowType, *EGLNativePixmapType;
typedef uint64_t EGLTimeKHR;
#define EGL_FALSE 0
#define EGL_TRUE 1
#define EGL_NO_CONTEXT ((EGLContext)0)
#define EGL_NO_DISPLAY ((EGLDisplay)0)
#define EGL_NO_SURFACE ((EGLSurface)0)
#define EGL_NO_IMAGE_KHR ((EGLImageKHR)0)
#define EGL_NO_SYNC_KHR ((EGLSyncKHR)0)
#define EGL_DONT_CARE ((EGLint)-1)
#define EGL_SUCCESS 0x3000
#define EGL_NOT_INITIALIZED 0x3001
#define EGL_BAD_ACCESS 0x3002
#define EGL_BAD_ALLOC 0x3003
#define EGL_BAD_ATTRIBUTE 0x3004
#define EGL_BAD_CONFIG 0x3005
#define EGL_BAD_CONTEXT 0x3006
#define EGL_BAD_CURRENT_SURFACE 0x3007
#define EGL_BAD_DISPLAY 0x3008
#define EGL_BAD_MATCH 0x3009
#define EGL_BAD_NATIVE_PIXMAP 0x300A
#define EGL_BAD_NATIVE_WINDOW 0x300B
#define EGL_BAD_PARAMETER 0x300C
#define EGL_BAD_SURFACE 0x300D
#define EGL_BUFFER_SIZE 0x3020
#define EGL_ALPHA_SIZE 0x3021
#define EGL_BLUE_SIZE 0x3022
#define EGL_GREEN_SIZE 0x3023
#define EGL_RED_SIZE 0x3024
#define EGL_DEPTH_SIZE 0x3025
#define EGL_STENCIL_SIZE 0x3026
#define EGL_CONFIG_CAVEAT 0x3027
#define EGL_CONFIG_ID 0x3028
#define EGL_LEVEL 0x3029
#define EGL_MAX_PBUFFER_HEIGHT 0x302A
#define EGL_MAX_PBUFFER_PIXELS 0x302B
#define EGL_MAX_PBUFFER_WIDTH 0x302C
#define EGL_NATIVE_RENDERABLE 0x302D
#define EGL_NATIVE_VISUAL_ID 0x302E
#define EGL_NATIVE_VISUAL_TYPE 0x302F
#define EGL_SAMPLES 0x3031
#define EGL_SAMPLE_BUFFERS 0x3032
#define EGL_SURFACE_TYPE 0x3033
#define EGL_TRANSPARENT_TYPE 0x3034
#define EGL_TRANSPARENT_BLUE_VALUE 0x3035
#define EGL_TRANSPARENT_GREEN_VALUE 0x3036
#define EGL_TRANSPARENT_RED_VALUE 0x3037
#define EGL_NONE 0x3038
#define EGL_BIND_TO_TEXTURE_RGB 0x3039
#define EGL_BIND_TO_TEXTURE_RGBA 0x303A
#define EGL_MIN_SWAP_INTERVAL 0x303B
#define EGL_MAX_SWAP_INTERVAL 0x303C
#define EGL_LUMINANCE_SIZE 0x303D
#define EGL_ALPHA_MASK_SIZE 0x303E
#define EGL_COLOR_BUFFER_TYPE 0x303F
#define EGL_RENDERABLE_TYPE 0x3040
#define EGL_MATCH_NATIVE_PIXMAP 0x3041
#define EGL_CONFORMANT 0x3042
#define EGL_SLOW_CONFIG 0x3050
#define EGL_VENDOR 0x3053
#define EGL_VERSION 0x3054
#define EGL_EXTENSIONS 0x3055
#define EGL_HEIGHT 0x3056
#define EGL_WIDTH 0x3057
#define EGL_LARGEST_PBUFFER 0x3058
#define EGL_DRAW 0x3059
#define EGL_READ 0x305A
#define EGL_TEXTURE_FORMAT 0x3080
#define EGL_TEXTURE_TARGET 0x3081
#define EGL_MIPMAP_TEXTURE 0x3082
#define EGL_MIPMAP_LEVEL 0x3083
#define EGL_BACK_BUFFER 0x3084
#define EGL_RENDER_BUFFER 0x3086
#define EGL_NO_TEXTURE 0x305C
#define EGL_CLIENT_APIS 0x308D
#define EGL_RGB_BUFFER 0x308E
#define EGL_HORIZONTAL_RESOLUTION 0x3090
#define EGL_VERTICAL_RESOLUTION 0x3091
#define EGL_PIXEL_ASPECT_RATIO 0x3092
#define EGL_SWAP_BEHAVIOR 0x3093
#define EGL_BUFFER_PRESERVED 0x3094
#define EGL_BUFFER_DESTROYED 0x3095
#define EGL_CONTEXT_CLIENT_TYPE 0x3097
#define EGL_CONTEXT_CLIENT_VERSION 0x3098
#define EGL_MULTISAMPLE_RESOLVE 0x3099
#define EGL_OPENGL_ES_API 0x30A0
#define EGL_UNKNOWN ((EGLint)-1)
#define EGL_DISPLAY_SCALING 10000
#define EGL_PBUFFER_BIT 0x0001
#define EGL_WINDOW_BIT 0x0004
#define EGL_OPENGL_ES_BIT 0x0001
#define EGL_NATIVE_BUFFER_ANDROID 0x3140
#define EGL_RECORDABLE_ANDROID 0x3142
#define EGL_FRAMEBUFFER_TARGET_ANDROID 0x3147
#define EGL_IMAGE_PRESERVED_KHR 0x30D2

/* ---- OpenGL ES 1.1 ---- */
typedef unsigned int GLenum, GLbitfield, GLuint;
typedef int GLint, GLsizei, GLfixed, GLintptr, GLsizeiptr, GLclampx;
typedef unsigned char GLboolean, GLubyte;
typedef float GLfloat, GLclampf;
typedef short GLshort;
typedef void GLvoid;
typedef void *GLeglImageOES;
#define GL_NO_ERROR 0
#define GL_INVALID_ENUM 0x0500
#define GL_INVALID_VALUE 0x0501
#define GL_INVALID_OPERATION 0x0502
#define GL_STACK_OVERFLOW 0x0503
#define GL_STACK_UNDERFLOW 0x0504
#define GL_OUT_OF_MEMORY 0x0505
#define GL_POINTS 0
#define GL_LINES 1
#define GL_TRIANGLES 4
#define GL_TRIANGLE_STRIP 5
#define GL_TRIANGLE_FAN 6
#define GL_ZERO 0
#define GL_ONE 1
#define GL_SRC_COLOR 0x0300
#define GL_ONE_MINUS_SRC_COLOR 0x0301
#define GL_SRC_ALPHA 0x0302
#define GL_ONE_MINUS_SRC_ALPHA 0x0303
#define GL_DST_ALPHA 0x0304
#define GL_ONE_MINUS_DST_ALPHA 0x0305
#define GL_DST_COLOR 0x0306
#define GL_ONE_MINUS_DST_COLOR 0x0307
#define GL_TEXTURE_2D 0x0DE1
#define GL_TEXTURE0 0x84C0
#define GL_TEXTURE_EXTERNAL_OES 0x8D65
#define GL_BLEND 0x0BE2
#define GL_SCISSOR_TEST 0x0C11
#define GL_VERTEX_ARRAY 0x8074
#define GL_NORMAL_ARRAY 0x8075
#define GL_COLOR_ARRAY 0x8076
#define GL_TEXTURE_COORD_ARRAY 0x8078
#define GL_BYTE 0x1400
#define GL_UNSIGNED_BYTE 0x1401
#define GL_SHORT 0x1402
#define GL_UNSIGNED_SHORT 0x1403
#define GL_FLOAT 0x1406
#define GL_FIXED 0x140C
#define GL_MODELVIEW 0x1700
#define GL_PROJECTION 0x1701
#define GL_TEXTURE 0x1702
#define GL_ALPHA 0x1906
#define GL_RGB 0x1907
#define GL_RGBA 0x1908
#define GL_LUMINANCE 0x1909
#define GL_LUMINANCE_ALPHA 0x190A
#define GL_BGRA_EXT 0x80E1
#define GL_UNSIGNED_SHORT_4_4_4_4 0x8033
#define GL_UNSIGNED_SHORT_5_5_5_1 0x8034
#define GL_UNSIGNED_SHORT_5_6_5 0x8363
#define GL_TEXTURE_MAG_FILTER 0x2800
#define GL_TEXTURE_MIN_FILTER 0x2801
#define GL_TEXTURE_WRAP_S 0x2802
#define GL_TEXTURE_WRAP_T 0x2803
#define GL_NEAREST 0x2600
#define GL_LINEAR 0x2601
#define GL_LINEAR_MIPMAP_NEAREST 0x2701
#define GL_LINEAR_MIPMAP_LINEAR 0x2703
#define GL_CLAMP_TO_EDGE 0x812F
#define GL_TEXTURE_ENV 0x2300
#define GL_TEXTURE_ENV_MODE 0x2200
#define GL_TEXTURE_ENV_COLOR 0x2201
#define GL_MODULATE 0x2100
#define GL_REPLACE 0x1E01
#define GL_COLOR_BUFFER_BIT 0x4000
#define GL_VENDOR 0x1F00
#define GL_RENDERER 0x1F01
#define GL_VERSION 0x1F02
#define GL_EXTENSIONS 0x1F03
#define GL_MAX_TEXTURE_SIZE 0x0D33
#define GL_MAX_VIEWPORT_DIMS 0x0D3A
#define GL_MAX_TEXTURE_UNITS 0x84E2
#define GL_MAX_MODELVIEW_STACK_DEPTH 0x0D36
#define GL_MAX_PROJECTION_STACK_DEPTH 0x0D38
#define GL_MAX_TEXTURE_STACK_DEPTH 0x0D39
#define GL_MAX_LIGHTS 0x0D31
#define GL_MAX_CLIP_PLANES 0x0D32
#define GL_VIEWPORT 0x0BA2
#define GL_SCISSOR_BOX 0x0C10
#define GL_RED_BITS 0x0D52
#define GL_GREEN_BITS 0x0D53
#define GL_BLUE_BITS 0x0D54
#define GL_ALPHA_BITS 0x0D55
#define GL_DEPTH_BITS 0x0D56
#define GL_STENCIL_BITS 0x0D57
#define GL_SUBPIXEL_BITS 0x0D50
#define GL_MATRIX_MODE 0x0BA0
#define GL_TEXTURE_BINDING_2D 0x8069
#define GL_TEXTURE_BINDING_EXTERNAL_OES 0x8D67
#define GL_UNPACK_ALIGNMENT 0x0CF5
#define GL_PACK_ALIGNMENT 0x0D05
#define GL_IMPLEMENTATION_COLOR_READ_TYPE_OES 0x8B9A
#define GL_IMPLEMENTATION_COLOR_READ_FORMAT_OES 0x8B9B
#define GL_NUM_COMPRESSED_TEXTURE_FORMATS 0x86A2
#define GL_ALIASED_POINT_SIZE_RANGE 0x846D
#define GL_ALIASED_LINE_WIDTH_RANGE 0x846E
#define GL_FLAT 0x1D00
#define GL_SMOOTH 0x1D01

/* ---- the GPU (/dev/mbx, kernel/arch/arm/mach-nano7/mbx.c) ---- */
struct nano7_mbx_info {
	uint32_t id, rev, emu, scenes_ok, scenes_fail, last_err;
	uint32_t tex_va, tex_bytes;
};
struct nano7_mbx_bo {
	uint32_t size, handle, gpu_va, pad;
	uint64_t mmap_off;
};
struct nano7_mbx_scene2 {
	uint32_t nwords, nsegs;
	uint64_t words, segs;
	uint32_t bg, target, offset, stride, fmt, width, height, flags;
};
#define N7_IOC(dir, nr, size) ((int)(((dir) << 30) | ((size) << 16) | ('M' << 8) | (nr)))
#define NANO7_MBX_INFO N7_IOC(2, 0, sizeof(struct nano7_mbx_info))
#define NANO7_MBX_BO_NEW N7_IOC(3, 3, sizeof(struct nano7_mbx_bo))
#define NANO7_MBX_BO_FREE N7_IOC(1, 4, sizeof(uint32_t))
#define NANO7_MBX_SCENE2 N7_IOC(1, 5, sizeof(struct nano7_mbx_scene2))
#define MBX_FB565 0xffffffffu
/* frames the kernel says the GPU failed (since the iPod started) after which
 * SurfaceFlinger draws with software GL: n7gl ends SurfaceFlinger after this
 * many in a row (init starts it again), and a SurfaceFlinger that starts
 * when the kernel has counted this many uses software GL */
#define N7_GIVE_UP 20u

/* ---- n7gl's own ---- */
void n7_log(int prio, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
int n7_gpu_open(void);			/* 0 when the GPU answers (and has not failed N7_GIVE_UP frames) */
/* a texture in GPU memory (twiddled, power-of-two size) */
struct n7_gtex {
	uint32_t bo, va, bytes;
	void *map;
	int lw, lh;			/* log2 of the size */
	int fmt;			/* layer format: 0x19 ARGB8888, 0x05 RGB565 */
};
int n7_gtex_alloc(struct n7_gtex *t, int lw, int lh, int bpp);
void n7_gtex_free(struct n7_gtex *t);
extern uint32_t n7_gpu_bytes;	/* GPU memory this process holds */
int n7_bo_alloc(struct n7_gtex *t, uint32_t bytes);	/* plain GPU memory (a frame) */
int n7_gtex_alloc4444(struct n7_gtex *t, int lw, int lh);	/* 16-bit ARGB4444 (format 0x09) */
/* pixels (w x h, rows sbytes apart, a HAL format or 0x101 L8, 0x102 A8,
 * 0x103 LA88) -> twiddled texture */
void n7_twiddle(struct n7_gtex *t, const void *src, int w, int h, int sbytes, int hal_fmt);
void n7_twiddle_sub(struct n7_gtex *t, const void *src, int x0, int y0, int w, int h, int sbytes, int hal_fmt);
int n7_src_bpp(int hal_fmt);
uint32_t n7_px32(const uint8_t *row, int x, int hal_fmt);	/* one source pixel as 0xAARRGGBB */

/* the scene being built */
struct n7_vtx {
	float x, y;		/* pixels in the target, y down */
	uint32_t abgr;
	float u, v;		/* in the power-of-two texture, 0..1 */
};
struct n7_draw {
	uint32_t isp;		/* blend factors etc. (n7_isp) */
	const struct n7_gtex *tex;	/* NULL: untextured */
	int linear, clamp_s, clamp_t;
};
uint32_t n7_isp(int blend, int sfactor, int dfactor, int textured);
void n7_scene_reset(void);
void n7_scene_tris(const struct n7_draw *d, const struct n7_vtx *v, int ntri);
int n7_scene_run(uint32_t target, uint32_t offset, uint32_t stride, uint32_t fmt, int w, int h);
int n7_scene_run_big(uint32_t target, uint32_t stride, uint32_t fmt, int w, int h);	/* in strips when larger than 240 x 432 */
int n7_scene_draws(void);

/* gl.c, for egl.c */
struct n7_ctx;
struct n7_ctx *n7_ctx_new(void);
void n7_ctx_free(struct n7_ctx *);
void n7_ctx_bind(struct n7_ctx *, int w, int h, int first_time, int window);
void n7_frame_done(void);	/* eglSwapBuffers on a window: the scene to the screen */
void n7_image_ref(void *image, int ref);	/* EGLImage: the native buffer */
struct ANativeWindowBuffer *n7_image_buffer(void *image);
/* main.c: 1 SurfaceFlinger on the GPU, 2 an app on the GPU (app mode), 0 neither */
extern int n7_gpu_mode;
const struct gralloc_module_t *n7_gralloc(void);
/* gl.c, for egl.c: an app window's frame drawn into a BO (bo, stride in
 * bytes, kernel target format: 1 RGB565, 0xe ARGB8888) */
int n7_frame_to(uint32_t bo, uint32_t stride, uint32_t fmt, int w, int h);
int n7_upload_buffer(struct n7_gtex *t, struct ANativeWindowBuffer *b, int *w, int *h);

#endif
