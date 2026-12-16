// SPDX-License-Identifier: MIT
/*
 * sfgl: EGL and OpenGL ES 2.0 for Sailfish's home screen (lipstick) on the
 * iPod nano's GPU, a PowerVR MBX Lite (OpenGL ES 1.1 class: fixed-function
 * texture combiners, no shaders), through /dev/mbx
 * (kernel/arch/arm/mach-nano7/mbx.c).
 *
 * The MBX cannot run shaders, so sfgl knows lipstick's: each shader Qt
 * compiles is recognised by its source (prog.c, from the shaders Sailfish
 * 1.1.6 compiles: shaders.txt), its vertex part runs on the CPU, and its
 * fragment part becomes one or more GPU draws with the right texture
 * combiner, blending and depth (draw.c). The same idea as iOSOniPodNano's
 * n31_gles2_mbx.c, which does it for iOS 4.3 to 10's QuartzCore.
 *
 * Draws go to the GPU in the tile accelerator's format (mbx.c, as android/
 * gpu/mbxs.c and initramfs/mbxtest.c; NanoEmu's nano7_mbxr.c documents
 * every field), in pixel coordinates, one scene per render target: the
 * panel (eglSwapBuffers) or a framebuffer object (a buffer object).
 */
#ifndef SFGL_H
#define SFGL_H

#ifdef SF_ANDROID
/* Firefox OS (firefoxos/gpu): built without the NDK, against the few
 * declarations of Android's C library it uses. Android 4.0's linker has no
 * thread-local storage: b2g draws from one thread, so plain globals */
#include "bionic.h"
#define SF_TLS
#ifndef SF_GECKO
#define SF_GECKO 1	/* Gecko's conventions (gl.c) */
#endif
#else
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include <math.h>
#include <pthread.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#define SF_TLS __thread
#endif

#define SF_EXPORT __attribute__((visibility("default")))

/* ---- GL and EGL types ---- */
typedef unsigned int GLenum;
typedef unsigned char GLboolean;
typedef unsigned int GLbitfield;
typedef signed char GLbyte;
typedef short GLshort;
typedef int GLint;
typedef int GLsizei;
typedef unsigned char GLubyte;
typedef unsigned short GLushort;
typedef unsigned int GLuint;
typedef float GLfloat;
typedef float GLclampf;
typedef int GLfixed;
typedef char GLchar;
typedef long GLintptr;
typedef long GLsizeiptr;
typedef void GLvoid;

typedef int EGLint;
typedef unsigned int EGLBoolean;
typedef unsigned int EGLenum;
typedef void *EGLDisplay;
typedef void *EGLConfig;
typedef void *EGLSurface;
typedef void *EGLContext;
typedef void *EGLClientBuffer;
typedef void *EGLNativeDisplayType;
typedef void *EGLNativeWindowType;
typedef void *EGLNativePixmapType;
typedef void (*sf_proc)(void);

/* ---- GL constants ---- */
#define GL_NO_ERROR 0
#define GL_INVALID_ENUM 0x0500
#define GL_INVALID_VALUE 0x0501
#define GL_INVALID_OPERATION 0x0502
#define GL_OUT_OF_MEMORY 0x0505
#define GL_INVALID_FRAMEBUFFER_OPERATION 0x0506
#define GL_FALSE 0
#define GL_TRUE 1
#define GL_POINTS 0x0000
#define GL_LINES 0x0001
#define GL_LINE_LOOP 0x0002
#define GL_LINE_STRIP 0x0003
#define GL_TRIANGLES 0x0004
#define GL_TRIANGLE_STRIP 0x0005
#define GL_TRIANGLE_FAN 0x0006
#define GL_DEPTH_BUFFER_BIT 0x00000100
#define GL_STENCIL_BUFFER_BIT 0x00000400
#define GL_COLOR_BUFFER_BIT 0x00004000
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
#define GL_SRC_ALPHA_SATURATE 0x0308
#define GL_NEVER 0x0200
#define GL_LESS 0x0201
#define GL_EQUAL 0x0202
#define GL_LEQUAL 0x0203
#define GL_GREATER 0x0204
#define GL_NOTEQUAL 0x0205
#define GL_GEQUAL 0x0206
#define GL_ALWAYS 0x0207
#define GL_CULL_FACE 0x0B44
#define GL_DEPTH_TEST 0x0B71
#define GL_STENCIL_TEST 0x0B90
#define GL_DITHER 0x0BD0
#define GL_BLEND 0x0BE2
#define GL_SCISSOR_TEST 0x0C11
#define GL_POLYGON_OFFSET_FILL 0x8037
#define GL_SAMPLE_ALPHA_TO_COVERAGE 0x809E
#define GL_SAMPLE_COVERAGE 0x80A0
#define GL_FRONT 0x0404
#define GL_BACK 0x0405
#define GL_FRONT_AND_BACK 0x0408
#define GL_CW 0x0900
#define GL_CCW 0x0901
#define GL_VIEWPORT 0x0BA2
#define GL_SCISSOR_BOX 0x0C10
#define GL_COLOR_CLEAR_VALUE 0x0C22
#define GL_COLOR_WRITEMASK 0x0C23
#define GL_DEPTH_WRITEMASK 0x0B72
#define GL_DEPTH_FUNC 0x0B74
#define GL_BLEND_SRC 0x0BE1
#define GL_BLEND_DST 0x0BE0
#define GL_UNPACK_ALIGNMENT 0x0CF5
#define GL_PACK_ALIGNMENT 0x0D05
#define GL_MAX_TEXTURE_SIZE 0x0D33
#define GL_MAX_VIEWPORT_DIMS 0x0D3A
#define GL_SUBPIXEL_BITS 0x0D50
#define GL_RED_BITS 0x0D52
#define GL_GREEN_BITS 0x0D53
#define GL_BLUE_BITS 0x0D54
#define GL_ALPHA_BITS 0x0D55
#define GL_DEPTH_BITS 0x0D56
#define GL_STENCIL_BITS 0x0D57
#define GL_TEXTURE_2D 0x0DE1
#define GL_DONT_CARE 0x1100
#define GL_FASTEST 0x1101
#define GL_NICEST 0x1102
#define GL_BYTE 0x1400
#define GL_UNSIGNED_BYTE 0x1401
#define GL_SHORT 0x1402
#define GL_UNSIGNED_SHORT 0x1403
#define GL_INT 0x1404
#define GL_UNSIGNED_INT 0x1405
#define GL_FLOAT 0x1406
#define GL_FIXED 0x140C
#define GL_DEPTH_COMPONENT 0x1902
#define GL_ALPHA 0x1906
#define GL_RGB 0x1907
#define GL_RGBA 0x1908
#define GL_LUMINANCE 0x1909
#define GL_LUMINANCE_ALPHA 0x190A
#define GL_BGRA_EXT 0x80E1
#define GL_UNSIGNED_SHORT_4_4_4_4 0x8033
#define GL_UNSIGNED_SHORT_5_5_5_1 0x8034
#define GL_UNSIGNED_SHORT_5_6_5 0x8363
#define GL_VENDOR 0x1F00
#define GL_RENDERER 0x1F01
#define GL_VERSION 0x1F02
#define GL_EXTENSIONS 0x1F03
#define GL_SHADING_LANGUAGE_VERSION 0x8B8C
#define GL_NEAREST 0x2600
#define GL_LINEAR 0x2601
#define GL_NEAREST_MIPMAP_NEAREST 0x2700
#define GL_LINEAR_MIPMAP_NEAREST 0x2701
#define GL_NEAREST_MIPMAP_LINEAR 0x2702
#define GL_LINEAR_MIPMAP_LINEAR 0x2703
#define GL_TEXTURE_MAG_FILTER 0x2800
#define GL_TEXTURE_MIN_FILTER 0x2801
#define GL_TEXTURE_WRAP_S 0x2802
#define GL_TEXTURE_WRAP_T 0x2803
#define GL_REPEAT 0x2901
#define GL_CLAMP_TO_EDGE 0x812F
#define GL_MIRRORED_REPEAT 0x8370
#define GL_TEXTURE0 0x84C0
#define GL_ACTIVE_TEXTURE 0x84E0
#define GL_MAX_TEXTURE_IMAGE_UNITS 0x8872
#define GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS 0x8B4D
#define GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS 0x8B4C
#define GL_MAX_VERTEX_ATTRIBS 0x8869
#define GL_MAX_VERTEX_UNIFORM_VECTORS 0x8DFB
#define GL_MAX_VARYING_VECTORS 0x8DFC
#define GL_MAX_FRAGMENT_UNIFORM_VECTORS 0x8DFD
#define GL_MAX_RENDERBUFFER_SIZE 0x84E8
#define GL_TEXTURE_BINDING_2D 0x8069
#define GL_ARRAY_BUFFER 0x8892
#define GL_ELEMENT_ARRAY_BUFFER 0x8893
#define GL_ARRAY_BUFFER_BINDING 0x8894
#define GL_ELEMENT_ARRAY_BUFFER_BINDING 0x8895
#define GL_STREAM_DRAW 0x88E0
#define GL_STATIC_DRAW 0x88E4
#define GL_DYNAMIC_DRAW 0x88E8
#define GL_BUFFER_SIZE 0x8764
#define GL_BUFFER_USAGE 0x8765
#define GL_FRAGMENT_SHADER 0x8B30
#define GL_VERTEX_SHADER 0x8B31
#define GL_SHADER_TYPE 0x8B4F
#define GL_DELETE_STATUS 0x8B80
#define GL_COMPILE_STATUS 0x8B81
#define GL_LINK_STATUS 0x8B82
#define GL_VALIDATE_STATUS 0x8B83
#define GL_INFO_LOG_LENGTH 0x8B84
#define GL_ATTACHED_SHADERS 0x8B85
#define GL_ACTIVE_UNIFORMS 0x8B86
#define GL_ACTIVE_UNIFORM_MAX_LENGTH 0x8B87
#define GL_SHADER_SOURCE_LENGTH 0x8B88
#define GL_ACTIVE_ATTRIBUTES 0x8B89
#define GL_ACTIVE_ATTRIBUTE_MAX_LENGTH 0x8B8A
#define GL_CURRENT_PROGRAM 0x8B8D
#define GL_SHADER_COMPILER 0x8DFA
#define GL_NUM_SHADER_BINARY_FORMATS 0x8DF9
#define GL_NUM_COMPRESSED_TEXTURE_FORMATS 0x86A2
#define GL_VERTEX_ATTRIB_ARRAY_ENABLED 0x8622
#define GL_VERTEX_ATTRIB_ARRAY_SIZE 0x8623
#define GL_VERTEX_ATTRIB_ARRAY_STRIDE 0x8624
#define GL_VERTEX_ATTRIB_ARRAY_TYPE 0x8625
#define GL_CURRENT_VERTEX_ATTRIB 0x8626
#define GL_VERTEX_ATTRIB_ARRAY_NORMALIZED 0x886A
#define GL_VERTEX_ATTRIB_ARRAY_POINTER 0x8645
#define GL_VERTEX_ATTRIB_ARRAY_BUFFER_BINDING 0x889F
#define GL_FRAMEBUFFER 0x8D40
#define GL_RENDERBUFFER 0x8D41
#define GL_RGBA4 0x8056
#define GL_RGB5_A1 0x8057
#define GL_RGB565 0x8D62
#define GL_DEPTH_COMPONENT16 0x81A5
#define GL_STENCIL_INDEX8 0x8D48
#define GL_DEPTH24_STENCIL8_OES 0x88F0
#define GL_RENDERBUFFER_WIDTH 0x8D42
#define GL_RENDERBUFFER_HEIGHT 0x8D43
#define GL_RENDERBUFFER_INTERNAL_FORMAT 0x8D44
#define GL_COLOR_ATTACHMENT0 0x8CE0
#define GL_DEPTH_ATTACHMENT 0x8D00
#define GL_STENCIL_ATTACHMENT 0x8D20
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#define GL_FRAMEBUFFER_UNSUPPORTED 0x8CDD
#define GL_FRAMEBUFFER_BINDING 0x8CA6
#define GL_RENDERBUFFER_BINDING 0x8CA7
#define GL_IMPLEMENTATION_COLOR_READ_TYPE 0x8B9A
#define GL_IMPLEMENTATION_COLOR_READ_FORMAT 0x8B9B
#define GL_KEEP 0x1E00
#define GL_FLOAT_VEC2 0x8B50
#define GL_FLOAT_VEC3 0x8B51
#define GL_FLOAT_VEC4 0x8B52
#define GL_FLOAT_MAT2 0x8B5A
#define GL_FLOAT_MAT3 0x8B5B
#define GL_FLOAT_MAT4 0x8B5C
#define GL_SAMPLER_2D 0x8B5E
#define GL_BOOL 0x8B56

/* ---- EGL constants ---- */
#define EGL_FALSE 0
#define EGL_TRUE 1
#define EGL_DEFAULT_DISPLAY ((EGLNativeDisplayType)0)
#define EGL_NO_CONTEXT ((EGLContext)0)
#define EGL_NO_DISPLAY ((EGLDisplay)0)
#define EGL_NO_SURFACE ((EGLSurface)0)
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
#define EGL_RGB_BUFFER 0x308E
#define EGL_SLOW_CONFIG 0x3050
#define EGL_PBUFFER_BIT 0x0001
#define EGL_PIXMAP_BIT 0x0002
#define EGL_WINDOW_BIT 0x0004
#define EGL_OPENGL_ES_BIT 0x0001
#define EGL_OPENGL_ES2_BIT 0x0004
#define EGL_VENDOR 0x3053
#define EGL_VERSION 0x3054
#define EGL_EXTENSIONS 0x3055
#define EGL_CLIENT_APIS 0x308D
#define EGL_HEIGHT 0x3056
#define EGL_WIDTH 0x3057
#define EGL_LARGEST_PBUFFER 0x3058
#define EGL_DRAW 0x3059
#define EGL_READ 0x305A
#define EGL_RENDER_BUFFER 0x3086
#define EGL_BACK_BUFFER 0x3084
#define EGL_SWAP_BEHAVIOR 0x3093
#define EGL_BUFFER_DESTROYED 0x3095
#define EGL_OPENGL_ES_API 0x30A0
#define EGL_CONTEXT_CLIENT_VERSION 0x3098
#define EGL_CONTEXT_CLIENT_TYPE 0x3097

/* ---- the GPU (/dev/mbx, mbx.c) ---- */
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
#define SF_IOC(dir, nr, size) ((unsigned long)(((dir) << 30) | ((size) << 16) | ('M' << 8) | (nr)))
#define NANO7_MBX_INFO SF_IOC(2u, 0u, sizeof(struct nano7_mbx_info))
#define NANO7_MBX_BO_NEW SF_IOC(3u, 3u, sizeof(struct nano7_mbx_bo))
#define NANO7_MBX_BO_FREE SF_IOC(1u, 4u, sizeof(uint32_t))
#define NANO7_MBX_SCENE2 SF_IOC(1u, 5u, sizeof(struct nano7_mbx_scene2))
#define SCENE2_OWN 1u
#define SF_GIVE_UP 20u		/* as n7gl: failed frames, then software again */
#define SF_EXIT_GPU_FAILED 77	/* lipstick's exit code then (sfreal's init restarts it) */

/* the panel */
#define SF_SW 240
#define SF_SH 432

/* ---- GPU memory: textures and render targets ---- */
struct sf_gmem {
	uint32_t bo, va, bytes;
	void *map;
};
/* a texture as the GPU reads it: twiddled, power-of-two sides (1 << lw) x
 * (1 << lh), ARGB8888 (0x19) or RGB565 (0x05) */
struct sf_gtex {
	struct sf_gmem m;
	int lw, lh, fmt;
};

int sf_gpu_open(void);
int sf_gmem_alloc(struct sf_gmem *g, uint32_t bytes);
void sf_gmem_free(struct sf_gmem *g);
int sf_gtex_alloc(struct sf_gtex *t, int w, int h, int bpp);
void sf_gtex_free(struct sf_gtex *t);

/* source pixels for the twiddler: SF_PX_* */
enum { SF_PX_RGBA8, SF_PX_RGB8, SF_PX_A8, SF_PX_L8, SF_PX_LA8, SF_PX_RGB565, SF_PX_RGBA4444,
       SF_PX_RGBA5551, SF_PX_BGRA8, SF_PX_ARGB8_LE /* 0xAARRGGBB words */,
       SF_PX_AW8 /* one byte of coverage: white, premultiplied (a, a, a, a) */ };
int sf_px_bytes(int px);
uint32_t sf_px_argb(const uint8_t *row, int x, int px);	/* -> 0xAARRGGBB */
void sf_px_store(uint8_t *row, int x, int px, uint32_t argb);	/* 0xAARRGGBB -> px */
/* the whole w x h picture (rows of sbytes) into t, edges clamped */
void sf_twiddle(struct sf_gtex *t, const void *src, int w, int h, int sbytes, int px);
/* the same, and every texel past the picture is its nearest edge texel:
 * coordinates past 1.0 then read the edge, as GL_CLAMP_TO_EDGE does */
void sf_twiddle_all(struct sf_gtex *t, const void *src, int w, int h, int sbytes, int px);
/* a part of it: (x0, y0) w x h */
void sf_twiddle_sub(struct sf_gtex *t, const void *src, int x0, int y0, int w, int h, int sbytes, int px);

/* ---- the scene ---- */
/* one GPU draw's state */
struct sf_dstate {
	uint32_t isp;		/* blend factors, depth compare and write, textured */
	uint32_t atest;		/* draw block 1 (alpha test), 0xe0000000 = off */
	const struct sf_gtex *tex;	/* NULL: untextured */
	int clamp_s, clamp_t, linear;
	uint32_t combine;	/* texture layer word 2 */
	uint32_t cmask;		/* channels not written: 0x80 R, 0x40 G, 0x20 B, 0x100 A */
};
struct sf_vtx {
	float x, y, z;		/* pixels (y down), depth 0..1 */
	uint32_t abgr;		/* colour 0xAABBGGRR */
	float u, v;		/* texture coordinates of the GPU texture (0..1 of its power-of-two size) */
};
/* blend factor (GL) and depth function (GL) -> ISP word */
uint32_t sf_isp(int blend, GLenum sf, GLenum df, GLenum zfunc, int zwrite, int textured, int masked);
/* the combiner word: SF_COMB_* */
enum { SF_COMB_MODULATE, SF_COMB_REPLACE, SF_COMB_COLOR,
       SF_COMB_RGB_X_COLOR_A_COLOR, SF_COMB_COLORIZE };
uint32_t sf_combine(int kind);
void sf_scene_begin(void);
void sf_scene_save(void);	/* an FBO's scene while the window's waits */
void sf_scene_restore(void);
void sf_scene_tris(const struct sf_dstate *d, const struct sf_vtx *v, int ntri);
/* the current scene's positions times s from now on (1 at sf_scene_begin):
 * an FBO larger than the GPU's targets drawn smaller (gl.c, SF_GECKO) */
void sf_scene_scale(float s);
int sf_scene_words(void);
/* to the panel (target 0, the screen taken over) or a buffer object
 * (bo handle, stride in bytes, fmt 0xe ARGB8888 / 1 RGB565) */
int sf_scene_run(uint32_t target, uint32_t stride, uint32_t fmt, int w, int h);

void sf_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
/* SFGL_TRACE set: every draw of a frame kept, the last frame written to
 * appended to /tmp/sfgl-trace-PID-WxH.txt at each swap (512 KB at most) (draw.c; for finding drawing faults) */
int sf_trace_on(void);
void sf_trace(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void sf_trace_frame(int w, int h);	/* the window's size names the file */

/* Wayland windows (wl.c): an app's frames to lipstick */
struct sf_wlwin;
int sf_wl_init(void *display);
struct sf_wlwin *sf_wl_window(void *egl_window);
void sf_wl_window_free(struct sf_wlwin *w);
void sf_wl_size(const struct sf_wlwin *w, int *width, int *height);
int sf_wl_present(struct sf_wlwin *w, const void *src, int sstride, int width, int height);
/* the process again from the start, without sfgl (egl.c) */
void sf_reexec_without(const char *why);

/* ---- GL objects ---- */
struct sf_fbo;
struct sf_tex {
	GLuint name;
	int w, h;		/* level 0, as given */
	int px;			/* its pixels: SF_PX_* */
	uint8_t *cpu;		/* a CPU copy (alpha textures and small ones), rows of w * bytes */
	struct sf_gtex g;	/* the GPU copy */
	int g_dirty;		/* the CPU copy is newer */
	int min_lin, mag_lin, clamp_s, clamp_t;
	/* converted copies for the shaders the combiner cannot do directly
	 * (text as premultiplied white: the vertex colour times it, MODULATE):
	 * kind 1 distance field at thresholds key, 2 the coverage as is */
#define SF_NCONV 3
	struct sf_gtex conv[SF_NCONV];
	float conv_key[SF_NCONV][2];
	int conv_kind[SF_NCONV];
	unsigned conv_used[SF_NCONV];
	/* drawn into by a framebuffer object: the GPU copy is re-made from it */
	struct sf_fbo *fbo;
	int fbo_dirty;
	/* the picture's size in the GPU copy when it is not w x h (made from an
	 * FBO drawn smaller), else 0 */
	int gw, gh;
};
struct sf_rb {			/* renderbuffer: only its size matters */
	GLuint name;
	int w, h;
	GLenum fmt;
};
struct sf_fbo {
	GLuint name;
	GLuint color_tex, color_rb, depth_rb;
	struct sf_gmem target;	/* linear ARGB8888 the GPU draws into */
	int w, h;		/* the target's size */
	float scale;		/* the target to the texture's size: 1, or less (SF_GECKO) */
	int drawn;		/* drawn since its texture was last made */
	/* all it holds is this texture drawn 1:1 (Qt growing a glyph cache:
	 * the old one drawn in, then copied to the new one), 0 when not:
	 * the copy is then made from that texture's CPU copy (draw.c, gl.c) */
	GLuint blit_src;
};
struct sf_buf {
	GLuint name;
	uint8_t *data;
	GLsizeiptr size;
	GLenum usage;
};

/* ---- programs ---- */
#define SF_MAXU 24
#define SF_MAXA 8
struct sf_uniform {
	char name[40];
	GLenum type;		/* GL_FLOAT, GL_FLOAT_VEC2.., GL_FLOAT_MAT4, GL_SAMPLER_2D */
	int count;
	float v[16];
	int i;			/* sampler unit */
};
/* shaders and programs share their names (one table): is_prog tells them apart */
struct sf_shader {
	GLuint name;
	int is_prog;		/* 0 */
	GLenum type;
	char *src;
	int compiled;
	int deleted;
	int refs;
};
struct sf_prog {
	GLuint name;
	int is_prog;		/* 1 */
	GLuint vs, fs;
	int linked;
	int vkind, fkind;	/* prog.c */
	int nattr;
	char attr[SF_MAXA][40];
	int attr_loc[SF_MAXA];	/* the location each attribute reads */
	int nuni;
	struct sf_uniform u[SF_MAXU];
	/* indices into u[] / attr[] for the kind (prog.c), -1 = none */
	int u_matrix, u_opacity, u_color, u_zrange, u_scale, u_offset, u_pixel, u_tex[3];
	int u_amin, u_amax, u_hlc, u_hla, u_wpo, u_ratio, u_galpha, u_gsizeinv, u_ssizeinv, u_off2;
	int u_center, u_border, u_sigma, u_bright, u_dash, u_size;
	int u_slope, u_dir, u_cfac, u_cmin, u_cmax;	/* Silica's opacity ramp */
	int u_quad, u_layer, u_rto;	/* Gecko's layers: quad and layer transforms, render target offset */
	int a_pos, a_tc, a_color, a_order, a_offset;
	int deleted;
};

/* recognising a linked program's shaders (prog.c) */
void sf_prog_classify(struct sf_prog *p, const char *vs, const char *fs);
int sf_prog_parse(struct sf_prog *p, const char *vs, const char *fs);

/* vertex kinds and fragment kinds (prog.c) */
enum { SF_V_UNKNOWN, SF_V_VCOLOR, SF_V_TEX, SF_V_DFTEXT, SF_V_SMOOTH, SF_V_BLIT, SF_V_EFFECT,
       SF_V_GLASSHL, SF_V_TEXSO, SF_V_OFFRATIO, SF_V_GLOW, SF_V_RAMP, SF_V_GECKO };
enum { SF_F_UNKNOWN, SF_F_VCOLOR, SF_F_TEX, SF_F_TEX_OP, SF_F_TEX_RGB_OP, SF_F_DFTEXT,
       SF_F_COLORIZE, SF_F_GLASS2, SF_F_GLASS3, SF_F_GLOW, SF_F_UCOLOR, SF_F_TEXMASK,
       SF_F_GLASS2_1 /* SF_F_GLASS2 without the opacity: alpha 1 */, SF_F_RAMP };

/* a vertex after the vertex shader: clip coordinates and what the
 * fragment part needs (draw.c) */
struct sf_cvtx {
	float p[4];		/* clip x y z w */
	float c[4];		/* colour (premultiplied), 0..1 */
	float uv[2];		/* the main texture's coordinates */
};

/* ---- the context ---- */
#define SF_MAX_UNITS 4
struct sf_attrib {
	int enabled;
	int size;
	GLenum type;
	int normalized;
	int stride;
	const void *ptr;
	GLuint buf;
	float cur[4];		/* glVertexAttrib*: the value when the array is off */
};
struct sf_ctx {
	int api;
	/* state */
	GLuint prog;
	GLuint bound_tex[SF_MAX_UNITS];
	int active_unit;
	GLuint array_buf, elem_buf;
	GLuint fbo, rb;
	struct sf_attrib attr[SF_MAXA];
	int blend, depth_test, scissor_test, cull, stencil_test;
	GLenum bsrc, bdst, depth_func;
	int depth_mask;
	int cmask[4];
	float clear_color[4];
	int vp[4], sc[4];
	GLenum front_face, cull_face;
	int unpack_align;
	GLenum err;
	/* the surface it draws to */
	int sw, sh;		/* window size */
	int window;		/* draws to the panel */
	int frame_open;		/* something drawn since the last scene */
	uint32_t scene_target;	/* 0 = panel, else the fbo name */
	/* the EGL surface (eglMakeCurrent): size, and whether it is the panel */
	int win_w, win_h, win_is_window;
	int win_open;		/* the window's scene had draws when an FBO was bound */
	/* an app's Wayland window (else the panel): its frame goes to GPU
	 * memory, then to the compositor */
	struct sf_wlwin *wl;
	struct sf_gmem wl_target;
	int wl_w, wl_h;
};

struct sf_ctx *sf_cur(void);
void sf_set_current(struct sf_ctx *c);
void sf_bind_surface(struct sf_ctx *c, int w, int h, int window);
void sf_ctx_init(struct sf_ctx *c);
void sf_set_error(GLenum e);
/* the scene of the current target to the GPU (draw.c) */
void sf_flush_target(void);
void sf_swap(void);
/* draw.c: one glDraw* call */
void sf_draw(GLenum mode, int first, int count, int indexed, GLenum itype, const void *idx);
void sf_clear(GLbitfield mask);

/* gl.c lookups for draw.c */
struct sf_prog *sf_prog_get(GLuint name);
struct sf_tex *sf_tex_get(GLuint name);
struct sf_buf *sf_buf_get(GLuint name);
struct sf_fbo *sf_fbo_get(GLuint name);
/* a texture's GPU copy, made current (from the CPU copy or its FBO) */
const struct sf_gtex *sf_tex_gpu(struct sf_tex *t);
/* converted copies (draw.c asks, gl.c's tex keeps) */
const struct sf_gtex *sf_tex_dfield(struct sf_tex *t, float amin, float amax);
/* an alpha texture's coverage as premultiplied white (Qt's native text) */
const struct sf_gtex *sf_tex_white(struct sf_tex *t);

/* every function sfgl has, by name (procs.c, made by build.sh) */
struct sf_procname {
	const char *name;
	sf_proc fn;
};
extern const struct sf_procname sf_procs[];
extern const int sf_nprocs;

extern pthread_mutex_t sf_lock;
extern int sf_gpu_failed;

#endif
