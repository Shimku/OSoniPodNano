// SPDX-License-Identifier: GPL-2.0-only
/*
 * mbxtest: the GPU (PowerVR MBX Lite, /dev/mbx) draws on the screen.
 *
 *   mbxtest        one frame: a dark blue clear and an orange triangle,
 *                  shown for 4 s, then the shell comes back
 *   mbxtest N      N frames, the triangle moving; prints frames a second
 *   mbxtest fps    the same with 60 frames (letters only: easy to type)
 *   mbxtest tex    one frame with a texture: an orange and white checker
 *                  board on a square (64 x 64 texels, 8 x 8 squares,
 *                  shown twice across), for 4 s
 *   mbxtest bo     the second interface (buffer objects, SCENE2): the same
 *                  checker as RGB565 in a buffer object, drawn into another
 *                  buffer object as an RGB565 target and read back (pixels
 *                  checked), then on the screen with the screen taken over
 *                  (fb565_lite paused) for 4 s; ends MBXTEST_BO_OK
 *
 * Each frame is three draws for the GPU's tile accelerator, in the
 * S5L8740's format: the iPod's own GL driver's first draw (copied from a
 * frame of it captured in NanoEmu: mbx-gltest-frame.txt), its full-screen
 * clear (one triangle (0,0) (480,0) (0,864) that covers the screen, in
 * pixels, vertex = x, y, z, colour 0xAABBGGRR) and a triangle of our own
 * drawn the same way. While it draws, the shell stops drawing (SIGUSR1 to
 * the pid in /tmp/term.pid, as for paint) and starts again after.
 *
 * The texture (tex): ARGB8888 texels in the GPU's twiddled order (Morton,
 * y in the low bit), copied into the driver's texture area; the draw's
 * texture layer 0 is three words: size and format (64 x 64 ARGB8888,
 * repeat), filter and address (nearest, address >> 7), and the texture
 * combine (GL_MODULATE: texel x vertex colour, white here). The format is
 * the iPod's own GL driver's, as NanoEmu's MBX model reads it
 * (nano7_mbxr.c: mbxr_tex_params, texture combine).
 */
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

struct nano7_mbx_info {
	uint32_t id, rev, emu, scenes_ok, scenes_fail, last_err;
	uint32_t tex_va, tex_bytes;
};
struct nano7_mbx_scene {
	uint32_t nwords, nsegs;
	uint64_t words, segs;
	uint32_t bg, flags;
};
#define NANO7_MBX_INFO	_IOR('M', 0, struct nano7_mbx_info)
#define NANO7_MBX_SCENE	_IOW('M', 1, struct nano7_mbx_scene)
struct nano7_mbx_tex {
	uint32_t offset, len;
	uint64_t data;
};
#define NANO7_MBX_TEX	_IOW('M', 2, struct nano7_mbx_tex)
struct nano7_mbx_bo {
	uint32_t size, handle, gpu_va, pad;
	uint64_t mmap_off;
};
#define NANO7_MBX_BO_NEW	_IOWR('M', 3, struct nano7_mbx_bo)
#define NANO7_MBX_BO_FREE	_IOW('M', 4, uint32_t)
struct nano7_mbx_scene2 {
	uint32_t nwords, nsegs;
	uint64_t words, segs;
	uint32_t bg, target, offset, stride, fmt, width, height, flags;
};
#define NANO7_MBX_SCENE2	_IOW('M', 5, struct nano7_mbx_scene2)

static uint32_t words[256], segs[8];
static uint32_t nw, ns;

static uint32_t f(float v)
{
	union { float f; uint32_t u; } x = { v };
	return x.u;
}

static void put(uint32_t w) { words[nw++] = w; }

/* a draw with the state of the iPod driver's clear, then three vertices */
static void tri(float x0, float y0, float x1, float y1, float x2, float y2, uint32_t abgr, uint32_t prim)
{
	uint32_t start = nw;

	put(0x10000073u);	/* draw: state blocks 0, 1, 4, 5, 6 */
	put(0x22200e00u);	/* ISP/TSP word, as the clear */
	put(0xe0000000u);
	put(0x2003801au);	/* tile region: 30 x 27 tiles */
	put(0x00000503u);	/* vertex: position (3 words), colour (1) */
	put(0x00000000u);
	put(prim);		/* triangle list */
	put(0xb00b0800u);	/* pass-through: pixel coordinates */
	put(f(x0)); put(f(y0)); put(f(1.0f)); put(abgr);
	put(f(x1)); put(f(y1)); put(f(1.0f)); put(abgr);
	put(f(x2)); put(f(y2)); put(f(1.0f)); put(abgr);
	segs[ns++] = nw - start;
}

/* a square with texture layer 0 (two triangles as a strip), white */
static uint32_t quad_layer0 = 0x03319600u;	/* 64 x 64 ARGB8888, repeat */
static void quad(float x0, float y0, float x1, float y1, float rep, uint32_t tex_va)
{
	uint32_t start = nw;

	put(0x10000077u);	/* draw: state blocks 0, 1, 2 (texture layer 0), 4, 5, 6 */
	put(0x22220e00u);	/* ISP/TSP word: the clear's, with bit 17 (textured) */
	put(0xe0000000u);
	put(quad_layer0);	/* layer 0: 64 x 64 (log2 - 3 in 27:24, 23:20), ARGB8888, repeat */
	put(0x12000000u | ((tex_va >> 7) & 0xffffffu));	/* nearest, address >> 7 */
	put(0x86084610u);	/* combine: GL_MODULATE */
	put(0x2003801au);	/* tile region */
	put(0x00002503u);	/* vertex: position (3), colour (1), texture coordinates (2) */
	put(0x00000000u);
	put(0x40000000u);	/* triangle strip */
	put(0xb00b0800u);	/* pass-through: pixel coordinates */
	put(f(x0)); put(f(y0)); put(f(1.0f)); put(0xffffffffu); put(f(0)); put(f(0));
	put(f(x1)); put(f(y0)); put(f(1.0f)); put(0xffffffffu); put(f(rep)); put(f(0));
	put(f(x0)); put(f(y1)); put(f(1.0f)); put(0xffffffffu); put(f(0)); put(f(rep));
	put(f(x1)); put(f(y1)); put(f(1.0f)); put(0xffffffffu); put(f(rep)); put(f(rep));
	segs[ns++] = nw - start;
}

/* 64 x 64 texels, 8 x 8 squares, orange (0xffff8c1a) and white, twiddled */
static uint32_t texels[64 * 64];

static void checker(void)
{
	unsigned x, y, b;

	for (y = 0; y < 64; y++)
		for (x = 0; x < 64; x++) {
			uint32_t i = 0;

			for (b = 0; b < 6; b++)
				i |= ((y >> b) & 1u) << (2 * b) | ((x >> b) & 1u) << (2 * b + 1);
			texels[i] = ((x / 8 + y / 8) & 1) ? 0xffffffffu : 0xffff8c1au;
		}
}

static void frame(float t)
{
	static const uint32_t first[] = {	/* the iPod driver's first draw, as captured */
		0x10000073u, 0x22200e00u, 0xe0000000u, 0x2003801au, 0x00000503u, 0x00000000u,
		0x70020000u, 0xb00b0800u,
		0xc0000000u, 0, 0, 0, 0xc0000000u, 0x3f800000u, 0, 0, 0xbf800000u, 0, 0, 0,
	};
	float dx = 60.0f * t;

	nw = ns = 0;
	memcpy(words, first, sizeof(first));
	nw = sizeof(first) / 4;
	segs[ns++] = nw;
	tri(0, 0, 480, 0, 0, 864, 0xff40140cu, 0x70000000u);	/* dark blue clear */
	tri(120 + dx, 70, 210 + dx, 360, 30 + dx, 360, 0xff1a8cffu, 0x70000000u);	/* orange */
}

/* a line on the screen and in the kernel log (the tests read that) */
static void say(const char *fmt, ...)
{
	char b[200];
	va_list ap;
	int fd;

	va_start(ap, fmt);
	vsnprintf(b, sizeof(b), fmt, ap);
	va_end(ap);
	fputs(b, stdout);
	fflush(stdout);
	fd = open("/dev/kmsg", O_WRONLY);
	if (fd >= 0) {
		if (write(fd, b, strlen(b)) < 0)
			b[0] = 0;
		close(fd);
	}
}

/* mbxtest bo: the second interface */
static int bo_test(int fd, pid_t term)
{
	struct nano7_mbx_bo tb = { 64 * 64 * 2, 0, 0, 0, 0 }, rb = { 240 * 432 * 2, 0, 0, 0, 0 };
	struct nano7_mbx_scene2 sc;
	uint16_t *tex, *rt;
	unsigned x, y, b, bad = 0, i;
	static const struct { unsigned x, y; uint16_t want; } probe[] = {
		{ 45, 101, 0xfc63 }, { 55, 101, 0xffff }, { 55, 111, 0xfc63 }, { 195, 251, 0xfc63 },
		{ 20, 20, 0x08a8 }, { 230, 420, 0x08a8 },
	};

	if (ioctl(fd, NANO7_MBX_BO_NEW, &tb) || ioctl(fd, NANO7_MBX_BO_NEW, &rb)) {
		perror("mbxtest: buffer object");
		return 1;
	}
	tex = mmap(NULL, 64 * 64 * 2, PROT_READ | PROT_WRITE, MAP_SHARED, fd, (off_t)tb.mmap_off);
	rt = mmap(NULL, 240 * 432 * 2, PROT_READ | PROT_WRITE, MAP_SHARED, fd, (off_t)rb.mmap_off);
	if (tex == MAP_FAILED || rt == MAP_FAILED) {
		perror("mbxtest: mmap");
		return 1;
	}
	say("mbxtest: buffers %u at %08x, %u at %08x\n", tb.handle, tb.gpu_va, rb.handle, rb.gpu_va);
	for (y = 0; y < 64; y++)
		for (x = 0; x < 64; x++) {
			uint32_t k = 0;

			for (b = 0; b < 6; b++)
				k |= ((y >> b) & 1u) << (2 * b) | ((x >> b) & 1u) << (2 * b + 1);
			tex[k] = ((x / 8 + y / 8) & 1) ? 0xffffu : 0xfc63u;	/* white, orange */
		}
	memset(rt, 0x55, 240 * 432 * 2);
	frame(0.0f);
	ns--;
	nw -= segs[ns];
	quad_layer0 = 0x03305600u;	/* 64 x 64 RGB565, repeat */
	quad(40, 96, 200, 256, 2.0f, tb.gpu_va);
	memset(&sc, 0, sizeof(sc));
	sc.nwords = nw;
	sc.nsegs = ns;
	sc.words = (uintptr_t)words;
	sc.segs = (uintptr_t)segs;
	sc.target = rb.handle;
	sc.stride = 240 * 2;
	sc.fmt = 1;
	sc.width = 240;
	sc.height = 432;
	if (ioctl(fd, NANO7_MBX_SCENE2, &sc)) {
		perror("mbxtest: scene2 into a buffer");
		return 1;
	}
	for (i = 0; i < sizeof(probe) / sizeof(probe[0]); i++) {
		uint16_t got = rt[probe[i].y * 240 + probe[i].x];

		say("mbxtest: pixel %u,%u = %04x (want %04x)%s\n", probe[i].x, probe[i].y, got,
		       probe[i].want, got == probe[i].want ? "" : " WRONG");
		bad += got != probe[i].want;
	}
	if (term > 0)
		kill(term, SIGUSR1);
	usleep(100000);
	sc.target = 0;
	sc.stride = sc.fmt = sc.width = sc.height = 0;
	sc.flags = 1;		/* take the screen over */
	if (ioctl(fd, NANO7_MBX_SCENE2, &sc)) {
		perror("mbxtest: scene2 on the screen");
		bad++;
	}
	sleep(4);
	if (ioctl(fd, NANO7_MBX_BO_FREE, &tb.handle) || ioctl(fd, NANO7_MBX_BO_FREE, &rb.handle)) {
		perror("mbxtest: free");
		bad++;
	}
	if (term > 0)
		kill(term, SIGUSR2);
	say(bad ? "MBXTEST_BO_FAIL\n" : "MBXTEST_BO_OK\n");
	return bad != 0;
}

static double now(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

static pid_t term_pid(void)
{
	FILE *p = fopen("/tmp/term.pid", "r");
	int pid = 0;

	if (p) {
		if (fscanf(p, "%d", &pid) != 1)
			pid = 0;
		fclose(p);
	}
	return pid;
}

int main(int argc, char **argv)
{
	int tex = argc > 1 && !strcmp(argv[1], "tex");
	int bo = argc > 1 && !strcmp(argv[1], "bo");
	int n = argc > 1 && !tex && strcmp(argv[1], "bo") ? (strcmp(argv[1], "fps") ? atoi(argv[1]) : 60) : 1, fd, i, bad = 0;
	struct nano7_mbx_info info;
	struct nano7_mbx_scene sc;
	pid_t term = term_pid();
	double t0, t1;

	if (n < 1)
		n = 1;
	fd = open("/dev/mbx", O_RDWR);
	if (fd < 0) {
		perror("mbxtest: /dev/mbx");
		return 1;
	}
	memset(&info, 0, sizeof(info));
	if (ioctl(fd, NANO7_MBX_INFO, &info) == 0)
		printf("mbxtest: GPU id %08x rev %08x%s\n", info.id, info.rev, info.emu ? " (NanoEmu)" : "");
	if (bo) {
		int r = bo_test(fd, term);

		close(fd);
		return r;
	}
	if (tex) {
		struct nano7_mbx_tex tx = { 0, sizeof(texels), (uintptr_t)texels };

		checker();
		if (!info.tex_va || ioctl(fd, NANO7_MBX_TEX, &tx) != 0) {
			perror("mbxtest: texture");
			close(fd);
			printf("MBXTEST_FAIL\n");
			return 1;
		}
		printf("mbxtest: texture at GPU address %08x\n", info.tex_va);
	}
	if (term > 0)
		kill(term, SIGUSR1);
	usleep(100000);
	t0 = now();
	for (i = 0; i < n; i++) {
		frame(n > 1 ? (float)(i % 60) / 60.0f * 2.0f - 1.0f : 0.0f);
		if (tex) {	/* the square instead of the triangle */
			ns--;
			nw -= segs[ns];
			quad(40, 96, 200, 256, 2.0f, info.tex_va);
		}
		memset(&sc, 0, sizeof(sc));
		sc.nwords = nw;
		sc.nsegs = ns;
		sc.words = (uintptr_t)words;
		sc.segs = (uintptr_t)segs;
		if (ioctl(fd, NANO7_MBX_SCENE, &sc) != 0) {
			perror("mbxtest: scene");
			bad++;
			break;
		}
	}
	t1 = now();
	if (!bad)
		printf("mbxtest: %d frame%s drawn by the GPU in %.3f s (%.1f a second)\n",
		       n, n == 1 ? "" : "s", t1 - t0, n / (t1 - t0));
	if (ioctl(fd, NANO7_MBX_INFO, &info) == 0)
		printf("mbxtest: scenes ok %u, failed %u\n", info.scenes_ok, info.scenes_fail);
	sleep(n == 1 ? 4 : 2);
	if (term > 0)
		kill(term, SIGUSR2);
	close(fd);
	printf(bad ? "MBXTEST_FAIL\n" : "MBXTEST_OK\n");
	return bad;
}
