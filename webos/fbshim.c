// fbshim.so: webOS 1.4's LunaSysMgr (Piranha's PLinuxFb) draws to a
// 320 x 576 screen that is a file, /tmp/fbv, instead of the iPod's
// 240 x 432 /dev/fb0; fbscale (outside webOS) shows that file on the
// real screen at 3/4 size. webOS is laid out for 320 pixels across (the
// Pixi and Pre); at 240 its dock and apps ran off the right edge.
//
// LD_PRELOAD=/fbshim.so for LunaSysMgr only. Built without a C library
// (webOS has glibc 2.5, this toolchain has none for it): open, ioctl and
// close are taken over and done with system calls; only errno comes from
// webOS's libc (__errno_location).
//
// What PLinuxFb does with the framebuffer (libPiranha.so, Open and
// DisplayBuffer): FBIOGET_VSCREENINFO, FBIOGET_FSCREENINFO (number of
// buffers = smem_len / one screen), FBIOPUT_VSCREENINFO with yres_virtual
// = buffers * yres when ypanstep is set, mmap of smem_len, one
// FBIOPAN_DISPLAY (yoffset 0: the first screen is shown). Then per frame
// (NanoEmu, 9 Dec: no other ioctl on the framebuffer) Piranha draws into
// one screen and has the Pixi's data mover (/dev/msm_adm, ioctl
// 0x40044b01) copy it onto the other, so both hold the frame and only
// what changes is drawn next time. Here the data mover is /dev/null, so
// the copies never happened: the screen shown kept parts of frames from
// before (card trails, menus cut, a digit typed seen many seconds later)
// and missed every other frame (flicker). The copy is done here, and a
// copy onto the screen shown is the frame's end: fbscale is told.
//
// The file: NB screens of 320 x 576 x 4 bytes, then one page of header
// (struct fbv_head) that fbscale reads: a count that goes up on every
// frame (a pan, or a copy onto the screen shown), the buffer shown, and
// one flag per band of 4 rows that changed since fbscale last looked. The
// count is also a futex: fbscale sleeps on it and is woken at each frame,
// so it shows exactly the rows that changed, at once, and looks at nothing
// in between (webos-4's fbscale compared the whole screen every 25 ms).
#include <stdint.h>

#define W	320
#define H	576
#define FRAME	(W * H * 4)
#define FBV	"/tmp/fbv"
#define NG	(H / 4)		/* bands of 4 rows */

struct fbv_head {
	uint32_t magic;		/* 'NFBV' */
	uint32_t seq;		/* +1 per frame; a futex fbscale waits on */
	uint32_t yoffset;	/* first row of the buffer shown */
	uint32_t y0, y1;	/* rows changed by the last frame, y1 exclusive */
	uint32_t nb, w, h;
	uint32_t version;	/* 2: the counts and flags below */
	uint32_t pans, copies, shown_copies, kb_copied;
	uint32_t pair[4];	/* copies from buffer s to buffer d: [s * 2 + d] (first two) */
	uint32_t whole;		/* copies of a whole screen */
	uint32_t fb_opens;	/* opens of /dev/fb0 (Piranha's, and others') */
	uint32_t led_waits;	/* LED "engines done?" questions answered */
	uint8_t dirty[NG];	/* 1: the band changed (fbshim sets, fbscale clears) */
};

struct bitfield { uint32_t offset, length, msb_right; };
struct var_info {
	uint32_t xres, yres, xres_virtual, yres_virtual, xoffset, yoffset, bits_per_pixel, grayscale;
	struct bitfield red, green, blue, transp;
	uint32_t nonstd, activate, height, width, accel_flags, pixclock, left_margin, right_margin;
	uint32_t upper_margin, lower_margin, hsync_len, vsync_len, sync, vmode, rotate;
	uint32_t reserved[5];
};
struct fix_info {
	char id[16];
	uint32_t smem_start, smem_len, type, type_aux, visual;
	uint16_t xpanstep, ypanstep, ywrapstep;
	uint32_t line_length, mmio_start, mmio_len, accel;
	uint16_t capabilities, reserved[2];
};

extern int *__errno_location(void);

static long sys3(long n, long a, long b, long c)
{
	register long r0 __asm__("r0") = a;
	register long r1 __asm__("r1") = b;
	register long r2 __asm__("r2") = c;
	register long r7 __asm__("r7") = n;
	__asm__ volatile("svc #0" : "+r"(r0) : "r"(r1), "r"(r2), "r"(r7) : "memory");
	return r0;
}

static long sys6(long n, long a, long b, long c, long d, long e, long f)
{
	register long r0 __asm__("r0") = a;
	register long r1 __asm__("r1") = b;
	register long r2 __asm__("r2") = c;
	register long r3 __asm__("r3") = d;
	register long r4 __asm__("r4") = e;
	register long r5 __asm__("r5") = f;
	register long r7 __asm__("r7") = n;
	__asm__ volatile("svc #0" : "+r"(r0) : "r"(r1), "r"(r2), "r"(r3), "r"(r4), "r"(r5), "r"(r7) : "memory");
	return r0;
}

#define NR_open		5
#define NR_close	6
#define NR_ioctl	54
#define NR_futex	240
#define NR_fstat64	197
#define NR_mmap2	192

static long ret(long r)
{
	if (r < 0 && r > -4096) {
		*__errno_location() = (int)-r;
		return -1;
	}
	return r;
}

/* every open of /dev/fb0 is the same screen: up to webos-4 a second open
 * (LunaSysMgr opens it again after Piranha, NanoEmu 10 Dec) closed
 * Piranha's, so its pans failed from then on (ioctl on a closed fd) and
 * fbscale kept showing one buffer, every other frame the one Piranha was
 * drawing into: half-drawn frames on the iPod, where drawing is slow */
#define MAXFB	8
static int fbfds[MAXFB] = { -1, -1, -1, -1, -1, -1, -1, -1 };
static int admfd = -1;
/* the Pixi's LED chip (the light under the gesture area, /dev/lp8501,
 * LunaSysMgr's CoreNaviLeds): the iPod has none. The open failed, and
 * LunaSysMgr's LED thread then asked "are the LED engines done?" (ioctl 8
 * on fd -1) without end, its status word never set: from the first app
 * that got the focus on, it took 97 % of the CPU (NanoEmu 10 Dec; on the
 * iPod everything crawled after the first app). Opened as /dev/null here,
 * and that question answered "all done" */
static int ledfd = -1;
static uint32_t nb;
static struct var_info var;
static volatile struct fbv_head *head;
static uint8_t *screens;	/* the file's NB screens */

static int is_fb(int fd)
{
	int i;

	for (i = 0; fd >= 0 && i < MAXFB; i++)
		if (fbfds[i] == fd)
			return 1;
	return 0;
}

static int set_fb(int fd, int on)
{
	int i;

	for (i = 0; i < MAXFB; i++)
		if (fbfds[i] == (on ? -1 : fd)) {
			fbfds[i] = on ? fd : -1;
			return 1;
		}
	return 0;
}

static int same(const char *a, const char *b)
{
	while (*a && *a == *b)
		a++, b++;
	return *a == *b;
}

static int ends_with(const char *a, const char *b)
{
	const char *x = a, *y = b;

	while (*x)
		x++;
	while (*y)
		y++;
	while (y > b && x > a && x[-1] == y[-1])
		x--, y--;
	return y == b;
}

static void zero(void *p, unsigned n)
{
	char *c = p;

	while (n--)
		*c++ = 0;
}

static void copy(void *d, const void *s, unsigned n)
{
	char *a = d;
	const char *b = s;

	while (n--)
		*a++ = *b++;
}

/* rows y0 .. y1 of the screen shown changed */
static void mark(uint32_t y0, uint32_t y1)
{
	uint32_t g;

	if (y1 > H)
		y1 = H;
	for (g = y0 / 4; g * 4 < y1; g++)
		head->dirty[g] = 1;
}

/* a frame is on the screen shown: fbscale is told (the flags are set
 * before the count goes up, and the futex wakes it) */
static void frame_done(uint32_t y0, uint32_t y1)
{
	head->y0 = y0;
	head->y1 = y1;
	__sync_synchronize();
	head->seq++;
	sys6(NR_futex, (long)&head->seq, 1 /* FUTEX_WAKE, shared */, 1, 0, 0, 0);
}

static int open_fbv(int flags)
{
	uint32_t st[26];	/* ARM struct stat64 (104 bytes): st_size at byte 48 */
	long fd = sys3(NR_open, (long)FBV, 2 /* O_RDWR */ | (flags & 0x80000 /* O_CLOEXEC */), 0);
	long sz, p;

	if (fd < 0)
		return -1;
	if (screens)		/* opened before: the same file, already mapped */
		return (int)fd;
	if (sys3(NR_fstat64, fd, (long)st, 0) < 0)
		goto no;
	sz = (long)st[12];
	if (sz < FRAME + 4096 || (sz - 4096) % FRAME)
		goto no;
	nb = (sz - 4096) / FRAME;
	/* the screens (for the data mover's copies) and the header after them */
	p = sys6(NR_mmap2, 0, nb * FRAME + 4096, 3 /* read, write */, 1 /* shared */, fd, 0);
	if (p < 0 && p > -4096)
		goto no;
	screens = (uint8_t *)p;
	head = (struct fbv_head *)(p + nb * FRAME);
	head->nb = nb;
	head->w = W;
	head->h = H;
	head->version = 2;
	head->magic = 0x5642464e;
	zero(&var, sizeof(var));
	var.xres = var.xres_virtual = W;
	var.yres = H;
	var.yres_virtual = H * nb;
	var.bits_per_pixel = 32;	/* as the iPod's: a8r8g8b8 */
	var.red.offset = 16;
	var.green.offset = 8;
	var.transp.offset = 24;
	var.red.length = var.green.length = var.blue.length = var.transp.length = 8;
	var.height = 66;	/* mm, the iPod's 240 x 432 panel at 4/3 */
	var.width = 37;
	return (int)fd;
no:
	sys3(NR_close, fd, 0, 0);
	return -1;
}

int open(const char *path, int flags, ...)
{
	__builtin_va_list ap;
	int mode;

	__builtin_va_start(ap, flags);
	mode = __builtin_va_arg(ap, int);
	__builtin_va_end(ap);
	if (same(path, "/dev/fb0")) {
		int fd = open_fbv(flags);

		if (fd >= 0) {
			if (!set_fb(fd, 1)) {	/* more than MAXFB at once: no */
				sys3(NR_close, fd, 0, 0);
				*__errno_location() = 24;	/* EMFILE */
				return -1;
			}
			head->fb_opens++;
			return fd;
		}
	}
	if (ends_with(path, "/lp8501")) {
		long r = ret(sys3(NR_open, (long)"/dev/null", 2 /* O_RDWR */ | (flags & 0x80000 /* O_CLOEXEC */), 0));

		if (r >= 0)
			ledfd = (int)r;
		return (int)r;
	}
	{
		long r = ret(sys3(NR_open, (long)path, flags, mode));

		if (r >= 0 && ends_with(path, "/msm_adm"))
			admfd = (int)r;
		return (int)r;
	}
}

int close(int fd)
{
	if (is_fb(fd))
		set_fb(fd, 0);
	if (fd == admfd && fd >= 0)
		admfd = -1;
	if (fd == ledfd && fd >= 0)
		ledfd = -1;
	return (int)ret(sys3(NR_close, fd, 0, 0));
}

static int fb_ioctl(unsigned long req, void *arg)
{
	struct var_info *v = arg;
	struct fix_info *f = arg;

	switch (req) {
	case 0x4600:	/* FBIOGET_VSCREENINFO */
		copy(v, &var, sizeof(var));
		return 0;
	case 0x4601:	/* FBIOPUT_VSCREENINFO: only the panning is taken */
		if (v->yoffset + H <= H * nb)
			var.yoffset = v->yoffset;
		return 0;
	case 0x4602:	/* FBIOGET_FSCREENINFO */
		zero(f, sizeof(*f));
		copy(f->id, "nano7 fbv", 10);
		f->smem_len = nb * FRAME;
		f->visual = 2;		/* FB_VISUAL_TRUECOLOR */
		f->ypanstep = 1;
		f->line_length = W * 4;
		return 0;
	case 0x4606: {	/* FBIOPAN_DISPLAY */
		uint32_t y0 = 0, y1 = H, before = var.yoffset;

		if (v->yoffset + H <= H * nb)
			var.yoffset = v->yoffset;
		if (v->reserved[0] == 0x54445055) {	/* "UPDT": the rectangle changed */
			uint32_t a = v->reserved[1] >> 16, d = v->reserved[2] >> 16;

			/* (x, y) then the far corner or the size: either way the
			 * rows y .. y + d cover it */
			y0 = a < H ? a : 0;
			y1 = y0 + d < H ? y0 + d : H;
			if (y1 <= y0)
				y0 = 0, y1 = H;
		}
		head->yoffset = var.yoffset;
		head->pans++;
		/* another buffer shown: fbscale compares all of it with what it
		 * showed (the rectangle is what changed since that buffer's last
		 * frame, not since the frame shown before) */
		if (var.yoffset != before)
			mark(0, H);
		else
			mark(y0, y1);
		frame_done(y0, y1);
		return 0;
	}
	case 0x40044620:	/* FBIO_WAITFORVSYNC */
	default:
		return 0;
	}
}

/* the data mover's copy (Palm's msm_adm, ioctl 0x40044b01; seen in NanoEmu
 * 9 Dec): the source then the destination, each as rows, pixels a row,
 * bytes a row, offset in the framebuffer and a format word (0x10 for
 * 32 bits), then two words (a pointer and 0: not needed here) */
struct adm_copy {
	uint32_t rows, px, stride, offset, fmt;
};

static void copy_words(uint32_t *d, const uint32_t *s, uint32_t n)
{
	while (n >= 8) {
		d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; d[3] = s[3];
		d[4] = s[4]; d[5] = s[5]; d[6] = s[6]; d[7] = s[7];
		d += 8; s += 8; n -= 8;
	}
	while (n--)
		*d++ = *s++;
}

static int adm_ioctl(const struct adm_copy *r)
{
	const struct adm_copy *s = &r[0], *d = &r[1];
	uint32_t rows = s->rows < d->rows ? s->rows : d->rows, bytes = s->px * 4, y, end = nb * FRAME;

	if (!screens || !head || s->px != d->px || s->px > W || bytes > s->stride || bytes > d->stride || rows > H ||
	    (s->stride | d->stride | s->offset | d->offset) & 3 || !rows ||
	    s->offset > end || d->offset > end || (rows - 1) * s->stride + bytes > end - s->offset ||
	    (rows - 1) * d->stride + bytes > end - d->offset)
		return -1;
	if (s->offset != d->offset)
		for (y = 0; y < rows; y++)
			copy_words((uint32_t *)(screens + d->offset + y * d->stride),
				   (const uint32_t *)(screens + s->offset + y * s->stride), bytes / 4);
	head->copies++;
	head->kb_copied += rows * bytes / 1024;
	if (s->offset / FRAME < 2 && d->offset / FRAME < 2)
		head->pair[s->offset / FRAME * 2 + d->offset / FRAME]++;
	if (rows == H && s->px == W)
		head->whole++;
	{
		uint32_t base = var.yoffset * W * 4;

		if (d->offset >= base && d->offset < base + FRAME) {
			/* onto the screen shown: a frame for fbscale, the rows
			 * the copy wrote */
			uint32_t y0 = (d->offset - base) / (W * 4), y1 = y0 + rows;

			if (d->stride != W * 4)		/* not row for row: all of it */
				y0 = 0, y1 = H;
			head->yoffset = var.yoffset;
			head->shown_copies++;
			mark(y0, y1);
			frame_done(y0, y1);
		}
	}
	return 0;
}

int ioctl(int fd, unsigned long req, ...)
{
	__builtin_va_list ap;
	void *arg;

	__builtin_va_start(ap, req);
	arg = __builtin_va_arg(ap, void *);
	__builtin_va_end(ap);
	if (is_fb(fd))
		return fb_ioctl(req, arg);
	if (fd == ledfd && fd >= 0) {
		/* 8: which engines are done (a bit each): all; the rest (load
		 * microcode, start, set): done, nothing to do */
		if (req == 8 && arg) {
			*(uint32_t *)arg = 0xffffffff;
			if (head)
				head->led_waits++;
		}
		return 0;
	}
	if (fd == admfd && fd >= 0 && req == 0x40044b01 && arg && !adm_ioctl(arg))
		return 0;
	return (int)ret(sys3(NR_ioctl, fd, (long)req, (long)arg));
}
