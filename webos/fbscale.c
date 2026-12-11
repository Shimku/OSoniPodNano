// fbscale: shows webOS's 320 x 576 screen (the file ROOT/tmp/fbv that
// fbshim.so gives LunaSysMgr as its framebuffer) on the iPod's 240 x 432
// /dev/fb0, at 3/4 size: every 4 x 4 pixels become 3 x 3 (each new pixel
// the area average of the old ones it covers).
//   fbscale ROOT [BUFFERS]      (BUFFERS: as DisplayNumBuffers, default 2)
// It makes the file (BUFFERS screens and a page of header). Each frame
// Piranha finishes reaches the screen shown through fbshim (a pan, or the
// Pixi's data mover's copy, which fbshim does), and fbshim marks the bands
// of 4 rows it changed in the header and wakes fbscale (a futex on the
// frame count). fbscale then shows those bands at once, each between its
// first and last pixel that differs from what it showed (it keeps a copy),
// and sleeps until the next frame: no looking in between. (webos-4's
// fbscale compared the whole screen every 25 ms whenever webOS drew,
// 1.5 MB read each time, and the CPU and memory it took slowed webOS on
// the iPod.) As a safety net it still compares the whole screen, four
// times a second for 2 s after a frame and once a second after that; a
// band it finds there (something drawn without a frame) is shown once it
// holds still for 3 ms, and counted in the log line every 30 s.
#include <fcntl.h>
#include <linux/fb.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#define W	320
#define H	576
#define FRAME	(W * H * 4)
#define NG	(H / 4)

struct fbv_head {
	uint32_t magic, seq, yoffset, y0, y1, nb, w, h;
	uint32_t version, pans, copies, shown_copies, kb_copied;
	uint32_t pair[4], whole, fb_opens, led_waits;
	uint8_t dirty[NG];
};

static void status_clear(void);
static uint32_t *dst;
static unsigned dstride, dw, dh;	/* in pixels */

/* (a * wa + b * (4 - wa)) / 4, per byte of the pixel */
static inline uint32_t mix(uint32_t a, uint32_t b, unsigned wa)
{
	unsigned wb = 4 - wa;
	uint32_t rb = ((a & 0x00ff00ff) * wa + (b & 0x00ff00ff) * wb) >> 2;
	uint32_t g = ((a & 0x0000ff00) * wa + (b & 0x0000ff00) * wb) >> 2;

	return 0xff000000u | (rb & 0x00ff00ff) | (g & 0x0000ff00);
}

/* one source row of 320 to 240 */
static void across(const uint32_t *s, uint32_t *o)
{
	unsigned i;

	for (i = 0; i < W / 4; i++, s += 4, o += 3) {
		o[0] = mix(s[0], s[1], 3);
		o[1] = mix(s[1], s[2], 2);
		o[2] = mix(s[2], s[3], 1);
	}
}

/* source rows 4g .. 4g+3 of a screen to rows 3g .. 3g+2 of the iPod's */
static void group(const uint32_t *scr, unsigned g)
{
	static uint32_t r[4][W * 3 / 4];
	unsigned k, x;

	if (3 * g + 2 >= dh)
		return;
	for (k = 0; k < 4; k++)
		across(scr + (4 * g + k) * W, r[k]);
	for (x = 0; x < W * 3 / 4 && x < dw; x++) {
		dst[(3 * g) * dstride + x] = mix(r[0][x], r[1][x], 3);
		dst[(3 * g + 1) * dstride + x] = mix(r[1][x], r[2][x], 2);
		dst[(3 * g + 2) * dstride + x] = mix(r[2][x], r[3][x], 1);
	}
}

/* a band of 4 rows from pixel x0 to x1 (as 4-pixel steps) to the iPod's */
static void group_part(const uint32_t *scr, unsigned g, unsigned x0, unsigned x1)
{
	static uint32_t r[4][W * 3 / 4];
	unsigned k, x, o0 = x0 / 4 * 3, o1 = x1 / 4 * 3;

	if (3 * g + 2 >= dh)
		return;
	for (k = 0; k < 4; k++) {
		const uint32_t *s = scr + (4 * g + k) * W + x0;
		uint32_t *o = r[k] + o0;

		for (x = x0; x < x1; x += 4, s += 4, o += 3) {
			o[0] = mix(s[0], s[1], 3);
			o[1] = mix(s[1], s[2], 2);
			o[2] = mix(s[2], s[3], 1);
		}
	}
	for (x = o0; x < o1 && x < dw; x++) {
		dst[(3 * g) * dstride + x] = mix(r[0][x], r[1][x], 3);
		dst[(3 * g + 1) * dstride + x] = mix(r[1][x], r[2][x], 2);
		dst[(3 * g + 2) * dstride + x] = mix(r[2][x], r[3][x], 1);
	}
}

static uint32_t shadow[W * H];		/* what is shown (before scaling) */
static uint32_t hsum[NG];		/* a band's sum at the first look */
static uint16_t gx0[NG], gx1[NG];	/* its changed pixels, 4-aligned */
static uint8_t busy[NG];		/* looks it kept changing */

/* the first and last pixel of band g that differ from what is shown:
 * 0 when none */
static int band_diff(const uint32_t *scr, unsigned g, unsigned *x0, unsigned *x1)
{
	const uint32_t *a = scr + g * 4 * W, *b = shadow + g * 4 * W;
	unsigned k, lo = W, hi = 0;

	for (k = 0; k < 4; k++, a += W, b += W) {
		unsigned i = 0, j = W;

		while (i < W && a[i] == b[i])
			i++;
		if (i == W)
			continue;
		while (j > i && a[j - 1] == b[j - 1])
			j--;
		if (i < lo)
			lo = i;
		if (j > hi)
			hi = j;
	}
	if (hi == 0)
		return 0;
	*x0 = lo & ~3u;
	*x1 = (hi + 3) & ~3u;
	return 1;
}

static uint32_t band_sum(const uint32_t *scr, unsigned g, unsigned x0, unsigned x1)
{
	uint32_t h = 2166136261u;
	unsigned k, x;

	for (k = 0; k < 4; k++)
		for (x = x0; x < x1; x++)
			h = (h ^ scr[(g * 4 + k) * W + x]) * 16777619u;
	return h;
}

/* band g's pixels x0..x1 shown, and kept as shown */
static void band_show(const uint32_t *scr, unsigned g, unsigned x0, unsigned x1)
{
	unsigned k;

	status_clear();
	group_part(scr, g, x0, x1);
	for (k = 0; k < 4; k++)
		memcpy(shadow + (g * 4 + k) * W + x0, scr + (g * 4 + k) * W + x0, (x1 - x0) * 4);
	busy[g] = 0;
}

/* the status lines ("Starting webOS" from the webOS tile) cleared once
 * webOS draws (from the Linux tile there are none: nothing changes) */
static void status_clear(void)
{
	static int done;
	int fd;

	if (done)
		return;
	done = 1;
	fd = open("/sys/module/nano7_lcd/parameters/status", O_WRONLY);
	if (fd >= 0) {
		if (write(fd, "\n", 1) < 0)
			perror("fbscale: status");
		close(fd);
	}
}

static double now(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec + t.tv_nsec / 1e9;
}

/* sleep until the frame count is no longer seq, or ms pass */
static void wait_frame(volatile uint32_t *count, uint32_t seq, unsigned ms)
{
	struct timespec t = { ms / 1000, (long)(ms % 1000) * 1000000 };

	if (*count == seq)
		syscall(SYS_futex, count, 0 /* FUTEX_WAIT, shared */, seq, &t, 0, 0);
}

int main(int argc, char **argv)
{
	unsigned nb = argc > 2 ? atoi(argv[2]) : 2, g, seq, frames = 0, fbands = 0, nets = 0, nbands = 0, net_lo = NG, net_hi = 0;
	double t_frame = 0, t_net = 0;
	struct fb_var_screeninfo v;
	struct fb_fix_screeninfo f;
	char path[256];
	volatile struct fbv_head *head;
	uint8_t *fbv;
	double t_log = now();
	int fd, fb;

	if (argc < 2 || nb < 1 || nb > 4)
		return fprintf(stderr, "fbscale ROOT [BUFFERS]\n"), 2;
	snprintf(path, sizeof(path), "%s/tmp/fbv", argv[1]);
	fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0666);
	if (fd < 0 || ftruncate(fd, (off_t)nb * FRAME + 4096))
		return perror(path), 1;
	fbv = mmap(0, (size_t)nb * FRAME + 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	fb = open("/dev/fb0", O_RDWR);
	if (fbv == MAP_FAILED || fb < 0 || ioctl(fb, FBIOGET_VSCREENINFO, &v) || ioctl(fb, FBIOGET_FSCREENINFO, &f))
		return perror("fbscale: framebuffer"), 1;
	if (v.bits_per_pixel != 32)
		return fprintf(stderr, "fbscale: %u bits a pixel, not 32\n", v.bits_per_pixel), 1;
	dw = v.xres;
	dh = v.yres;
	dstride = f.line_length / 4;
	dst = mmap(0, f.line_length * v.yres, PROT_READ | PROT_WRITE, MAP_SHARED, fb, 0);
	if (dst == MAP_FAILED)
		return perror("fbscale: mmap /dev/fb0"), 1;
	head = (struct fbv_head *)(fbv + (size_t)nb * FRAME);
	/* a frame shown whole, at once: a little ahead of LunaSysMgr (which
	 * gives its own main thread nice -1), so a frame is not left half
	 * shown while webOS draws the next one */
	if (setpriority(PRIO_PROCESS, 0, -4))
		perror("fbscale: priority");
	printf("fbscale: %s: %u screens of %u x %u, shown on %u x %u at 3/4, at each frame\n", path, nb, W, H, dw, dh);
	fflush(stdout);
	for (g = 0; g < NG; g++)
		group(shadow, g);	/* black to start with */
	seq = head->seq;
	for (;;) {
		double t;
		const uint32_t *scr;
		unsigned x0, x1, nd = 0, n = 0;
		static uint8_t dirty[NG], list[NG];

		wait_frame(&head->seq, seq, now() - t_frame < 2.0 ? 250 : 1000);
		t = now();
		if (head->seq != seq) {
			/* a frame: its bands (the flags are cleared before the
			 * pixels are read; a band changed again meanwhile is
			 * flagged again and shown at the next wake) */
			seq = head->seq;
			frames++;
			for (g = 0; g < NG; g++)
				if (head->dirty[g]) {
					head->dirty[g] = 0;
					list[n++] = (uint8_t)g;
				}
			__sync_synchronize();
			scr = (const uint32_t *)(fbv + (size_t)(head->yoffset / H < nb ? head->yoffset / H : 0) * FRAME);
			for (g = 0; g < n; g++)
				if (band_diff(scr, list[g], &x0, &x1)) {
					band_show(scr, list[g], x0, x1);
					fbands++;
				}
			t_frame = t;
		}
		if (t - t_net >= (t - t_frame < 2.0 ? 0.25 : 1.0)) {
			/* the safety net: the whole screen, bands that hold still
			 * for 3 ms (or kept changing 5 looks) */
			t_net = t;
			scr = (const uint32_t *)(fbv + (size_t)(head->yoffset / H < nb ? head->yoffset / H : 0) * FRAME);
			for (g = 0; g < NG; g++) {
				dirty[g] = band_diff(scr, g, &x0, &x1);
				if (dirty[g]) {
					gx0[g] = (uint16_t)x0;
					gx1[g] = (uint16_t)x1;
					hsum[g] = band_sum(scr, g, x0, x1);
					nd++;
				}
			}
			if (nd) {
				usleep(3000);
				for (g = 0; g < NG; g++) {
					if (!dirty[g])
						continue;
					if (band_sum(scr, g, gx0[g], gx1[g]) == hsum[g] || ++busy[g] >= 5) {
						if (band_diff(scr, g, &x0, &x1))
							band_show(scr, g, x0, x1);
						nbands++;
						if (g < net_lo)
							net_lo = g;
						if (g > net_hi)
							net_hi = g;
					}
				}
				nets++;
			}
		}
		if (t - t_log > 30) {
			printf("fbscale: %u LED waits answered, %u opens of fb0, %u frames (%u pans, %u copies onto the screen, %u in all, %u whole, 0>1 %u 1>0 %u, %u MB copied), %u bands shown at frames; safety net: %u looks with changes, %u bands (rows %u-%u)\n",
			       head->led_waits, head->fb_opens, frames, head->pans, head->shown_copies, head->copies, head->whole, head->pair[1], head->pair[2],
			       head->kb_copied / 1024, fbands, nets, nbands, net_lo * 4, net_hi * 4 + 4);
			fflush(stdout);
			t_log = t;
		}
	}
}
