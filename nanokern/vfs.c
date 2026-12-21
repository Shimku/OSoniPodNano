/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * nanokern: files. One table of open files (one process); paths go to
 *  - /dev: null, zero, urandom, kmsg, the console and ttys, fb0 (the
 *    iPod's framebuffer, mapped straight into the program), input/event0
 *    and event1 (the touch screen and the buttons, named as Linux names
 *    them for nano-display.c);
 *  - /sys/module/nano7_lcd/parameters/status (the kernel's status line);
 *  - /tmp and /var/tmp: files in RAM (QEMU's disk changes, snapshot=on);
 *  - everything else: the iPod's volume, read-only.
 * Pipes, eventfd, a signalfd that never fires, poll. A thread waiting for
 * any of these sleeps on poll_wq; any change wakes them all to look again.
 */
#include "hw.h"
#include "lib.h"
#include "mmu.h"
#include "fs.h"
#include "proc.h"
#include "vfs.h"
#include "sysnr.h"
#include "swap.h"
#include "ckpt.h"

#define MAXFD 256
static struct file *fds[MAXFD];
int poll_wq;
static uint32_t next_ino = 100;

void poll_notify(void) { wake_up(&poll_wq, 1 << 30); }

static struct file *file_new(const struct fops *op, uint32_t mode, const char *path)
{
	struct file *f = kzalloc(sizeof(*f));
	if (!f) return NULL;
	f->op = op; f->ref = 1; f->mode = mode; f->ino = next_ino++;
	strncpy0(f->path, path ? path : "", sizeof(f->path));
	return f;
}

struct file *file_get(int fd) { return fd >= 0 && fd < MAXFD ? fds[fd] : NULL; }

void file_put(struct file *f)
{
	if (f && --f->ref == 0) {
		if (f->op->release) f->op->release(f);
		kfree(f);
		poll_notify();
	}
}

static int fd_alloc(struct file *f, int from)
{
	for (int i = from; i < MAXFD; i++) if (!fds[i]) { fds[i] = f; return i; }
	return -EMFILE;
}

uint64_t file_size(struct file *f) { return f->op->size ? f->op->size(f) : 0; }

/* wait until poll() says ready (or EAGAIN for O_NONBLOCK, EINTR) */
static int wait_ready(struct file *f, int ev)
{
	while (!(f->op->poll(f) & (ev | POLLHUP | POLLERR))) {
		if (f->flags & O_NONBLOCK) return -EAGAIN;
		if (sleep_on(&poll_wq, 0, 1) == WAKE_SIGNAL) return -EINTR;
	}
	return 0;
}

/* ---- the iPod's volume (FAT32, read-only) ---- */
static long vol_read(struct file *f, void *buf, uint32_t n, uint64_t off)
{
	int r = fat_read(f->priv, off, buf, n);
	return r;
}
static long vol_write(struct file *f, const void *buf, uint32_t n, uint64_t off) { return -EROFS; }
static uint64_t vol_size(struct file *f) { return ((struct vfile *)f->priv)->size; }
static void vol_release(struct file *f) { vfile_close(f->priv); kfree(f->priv); }
static int vol_dirent(struct file *f, uint32_t n, char *name, int *isdir)
{
	uint32_t size;
	return fat_dirent(f->priv, n, name, &size, isdir);
}
static const struct fops vol_ops = { .read = vol_read, .write = vol_write, .size = vol_size,
	.release = vol_release, .dirent = vol_dirent };

/* ---- files in RAM ---- */
struct rnode {
	char name[96];
	int isdir, linked, ref;
	uint64_t size;
	uint32_t npages, *pages;	/* physical pages, 0 = a hole */
	uint32_t ino;
	struct rnode *next;
};
static struct rnode *rnodes;
uint32_t ram_file_pages;	/* pages held by files in RAM (stats) */

static struct rnode *rn_find(const char *name)
{
	for (struct rnode *r = rnodes; r; r = r->next) if (r->linked && !strcmp(r->name, name)) return r;
	return NULL;
}

static struct rnode *rn_new(const char *name, int isdir)
{
	struct rnode *r = kzalloc(sizeof(*r));
	if (!r) return NULL;
	strncpy0(r->name, name, sizeof(r->name));
	r->isdir = isdir; r->linked = 1; r->ino = next_ino++;
	r->next = rnodes; rnodes = r;
	return r;
}

static void rn_drop_pages(struct rnode *r, uint64_t from)
{
	for (uint32_t i = (uint32_t)((from + PAGE_SIZE - 1) / PAGE_SIZE); i < r->npages; i++)
		if (r->pages[i]) { page_free(r->pages[i]); r->pages[i] = 0; ram_file_pages--; }
	if (from % PAGE_SIZE) {
		uint32_t i = (uint32_t)(from / PAGE_SIZE);
		if (i < r->npages && r->pages[i]) memset((void *)(r->pages[i] + (uint32_t)(from % PAGE_SIZE)), 0, PAGE_SIZE - (uint32_t)(from % PAGE_SIZE));
	}
}

static void rn_maybe_free(struct rnode *r)
{
	if (r->linked || r->ref) return;
	rn_drop_pages(r, 0);
	kfree(r->pages);
	for (struct rnode **pp = &rnodes; *pp; pp = &(*pp)->next)
		if (*pp == r) { *pp = r->next; break; }
	kfree(r);
}

static int rn_grow(struct rnode *r, uint32_t npages)
{
	if (npages <= r->npages) return 0;
	uint32_t cap = r->npages ? r->npages : 16;
	while (cap < npages) cap *= 2;
	uint32_t *p = kzalloc(cap * 4);
	if (!p) return -ENOMEM;
	if (r->pages) { memcpy(p, r->pages, r->npages * 4); kfree(r->pages); }
	r->pages = p; r->npages = cap;
	return 0;
}

static long ram_read(struct file *f, void *buf, uint32_t n, uint64_t off)
{
	struct rnode *r = f->priv;
	if (off >= r->size) return 0;
	if (off + n > r->size) n = (uint32_t)(r->size - off);
	uint32_t done = 0;
	while (done < n) {
		uint32_t i = (uint32_t)(off / PAGE_SIZE), in = (uint32_t)(off % PAGE_SIZE), k = PAGE_SIZE - in;
		if (k > n - done) k = n - done;
		if (i < r->npages && r->pages[i]) memcpy((uint8_t *)buf + done, (void *)(r->pages[i] + in), k);
		else memset((uint8_t *)buf + done, 0, k);
		done += k; off += k;
	}
	return n;
}

static long ram_write(struct file *f, const void *buf, uint32_t n, uint64_t off)
{
	struct rnode *r = f->priv;
	if (off + n > 0x40000000ull) return -EFBIG;
	if (rn_grow(r, (uint32_t)((off + n + PAGE_SIZE - 1) / PAGE_SIZE))) return -ENOSPC;
	uint32_t done = 0;
	while (done < n) {
		uint32_t i = (uint32_t)(off / PAGE_SIZE), in = (uint32_t)(off % PAGE_SIZE), k = PAGE_SIZE - in;
		if (k > n - done) k = n - done;
		if (!r->pages[i]) {
			uint32_t pa = page_alloc_user();
			if (!pa) return done ? (long)done : -ENOSPC;
			memset((void *)pa, 0, PAGE_SIZE);
			r->pages[i] = pa;
			ram_file_pages++;
		}
		memcpy((void *)(r->pages[i] + in), (const uint8_t *)buf + done, k);
		done += k; off += k;
	}
	if (off > r->size) r->size = off;
	return n;
}

static uint64_t ram_size(struct file *f) { return ((struct rnode *)f->priv)->size; }
static int ram_truncate(struct file *f, uint64_t len)
{
	struct rnode *r = f->priv;
	if (len < r->size) rn_drop_pages(r, len);
	r->size = len;
	return 0;
}
static void ram_release(struct file *f) { struct rnode *r = f->priv; r->ref--; rn_maybe_free(r); }
static int ram_dirent(struct file *f, uint32_t n, char *name, int *isdir)
{
	struct rnode *d = f->priv;
	uint32_t len = strlen(d->name), k = 0;
	for (struct rnode *r = rnodes; r; r = r->next) {
		if (!r->linked || strncmp(r->name, d->name, len) || r->name[len] != '/') continue;
		const char *rest = r->name + len + 1;
		int deeper = 0;
		for (const char *c = rest; *c; c++) if (*c == '/') deeper = 1;
		if (deeper) continue;
		if (k++ == n) { strncpy0(name, rest, 256); *isdir = r->isdir; return 1; }
	}
	return 0;
}
static const struct fops ram_ops = { .read = ram_read, .write = ram_write, .size = ram_size,
	.truncate = ram_truncate, .release = ram_release, .dirent = ram_dirent };

static int is_ram_path(const char *p)
{
	return !strncmp(p, "/tmp", 4) && (p[4] == 0 || p[4] == '/') ? 1 :
	       !strncmp(p, "/var/tmp", 8) && (p[8] == 0 || p[8] == '/') ? 1 : 0;
}

/* ---- devices ---- */
static long null_read(struct file *f, void *b, uint32_t n, uint64_t o) { return 0; }
static long null_write(struct file *f, const void *b, uint32_t n, uint64_t o) { return n; }
static long zero_read(struct file *f, void *b, uint32_t n, uint64_t o) { memset(b, 0, n); return n; }
static int always_ready(struct file *f) { return POLLIN | POLLOUT; }

static uint32_t rng_state[4] = { 0x9e3779b9, 0x243f6a88, 0xb7e15162, 0x12345678 };
static uint32_t rng(void)
{
	uint32_t t = rng_state[3], s = rng_state[0];
	rng_state[3] = rng_state[2]; rng_state[2] = rng_state[1]; rng_state[1] = s;
	t ^= t << 11; t ^= t >> 8;
	rng_state[0] = t ^ s ^ (s >> 19);
	return rng_state[0];
}
static long rand_read(struct file *f, void *b, uint32_t n, uint64_t o)
{
	rng_state[1] ^= now_us();
	for (uint32_t i = 0; i < n; i++) ((uint8_t *)b)[i] = (uint8_t)rng();
	return n;
}

/* the console and /dev/kmsg: the serial log (and the USB log, later) */
static long con_write(struct file *f, const void *b, uint32_t n, uint64_t o)
{
	const char *s = b;
	for (uint32_t i = 0; i < n; i++) log_putc(s[i]);
	return n;
}
static long kmsg_write(struct file *f, const void *b, uint32_t n, uint64_t o)
{
	const char *s = b;
	uint32_t k = n;
	while (k && (s[k - 1] == '\n' || s[k - 1] == 0)) k--;
	char line[200];
	if (k > sizeof(line) - 1) k = sizeof(line) - 1;
	memcpy(line, s, k); line[k] = 0;
	kprintf("%s\n", line);
	return n;
}
static long tty_ioctl(struct file *f, uint32_t cmd, uint32_t arg)
{
	if (cmd == 0x4b3a || cmd == 0x4b3b) return 0;	/* KDSETMODE, KDGETMODE */
	return -ENOTTY;
}

/* the framebuffer */
static long fb_ioctl(struct file *f, uint32_t cmd, uint32_t arg)
{
	if (cmd == 0x4600) {				/* FBIOGET_VSCREENINFO */
		uint32_t v[40];
		memset(v, 0, sizeof(v));
		v[0] = FB_W; v[1] = FB_H; v[2] = FB_W; v[3] = FB_H; v[6] = 32;
		v[8] = 16; v[9] = 8;			/* red */
		v[11] = 8; v[12] = 8;			/* green */
		v[14] = 0; v[15] = 8;			/* blue */
		v[17] = 24; v[18] = 0;			/* transp */
		v[22] = 0xffffffff; v[23] = 0xffffffff;	/* height, width (mm): unknown */
		return copy_to_user(arg, v, 160) ? -EFAULT : 0;
	}
	if (cmd == 0x4602) {				/* FBIOGET_FSCREENINFO */
		uint8_t x[68];
		memset(x, 0, sizeof(x));
		memcpy(x, "nano7fb", 7);
		uint32_t *w = (uint32_t *)(x + 16);
		w[0] = FB_PA; w[1] = FB_W * FB_H * 4;	/* smem_start, smem_len */
		w[2] = 0; w[4] = 2;			/* FB_TYPE_PACKED_PIXELS, FB_VISUAL_TRUECOLOR */
		w[7] = FB_W * 4;			/* line_length (offset 44) */
		return copy_to_user(arg, x, 68) ? -EFAULT : 0;
	}
	if (cmd == 0x4601 || cmd == 0x4606) return 0;	/* FBIOPUT_VSCREENINFO, FBIOPAN_DISPLAY */
	return -ENOTTY;
}
int fb_owned;		/* the program mapped the framebuffer: the kernel draws no more */
static uint32_t fb_phys(struct file *f, uint64_t off)
{
	fb_owned = 1;
	return off < FB_W * FB_H * 4 ? FB_PA + (uint32_t)off : 0;
}
static uint64_t fb_size(struct file *f) { return FB_W * FB_H * 4; }

/* the status line */
static long status_write(struct file *f, const void *b, uint32_t n, uint64_t o)
{
	char s[64];
	uint32_t k = n < sizeof(s) - 1 ? n : sizeof(s) - 1;
	memcpy(s, b, k); s[k] = 0;
	while (k && (s[k - 1] == '\n')) s[--k] = 0;
	status_set(s);
	return n;
}

/* input: a queue of Linux input events for each device */
#define EVQ 128
struct evdev { const char *name; uint32_t q[EVQ][4]; uint32_t r, w; };
static struct evdev evdevs[2] = { { "nano7 touch" }, { "nano7 buttons" } };

void input_event(int dev, uint16_t type, uint16_t code, int32_t value)
{
	struct evdev *d = &evdevs[dev];
	if (d->w - d->r >= EVQ) return;
	uint64_t t = now64();
	uint32_t *e = d->q[d->w % EVQ];
	e[0] = (uint32_t)(t / 1000000u); e[1] = (uint32_t)(t % 1000000u);
	e[2] = type | (uint32_t)code << 16; e[3] = (uint32_t)value;
	d->w++;
	if (type == 0) poll_notify();		/* EV_SYN: a report is complete */
}
static int ev_poll(struct file *f) { struct evdev *d = f->priv; return d->r != d->w ? POLLIN : 0; }
static long ev_read(struct file *f, void *b, uint32_t n, uint64_t o)
{
	struct evdev *d = f->priv;
	int r = wait_ready(f, POLLIN);
	if (r) return r;
	uint32_t k = 0;
	while (k + 16 <= n && d->r != d->w) { memcpy((uint8_t *)b + k, d->q[d->r % EVQ], 16); d->r++; k += 16; }
	return k;
}
static long ev_ioctl(struct file *f, uint32_t cmd, uint32_t arg)
{
	struct evdev *d = f->priv;
	if ((cmd & 0xffff) == 0x4506) {			/* EVIOCGNAME(len) */
		uint32_t len = (cmd >> 16) & 0x3fff, n = strlen(d->name) + 1;
		if (n > len) n = len;
		return copy_to_user(arg, d->name, n) ? -EFAULT : (long)n;
	}
	if (cmd == 0x80044501) return put_user32(arg, 0x010001) ? -EFAULT : 0;	/* EVIOCGVERSION */
	return -ENOTTY;
}

static const struct fops null_ops = { .read = null_read, .write = null_write, .poll = always_ready, .stream = 1 };
static const struct fops zero_ops = { .read = zero_read, .write = null_write, .poll = always_ready, .stream = 1 };
static const struct fops rand_ops = { .read = rand_read, .write = null_write, .poll = always_ready, .stream = 1 };
static const struct fops con_ops = { .read = null_read, .write = con_write, .ioctl = tty_ioctl, .poll = always_ready, .stream = 1 };
static const struct fops kmsg_ops = { .read = null_read, .write = kmsg_write, .poll = always_ready, .stream = 1 };
static const struct fops fb_ops = { .ioctl = fb_ioctl, .phys = fb_phys, .size = fb_size, .poll = always_ready };
static const struct fops status_ops = { .read = null_read, .write = status_write, .poll = always_ready, .stream = 1 };
static const struct fops ev_ops = { .read = ev_read, .ioctl = ev_ioctl, .poll = ev_poll, .stream = 1 };
/* /proc/nanokern/stats: the last 10 s of the iPod's load (sched.c), for
 * the program to show (the Mac's display, Volume - held) */
extern char stats_last[], bench_note[], ckpt_note[];
static long nkstats_read(struct file *f, void *b, uint32_t n, uint64_t o)
{
	/* the last 10 s, then this iPod's memory (bench.c) and how the
	 * resume went (ckpt.c), when there are */
	char t[300];
	ksnprintf(t, sizeof(t), "%s%s%s%s%s", stats_last, bench_note[0] ? "; " : "", bench_note,
		  ckpt_note[0] ? "; " : "", ckpt_note);
	uint32_t len = strlen(t);
	if (o >= len) return 0;
	if (n > len - o) n = len - (uint32_t)o;
	memcpy(b, t + o, n);
	return n;
}
static const struct fops nkstats_ops = { .read = nkstats_read, .poll = always_ready };
/* /proc/nanokern/jitpcs: the profiler's samples in the program's
 * translated code (prof.c), the new ones since this file's last read, as
 * 32-bit addresses (QEMU names them as guest code, nano-prof.c) */
#define JIT_RING 4096
extern uint32_t jit_ring[JIT_RING], jit_w;
static uint32_t jit_r;
static long jitpcs_read(struct file *f, void *b, uint32_t n, uint64_t o)
{
	uint32_t w = jit_w, k = 0;
	if (w - jit_r > JIT_RING) jit_r = w - JIT_RING;
	while (jit_r != w && (k + 1) * 4 <= n) ((uint32_t *)b)[k++] = jit_ring[jit_r++ % JIT_RING];
	return k * 4;
}
static const struct fops jitpcs_ops = { .read = jitpcs_read, .poll = always_ready, .stream = 1 };
/* /proc/nanokern/idle: "IDLE_MS NOW_MS" (sched.c) */
extern void sched_idle_text(char *b, int n);
static long nkidle_read(struct file *f, void *b, uint32_t n, uint64_t o)
{
	char t[40];
	sched_idle_text(t, sizeof(t));
	uint32_t len = strlen(t);
	if (o >= len) return 0;
	if (n > len - o) n = len - (uint32_t)o;
	memcpy(b, t + o, n);
	return n;
}
static const struct fops nkidle_ops = { .read = nkidle_read, .poll = always_ready };
/* /proc/nanokern/prof: the profiler's last 10 s (prof.c), for the load readout */
extern char prof_last[];
static long nkprof_read(struct file *f, void *b, uint32_t n, uint64_t o)
{
	uint32_t len = strlen(prof_last);
	if (o >= len) return 0;
	if (n > len - o) n = len - (uint32_t)o;
	memcpy(b, prof_last + o, n);
	return n;
}
static const struct fops nkprof_ops = { .read = nkprof_read, .poll = always_ready };
/*
 * /proc/nanokern/export: what the program writes goes to a file on the
 * emulator's computer ("nanokern export HOSTPATH" in run.txt), through ARM
 * semihosting (NanoEmu with -semihosting-config enable=on,target=native).
 * Only in the emulator: without that line it refuses, and the iPod never
 * runs the semihosting call (on the iPod it would be a supervisor call
 * taken in supervisor mode).
 */
const char *export_path;
static int export_handle = -1;
static uint32_t semihost(uint32_t op, const void *arg)
{
	register uint32_t r0 asm("r0") = op;
	register const void *r1 asm("r1") = arg;
	asm volatile("svc 0x123456" : "+r"(r0) : "r"(r1) : "memory");
	return r0;
}
static long export_write(struct file *f, const void *b, uint32_t n, uint64_t o)
{
	if (!export_path) return -EPERM;
	if (export_handle < 0) {
		uint32_t a[3] = { (uint32_t)export_path, 5 /* "wb" */, strlen(export_path) };
		export_handle = (int)semihost(0x01, a);
		if (export_handle < 0) return -EIO;
	}
	uint32_t a[3] = { (uint32_t)export_handle, (uint32_t)b, n };
	uint32_t left = semihost(0x05, a);
	return left > n ? -EIO : (long)(n - left);
}
static void export_release(struct file *f)
{
	if (export_handle >= 0) {
		uint32_t a[1] = { (uint32_t)export_handle };
		semihost(0x02, a);
		export_handle = -1;
	}
}
static const struct fops export_ops = { .write = export_write, .release = export_release, .poll = always_ready };
/* /proc/nanokern/checkpoint: a write saves the program (ckpt.c, NanoEmu
 * only: "nanokern checkpoint HOSTPATH" in run.txt) and returns when done */
static long ckpt_write(struct file *f, const void *b, uint32_t n, uint64_t o) { return ckpt_save(n); }
static const struct fops ckpt_ops = { .write = ckpt_write, .poll = always_ready, .stream = 1 };

struct dev { const char *path; const struct fops *op; void *priv; };
static const struct dev devs[] = {
	{ "/dev/null", &null_ops }, { "/dev/zero", &zero_ops },
	{ "/dev/urandom", &rand_ops }, { "/dev/random", &rand_ops },
	{ "/dev/console", &con_ops }, { "/dev/tty", &con_ops }, { "/dev/tty0", &con_ops }, { "/dev/tty1", &con_ops },
	{ "/dev/kmsg", &kmsg_ops }, { "/dev/fb0", &fb_ops },
	{ "/dev/input/event0", &ev_ops, &evdevs[0] }, { "/dev/input/event1", &ev_ops, &evdevs[1] },
	{ "/sys/module/nano7_lcd/parameters/status", &status_ops },
	{ "/proc/nanokern/stats", &nkstats_ops },
	{ "/proc/nanokern/jitpcs", &jitpcs_ops },
	{ "/proc/nanokern/idle", &nkidle_ops },
	{ "/proc/nanokern/export", &export_ops },
	{ "/proc/nanokern/checkpoint", &ckpt_ops },
	{ "/proc/nanokern/prof", &nkprof_ops },		/* last: a saved program's devices are by number */
};

/* ---- pipes ---- */
#define PIPE_SZ 16384
struct pipe { uint8_t *buf; uint32_t r, w; int readers, writers; };
static int pipe_rpoll(struct file *f)
{
	struct pipe *p = f->priv;
	return (p->w != p->r ? POLLIN : 0) | (!p->writers ? POLLHUP : 0);
}
static int pipe_wpoll(struct file *f)
{
	struct pipe *p = f->priv;
	return (p->w - p->r < PIPE_SZ ? POLLOUT : 0) | (!p->readers ? POLLERR : 0);
}
static long pipe_read(struct file *f, void *b, uint32_t n, uint64_t o)
{
	struct pipe *p = f->priv;
	int r = wait_ready(f, POLLIN);
	if (r) return r;
	uint32_t k = 0;
	while (k < n && p->r != p->w) ((uint8_t *)b)[k++] = p->buf[p->r++ % PIPE_SZ];
	poll_notify();
	return k;
}
static long pipe_write(struct file *f, const void *b, uint32_t n, uint64_t o)
{
	struct pipe *p = f->priv;
	uint32_t k = 0;
	while (k < n) {
		if (!p->readers) return k ? (long)k : -EPIPE;
		int r = wait_ready(f, POLLOUT);
		if (r) return k ? (long)k : r;
		while (k < n && p->w - p->r < PIPE_SZ) p->buf[p->w++ % PIPE_SZ] = ((const uint8_t *)b)[k++];
		poll_notify();
	}
	return k;
}
static void pipe_release(struct file *f)
{
	struct pipe *p = f->priv;
	if ((f->flags & O_ACCMODE) == O_WRONLY) p->writers--; else p->readers--;
	if (!p->readers && !p->writers) { kfree(p->buf); kfree(p); }
}
static const struct fops pipe_r_ops = { .read = pipe_read, .poll = pipe_rpoll, .release = pipe_release, .stream = 1 };
static const struct fops pipe_w_ops = { .write = pipe_write, .poll = pipe_wpoll, .release = pipe_release, .stream = 1 };

/* ---- eventfd ---- */
struct efd { uint64_t count; int sem; };
static int efd_poll(struct file *f) { struct efd *e = f->priv; return (e->count ? POLLIN : 0) | POLLOUT; }
static long efd_read(struct file *f, void *b, uint32_t n, uint64_t o)
{
	struct efd *e = f->priv;
	if (n < 8) return -EINVAL;
	int r = wait_ready(f, POLLIN);
	if (r) return r;
	uint64_t v = e->sem ? 1 : e->count;
	e->count -= v;
	memcpy(b, &v, 8);
	return 8;
}
static long efd_write(struct file *f, const void *b, uint32_t n, uint64_t o)
{
	struct efd *e = f->priv;
	uint64_t v;
	if (n < 8) return -EINVAL;
	memcpy(&v, b, 8);
	if (v == ~0ull) return -EINVAL;
	e->count += v;
	poll_notify();
	return 8;
}
static void efd_release(struct file *f) { kfree(f->priv); }
static const struct fops efd_ops = { .read = efd_read, .write = efd_write, .poll = efd_poll, .release = efd_release, .stream = 1 };

/* signalfd: QEMU blocks SIGBUS, SIGIO, SIGALRM and reads them here;
 * nothing sends them */
static int never_ready(struct file *f) { return 0; }
static long sfd_read(struct file *f, void *b, uint32_t n, uint64_t o) { return wait_ready(f, POLLIN); }
static const struct fops sfd_ops = { .read = sfd_read, .poll = never_ready, .stream = 1 };

/* ---- paths ---- */
static int norm_path(int dirfd, const char *in, char *out, uint32_t cap)
{
	char tmp[256];
	uint32_t n = 0;
	if (in[0] != '/') {
		const char *base = "/";
		if (dirfd != -100) {
			struct file *d = file_get(dirfd);
			if (!d) return -EBADF;
			base = d->path;
		}
		n = strlen(base);
		if (n >= sizeof(tmp) - 2) return -ENAMETOOLONG;
		memcpy(tmp, base, n);
		tmp[n++] = '/';
	}
	uint32_t l = strlen(in);
	if (n + l >= sizeof(tmp)) return -ENAMETOOLONG;
	memcpy(tmp + n, in, l + 1);
	/* components: "." and "" dropped, ".." back one */
	uint32_t o = 0;
	const char *p = tmp;
	while (*p) {
		while (*p == '/') p++;
		if (!*p) break;
		const char *e = p;
		while (*e && *e != '/') e++;
		uint32_t cl = (uint32_t)(e - p);
		if (cl == 1 && p[0] == '.') { p = e; continue; }
		if (cl == 2 && p[0] == '.' && p[1] == '.') {
			while (o > 0 && out[o - 1] != '/') o--;
			if (o > 0) o--;
			p = e; continue;
		}
		if (o + cl + 2 >= cap) return -ENAMETOOLONG;
		out[o++] = '/';
		memcpy(out + o, p, cl); o += cl;
		p = e;
	}
	if (!o) out[o++] = '/';
	out[o] = 0;
	return 0;
}

static const char *exe_path = "/";
void vfs_set_exe(const char *p) { exe_path = p; }

int vfs_open(const char *path, int flags, struct file **out)
{
	struct file *f = NULL;
	for (uint32_t i = 0; i < sizeof(devs) / sizeof(devs[0]); i++) {
		if (strcmp(path, devs[i].path)) continue;
		f = file_new(devs[i].op, devs[i].op == &fb_ops ? S_IFCHR | 0660 : S_IFCHR | 0666, path);
		if (!f) return -ENOMEM;
		f->priv = devs[i].priv;
		goto done;
	}
	if (!strcmp(path, "/dev") || !strcmp(path, "/dev/input") || !strcmp(path, "/sys") || !strcmp(path, "/proc")) {
		f = file_new(&null_ops, S_IFDIR | 0755, path);
		if (!f) return -ENOMEM;
		goto done;
	}
	if (!strncmp(path, "/dev/", 5) || !strncmp(path, "/sys/", 5) || !strncmp(path, "/proc/", 6))
		return -ENOENT;
	if (is_ram_path(path)) {
		struct rnode *r = rn_find(path);
		if (!r && (!strcmp(path, "/tmp") || !strcmp(path, "/var/tmp"))) r = rn_new(path, 1);
		if (r && (flags & O_CREAT) && (flags & O_EXCL)) return -EEXIST;
		if (!r) {
			if (!(flags & O_CREAT)) return -ENOENT;
			if (!(r = rn_new(path, 0))) return -ENOMEM;
		}
		if (r->isdir && (flags & O_ACCMODE)) return -EISDIR;
		f = file_new(&ram_ops, r->isdir ? S_IFDIR | 0777 : S_IFREG | 0600, path);
		if (!f) return -ENOMEM;
		f->ino = r->ino;
		f->priv = r;
		r->ref++;
		if ((flags & O_TRUNC) && !r->isdir) ram_truncate(f, 0);
		goto done;
	}
	if (!strcmp(path, "/var")) {
		f = file_new(&null_ops, S_IFDIR | 0755, path);
		if (!f) return -ENOMEM;
		goto done;
	}
	{
		struct vfile *v = kzalloc(sizeof(*v));
		if (!v) return -ENOMEM;
		int r = fat_open(path, v);
		if (r) { kfree(v); return (flags & O_CREAT) && r == -ENOENT ? -EROFS : r; }
		if (flags & O_TRUNC) { vfile_close(v); kfree(v); return -EROFS; }
		f = file_new(&vol_ops, v->isdir ? S_IFDIR | 0755 : S_IFREG | 0644, path);
		if (!f) { vfile_close(v); kfree(v); return -ENOMEM; }
		f->ino = v->first;
		f->priv = v;
	}
done:
	if ((flags & O_DIRECTORY) && (f->mode & S_IFMT) != S_IFDIR) { file_put(f); return -ENOTDIR; }
	f->flags = flags & (O_ACCMODE | O_APPEND | O_NONBLOCK);
	*out = f;
	return 0;
}

long vfs_read_kernel(struct file *f, void *buf, uint32_t n, uint64_t off)
{
	if (!f->op->read) return -EINVAL;
	return f->op->read(f, buf, n, off);
}

void vfs_init(void)
{
	struct file *c;
	for (int i = 0; i < 3; i++) {
		if (vfs_open("/dev/console", O_RDWR, &c)) panic("no console");
		fds[i] = c;
	}
}

/* ---- the calls ---- */
static int user_path(int dirfd, uint32_t up, char *out)
{
	char raw[256];
	if (!up) return -EFAULT;
	int r = strncpy_from_user(raw, up, sizeof(raw));
	if (r < 0) return r;
	return norm_path(dirfd, raw, out, 256);
}

/* read or write through the program's pages, a page at a time */
static long rw(struct file *f, uint32_t ubuf, uint32_t n, uint64_t off, int write)
{
	if (write ? !f->op->write : !f->op->read) return -EINVAL;
	if (f->op->stream) {
		/* streams: through a bounce buffer, one go */
		uint8_t b[512];
		if (n > sizeof(b)) n = sizeof(b);
		if (write) {
			if (copy_from_user(b, ubuf, n)) return -EFAULT;
			return f->op->write(f, b, n, 0);
		}
		long r = f->op->read(f, b, n, 0);
		if (r > 0 && copy_to_user(ubuf, b, (uint32_t)r)) return -EFAULT;
		return r;
	}
	uint32_t done = 0;
	while (done < n) {
		void *k;
		uint32_t in = (ubuf + done) & 0xfff, m = PAGE_SIZE - in;
		if (m > n - done) m = n - done;
		if (user_ptr(ubuf + done, !write, &k)) return done ? (long)done : -EFAULT;
		vm_pin(k, 1);
		long r = write ? f->op->write(f, k, m, off + done) : f->op->read(f, k, m, off + done);
		vm_pin(k, 0);
		if (r < 0) return done ? (long)done : r;
		done += (uint32_t)r;
		if ((uint32_t)r < m) break;
	}
	return done;
}

static long sys_read_write(int fd, uint32_t ubuf, uint32_t n, int write)
{
	struct file *f = file_get(fd);
	if (!f) return -EBADF;
	if (write && (f->flags & O_APPEND)) f->pos = file_size(f);
	long r = rw(f, ubuf, n, f->pos, write);
	if (r > 0 && !f->op->stream) f->pos += (uint64_t)r;
	return r;
}

static long sys_rwv(int fd, uint32_t iov, uint32_t cnt, int64_t off, int write)
{
	struct file *f = file_get(fd);
	if (!f) return -EBADF;
	uint64_t pos = off >= 0 ? (uint64_t)off : f->pos;
	if (write && off < 0 && (f->flags & O_APPEND)) pos = file_size(f);
	long total = 0;
	for (uint32_t i = 0; i < cnt; i++) {
		uint32_t v[2];
		if (copy_from_user(v, iov + i * 8, 8)) return total ? total : -EFAULT;
		if (!v[1]) continue;
		long r = rw(f, v[0], v[1], pos, write);
		if (r < 0) return total ? total : r;
		total += r; pos += (uint64_t)r;
		if ((uint32_t)r < v[1]) break;
	}
	if (off < 0 && !f->op->stream) f->pos = pos;
	return total;
}

static long fill_statx(struct file *f, uint32_t ubuf)
{
	uint32_t s[64];
	memset(s, 0, sizeof(s));
	uint64_t size = file_size(f);
	s[0] = 0x7ff;					/* stx_mask: the basic stats */
	s[1] = 4096;					/* stx_blksize */
	s[4] = 1;					/* stx_nlink */
	s[7] = f->mode & 0xffff;			/* stx_mode (16 bits) */
	s[8] = f->ino;					/* stx_ino */
	s[10] = (uint32_t)size; s[11] = (uint32_t)(size >> 32);
	uint64_t blocks = (size + 511) / 512;
	s[12] = (uint32_t)blocks; s[13] = (uint32_t)(blocks >> 32);
	uint32_t sec = (uint32_t)(realtime_offset_us() / 1000000u);
	s[16] = sec; s[20] = sec; s[24] = sec; s[28] = sec;	/* atime, btime, ctime, mtime */
	if ((f->mode & S_IFMT) == S_IFCHR) { s[32] = 29; }	/* rdev major */
	s[35] = 8;					/* dev minor */
	return copy_to_user(ubuf, s, 256) ? -EFAULT : 0;
}

static long fill_stat64(struct file *f, uint32_t ubuf)
{
	uint32_t s[26];
	memset(s, 0, sizeof(s));
	uint64_t size = file_size(f), blocks = (size + 511) / 512;
	s[0] = 8;					/* st_dev */
	s[3] = f->ino;					/* __st_ino */
	s[4] = f->mode; s[5] = 1;			/* st_mode, st_nlink */
	s[12] = (uint32_t)size; s[13] = (uint32_t)(size >> 32);
	s[14] = 4096;					/* st_blksize */
	s[16] = (uint32_t)blocks; s[17] = (uint32_t)(blocks >> 32);
	uint32_t sec = (uint32_t)(realtime_offset_us() / 1000000u);
	s[18] = sec; s[20] = sec; s[22] = sec;
	s[24] = f->ino;					/* st_ino */
	return copy_to_user(ubuf, s, 104) ? -EFAULT : 0;
}

#define AT_FDCWD (-100)
#define AT_EMPTY_PATH 0x1000

/* the file a *at() call names: an open one (AT_EMPTY_PATH) or a path */
static int at_file(int dirfd, uint32_t upath, int flags, struct file **out, int *opened)
{
	char p[256];
	*opened = 0;
	if (flags & AT_EMPTY_PATH) {
		char c = 0;
		if (!upath || (copy_from_user(&c, upath, 1) == 0 && c == 0)) {
			struct file *f = file_get(dirfd);
			if (!f) return -EBADF;
			*out = f;
			return 0;
		}
	}
	int r = user_path(dirfd, upath, p);
	if (r) return r;
	r = vfs_open(p, 0, out);
	if (!r) *opened = 1;
	return r;
}

static long sys_poll(uint32_t ufds, uint32_t n, int64_t timeout_us, uint32_t usigmask)
{
	struct thread *t = current;
	uint64_t deadline = timeout_us < 0 ? 0 : now64() + (uint64_t)timeout_us;
	if (n > 64) return -EINVAL;
	uint32_t pf[2 * 64];
	if (n && copy_from_user(pf, ufds, n * 8)) return -EFAULT;
	if (usigmask) {
		uint32_t m[2];
		if (copy_from_user(m, usigmask, 8)) return -EFAULT;
		t->saved_mask = t->sigmask;
		t->restore_mask = 1;
		t->sigmask = (uint64_t)m[1] << 32 | m[0];
	}
	long ready;
	for (;;) {
		ready = 0;
		for (uint32_t i = 0; i < n; i++) {
			int fd = (int)pf[2 * i];
			uint32_t ev = pf[2 * i + 1] & 0xffff, rev = 0;
			if (fd >= 0) {
				struct file *f = file_get(fd);
				if (!f) rev = POLLNVAL;
				else rev = (f->op->poll ? f->op->poll(f) : POLLIN | POLLOUT) & (ev | POLLHUP | POLLERR);
			}
			pf[2 * i + 1] = ev | rev << 16;
			if (rev) ready++;
		}
		if (ready || timeout_us == 0) break;
		int w = sleep_on(&poll_wq, deadline, 1);
		if (w == WAKE_TIMEOUT) break;
		if (w == WAKE_SIGNAL) { ready = -EINTR; break; }
	}
	if (usigmask && ready != -EINTR) { t->sigmask = t->saved_mask; t->restore_mask = 0; }
	if (n && copy_to_user(ufds, pf, n * 8)) return -EFAULT;
	return ready;
}

static long sys_getdents64(int fd, uint32_t ubuf, uint32_t cnt)
{
	struct file *f = file_get(fd);
	if (!f) return -EBADF;
	if (!f->op->dirent) return -ENOTDIR;
	uint32_t done = 0;
	char name[256];
	for (;;) {
		int isdir;
		int r = f->op->dirent(f, (uint32_t)f->pos, name, &isdir);
		if (r <= 0) break;
		uint32_t nl = strlen(name), rec = (19 + nl + 1 + 7) & ~7u;
		if (done + rec > cnt) { if (!done) return -EINVAL; break; }
		uint8_t e[288];
		memset(e, 0, rec);
		uint32_t ino = 1000 + (uint32_t)f->pos, offv = (uint32_t)f->pos + 1;
		memcpy(e, &ino, 4); memcpy(e + 8, &offv, 4);
		e[16] = (uint8_t)rec; e[17] = (uint8_t)(rec >> 8);
		e[18] = isdir ? 4 : 8;
		memcpy(e + 19, name, nl);
		if (copy_to_user(ubuf + done, e, rec)) return -EFAULT;
		done += rec;
		f->pos++;
	}
	return done;
}

#define F_DUPFD 0
#define F_GETFD 1
#define F_SETFD 2
#define F_GETFL 3
#define F_SETFL 4
#define F_GETLK64 12
#define F_SETLK64 13
#define F_SETLKW64 14
#define F_OFD_GETLK 36
#define F_OFD_SETLK 37
#define F_OFD_SETLKW 38
#define F_DUPFD_CLOEXEC 1030

long vfs_syscall(uint32_t nr, uint32_t *a)
{
	char p[256];
	struct file *f;
	int r, opened;
	switch (nr) {
	case NR_read: return sys_read_write((int)a[0], a[1], a[2], 0);
	case NR_write: return sys_read_write((int)a[0], a[1], a[2], 1);
	case NR_readv: return sys_rwv((int)a[0], a[1], a[2], -1, 0);
	case NR_writev: return sys_rwv((int)a[0], a[1], a[2], -1, 1);
	case NR_pread64:
	case NR_pwrite64:
		if (!(f = file_get((int)a[0]))) return -EBADF;
		return rw(f, a[1], a[2], (uint64_t)a[5] << 32 | a[4], nr == NR_pwrite64);
	case NR_preadv: return sys_rwv((int)a[0], a[1], a[2], (int64_t)((uint64_t)a[4] << 32 | a[3]), 0);
	case NR_pwritev: return sys_rwv((int)a[0], a[1], a[2], (int64_t)((uint64_t)a[4] << 32 | a[3]), 1);
	case NR_open:
		a[3] = a[2]; a[2] = a[1]; a[1] = a[0]; a[0] = (uint32_t)AT_FDCWD;
		/* fall through */
	case NR_openat: {
		if ((r = user_path((int)a[0], a[1], p))) return r;
		if ((r = vfs_open(p, (int)a[2], &f))) return r;
		r = fd_alloc(f, 0);
		if (r < 0) file_put(f);
		return r;
	}
	case NR_close: {
		int fd = (int)a[0];
		if (!(f = file_get(fd))) return -EBADF;
		fds[fd] = NULL;
		file_put(f);
		return 0;
	}
	case NR_dup:
		if (!(f = file_get((int)a[0]))) return -EBADF;
		if ((r = fd_alloc(f, 0)) >= 0) f->ref++;
		return r;
	case NR_dup2:
	case NR_dup3: {
		int nfd = (int)a[1];
		if (!(f = file_get((int)a[0]))) return -EBADF;
		if (nfd < 0 || nfd >= MAXFD) return -EBADF;
		if (nfd == (int)a[0]) return nr == NR_dup3 ? -EINVAL : nfd;
		if (fds[nfd]) file_put(fds[nfd]);
		fds[nfd] = f; f->ref++;
		return nfd;
	}
	case NR_fcntl64:
	case NR_fcntl:
		if (!(f = file_get((int)a[0]))) return -EBADF;
		switch (a[1]) {
		case F_DUPFD: case F_DUPFD_CLOEXEC:
			if ((r = fd_alloc(f, (int)a[2])) >= 0) f->ref++;
			return r;
		case F_GETFD: case F_SETFD: return 0;
		case F_GETFL: return f->flags;
		case F_SETFL: f->flags = (f->flags & O_ACCMODE) | (int)(a[2] & (O_APPEND | O_NONBLOCK)); return 0;
		case F_GETLK64: case F_OFD_GETLK: {
			uint16_t unlck = 2;	/* F_UNLCK: nobody else holds it */
			return copy_to_user(a[2], &unlck, 2) ? -EFAULT : 0;
		}
		case F_SETLK64: case F_SETLKW64: case F_OFD_SETLK: case F_OFD_SETLKW: return 0;
		default: return -EINVAL;
		}
	case NR_ioctl:
		if (!(f = file_get((int)a[0]))) return -EBADF;
		if (a[1] == 0x5421) {			/* FIONBIO */
			uint32_t on;
			if (get_user32(a[2], &on)) return -EFAULT;
			if (on) f->flags |= O_NONBLOCK; else f->flags &= ~O_NONBLOCK;
			return 0;
		}
		if (a[1] == 0x5451 || a[1] == 0x5450) return 0;	/* FIOCLEX, FIONCLEX */
		return f->op->ioctl ? f->op->ioctl(f, a[1], a[2]) : -ENOTTY;
	case NR__llseek: {
		if (!(f = file_get((int)a[0]))) return -EBADF;
		if (f->op->stream) return -ESPIPE;
		int64_t off = (int64_t)((uint64_t)a[1] << 32 | a[2]), base;
		switch (a[4]) {
		case 0: base = 0; break;
		case 1: base = (int64_t)f->pos; break;
		case 2: base = (int64_t)file_size(f); break;
		default: return -EINVAL;		/* SEEK_DATA, SEEK_HOLE: not here */
		}
		if (base + off < 0) return -EINVAL;
		f->pos = (uint64_t)(base + off);
		uint32_t res[2] = { (uint32_t)f->pos, (uint32_t)(f->pos >> 32) };
		return copy_to_user(a[3], res, 8) ? -EFAULT : 0;
	}
	case NR_lseek: {
		if (!(f = file_get((int)a[0]))) return -EBADF;
		if (f->op->stream) return -ESPIPE;
		int64_t off = (int32_t)a[1], base = a[2] == 0 ? 0 : a[2] == 1 ? (int64_t)f->pos : a[2] == 2 ? (int64_t)file_size(f) : -1;
		if (base < 0 || base + off < 0) return -EINVAL;
		f->pos = (uint64_t)(base + off);
		return (long)f->pos;
	}
	case NR_ftruncate64:
		if (!(f = file_get((int)a[0]))) return -EBADF;
		if (!f->op->truncate) return -EROFS;
		return f->op->truncate(f, (uint64_t)a[3] << 32 | a[2]);
	case NR_fsync: case NR_fdatasync: case NR_arm_fadvise64_64: case NR_sync_file_range2:
		return file_get((int)a[0]) ? 0 : -EBADF;
	case NR_fallocate:
		return -EOPNOTSUPP;
	case NR_statx: {
		if ((r = at_file((int)a[0], a[1], (int)a[2], &f, &opened))) return r;
		long x = fill_statx(f, a[4]);
		if (opened) file_put(f);
		return x;
	}
	case NR_fstatat64: {
		if ((r = at_file((int)a[0], a[1], (int)a[3], &f, &opened))) return r;
		long x = fill_stat64(f, a[2]);
		if (opened) file_put(f);
		return x;
	}
	case NR_fstat64:
		if (!(f = file_get((int)a[0]))) return -EBADF;
		return fill_stat64(f, a[1]);
	case NR_stat64: case NR_lstat64:
		if ((r = user_path(AT_FDCWD, a[0], p))) return r;
		if ((r = vfs_open(p, 0, &f))) return r;
		r = (int)fill_stat64(f, a[1]);
		file_put(f);
		return r;
	case NR_faccessat: case NR_faccessat2: case NR_access:
		if (nr == NR_access) { a[1] = a[0]; a[0] = (uint32_t)AT_FDCWD; }
		if ((r = user_path((int)a[0], a[1], p))) return r;
		if ((r = vfs_open(p, 0, &f))) return r;
		file_put(f);
		return 0;
	case NR_readlinkat: case NR_readlink: {
		if (nr == NR_readlink) { a[3] = a[2]; a[2] = a[1]; a[1] = a[0]; a[0] = (uint32_t)AT_FDCWD; }
		if ((r = user_path((int)a[0], a[1], p))) return r;
		if (strcmp(p, "/proc/self/exe")) return -EINVAL;
		uint32_t n = strlen(exe_path);
		if (n > a[3]) n = a[3];
		return copy_to_user(a[2], exe_path, n) ? -EFAULT : (long)n;
	}
	case NR_getcwd:
		if (a[1] < 2) return -ERANGE;
		return copy_to_user(a[0], "/", 2) ? -EFAULT : 2;
	case NR_chdir: return 0;
	case NR_getdents64: return sys_getdents64((int)a[0], a[1], a[2]);
	case NR_unlinkat: case NR_unlink: {
		if (nr == NR_unlink) { a[1] = a[0]; a[0] = (uint32_t)AT_FDCWD; a[2] = 0; }
		if ((r = user_path((int)a[0], a[1], p))) return r;
		if (!is_ram_path(p)) return -EROFS;
		struct rnode *n = rn_find(p);
		if (!n) return -ENOENT;
		n->linked = 0;
		rn_maybe_free(n);
		return 0;
	}
	case NR_mkdirat: case NR_mkdir:
		if (nr == NR_mkdir) { a[1] = a[0]; a[0] = (uint32_t)AT_FDCWD; }
		if ((r = user_path((int)a[0], a[1], p))) return r;
		if (!is_ram_path(p)) return -EROFS;
		if (rn_find(p)) return -EEXIST;
		return rn_new(p, 1) ? 0 : -ENOMEM;
	case NR_pipe2: case NR_pipe: {
		struct pipe *pp = kzalloc(sizeof(*pp));
		if (!pp || !(pp->buf = kmalloc(PIPE_SZ))) { kfree(pp); return -ENOMEM; }
		struct file *rf = file_new(&pipe_r_ops, S_IFIFO | 0600, "pipe:"), *wf = file_new(&pipe_w_ops, S_IFIFO | 0600, "pipe:");
		rf->priv = wf->priv = pp;
		pp->readers = pp->writers = 1;
		int fl = nr == NR_pipe2 ? (int)a[1] & O_NONBLOCK : 0;
		rf->flags = fl; wf->flags = O_WRONLY | fl;
		int fd0 = fd_alloc(rf, 0), fd1 = fd0 >= 0 ? fd_alloc(wf, 0) : -1;
		if (fd1 < 0) { if (fd0 >= 0) fds[fd0] = NULL; file_put(rf); file_put(wf); return -EMFILE; }
		uint32_t v[2] = { (uint32_t)fd0, (uint32_t)fd1 };
		return copy_to_user(a[0], v, 8) ? -EFAULT : 0;
	}
	case NR_eventfd2: case NR_eventfd: {
		struct efd *e = kzalloc(sizeof(*e));
		if (!e) return -ENOMEM;
		e->count = a[0];
		e->sem = nr == NR_eventfd2 && (a[1] & 1);
		f = file_new(&efd_ops, S_IFCHR | 0600, "anon_inode:[eventfd]");
		f->priv = e;
		f->flags = O_RDWR | (nr == NR_eventfd2 ? (int)a[1] & O_NONBLOCK : 0);
		r = fd_alloc(f, 0);
		if (r < 0) file_put(f);
		return r;
	}
	case NR_signalfd4: case NR_signalfd:
		if ((int)a[0] != -1) return file_get((int)a[0]) ? (long)a[0] : -EBADF;
		f = file_new(&sfd_ops, S_IFCHR | 0600, "anon_inode:[signalfd]");
		f->flags = nr == NR_signalfd4 ? (int)a[3] & O_NONBLOCK : 0;
		r = fd_alloc(f, 0);
		if (r < 0) file_put(f);
		return r;
	case NR_poll:
		return sys_poll(a[0], a[1], (int32_t)a[2] < 0 ? -1 : (int64_t)a[2] * 1000, 0);
	case NR_ppoll: case NR_ppoll_time64: {
		int64_t to = -1;
		if (a[2]) {
			uint64_t us;
			if ((r = get_timespec(a[2], nr == NR_ppoll_time64, &us))) return r;
			to = (int64_t)us;
		}
		return sys_poll(a[0], a[1], to, a[3]);
	}
	}
	return NOT_MINE;
}

/* ---- saved and resumed (ckpt.c) ---- */
enum { CF_VOL = 1, CF_RAM, CF_DEV, CF_DIR, CF_PIPE_R, CF_PIPE_W, CF_EFD, CF_SFD };
#define CK_MAXF 128
static struct file *ckf[CK_MAXF];
static uint32_t nckf;
static int ck_bad;			/* a file the save does not know */

void vfs_ck_begin(void) { nckf = 0; ck_bad = 0; }

int vfs_ck_ref(struct file *f)
{
	for (uint32_t i = 0; i < nckf; i++) if (ckf[i] == f) return (int)i;
	if (nckf >= CK_MAXF) { ck_bad = 1; return 0; }
	ckf[nckf] = f;
	return (int)nckf++;
}

struct file *vfs_ck_file(uint32_t id) { return id < nckf ? ckf[id] : NULL; }

static int ck_dev(struct file *f)
{
	for (uint32_t i = 0; i < sizeof(devs) / sizeof(devs[0]); i++)
		if (f->op == devs[i].op && f->priv == devs[i].priv && !strcmp(f->path, devs[i].path)) return (int)i;
	return -1;
}

static int ck_type(struct file *f)
{
	if (f->op == &vol_ops) return CF_VOL;
	if (f->op == &ram_ops) return CF_RAM;
	if (f->op == &pipe_r_ops) return CF_PIPE_R;
	if (f->op == &pipe_w_ops) return CF_PIPE_W;
	if (f->op == &efd_ops) return CF_EFD;
	if (f->op == &sfd_ops) return CF_SFD;
	if (f->op == &null_ops && (f->mode & S_IFMT) == S_IFDIR) return CF_DIR;
	if (ck_dev(f) >= 0) return CF_DEV;
	return 0;
}

/* three 64 KB samples of a volume file: the start, the middle, the end */
static int ck_sample(struct file *f, uint64_t size, uint32_t crc[3])
{
	static uint8_t b[PAGE_SIZE];
	uint64_t at[3] = { 0, size / 2 & ~(uint64_t)(PAGE_SIZE - 1), size > 65536 ? (size - 65536) & ~(uint64_t)(PAGE_SIZE - 1) : 0 };
	for (int k = 0; k < 3; k++) {
		crc[k] = 0;
		for (uint64_t o = at[k]; o < at[k] + 65536 && o < size; o += PAGE_SIZE) {
			uint32_t n = size - o < PAGE_SIZE ? (uint32_t)(size - o) : PAGE_SIZE;
			if (vol_read(f, b, n, o) != (long)n) return -1;
			crc[k] = crc32_le(crc[k], b, n);
		}
	}
	return 0;
}

void vfs_ck_guards(struct cbuf *b)
{
	for (int i = 0; i < MAXFD; i++) if (fds[i]) vfs_ck_ref(fds[i]);
	uint32_t n = 0;
	for (uint32_t i = 0; i < nckf; i++) if (ckf[i]->op == &vol_ops && !((struct vfile *)ckf[i]->priv)->isdir) n++;
	cb_u32(b, n);
	for (uint32_t i = 0; i < nckf; i++) {
		struct file *f = ckf[i];
		if (f->op != &vol_ops || ((struct vfile *)f->priv)->isdir) continue;
		uint64_t size = vol_size(f);
		uint32_t crc[3];
		if (ck_sample(f, size, crc)) b->err = 1;
		cb_str(b, f->path); cb_u64(b, size);
		cb_u32(b, crc[0]); cb_u32(b, crc[1]); cb_u32(b, crc[2]);
	}
}

int vfs_ck_check(struct crd *r, char *why, uint32_t cap)
{
	uint32_t n = cr_u32(r);
	char path[96];
	for (uint32_t i = 0; i < n && !r->err; i++) {
		cr_str(r, path, sizeof(path));
		uint64_t size = cr_u64(r);
		uint32_t want[3], crc[3];
		want[0] = cr_u32(r); want[1] = cr_u32(r); want[2] = cr_u32(r);
		if (r->err) break;
		struct file *f;
		if (vfs_open(path, 0, &f)) { ksnprintf(why, cap, "%s is not on the iPod", path); return -1; }
		int bad = f->op != &vol_ops || vol_size(f) != size || ck_sample(f, size, crc) ||
			  crc[0] != want[0] || crc[1] != want[1] || crc[2] != want[2];
		file_put(f);
		if (bad) { ksnprintf(why, cap, "%s is not the one it was saved with", path); return -1; }
	}
	if (r->err) { ksnprintf(why, cap, "its description is cut short"); return -1; }
	return 0;
}

static struct rnode **ck_rn;	/* rnodes by number, while saving and loading */
static uint32_t nck_rn;
static struct pipe *ck_pipes[16];
static uint32_t nck_pipes;

static int rn_id(struct rnode *r)
{
	for (uint32_t i = 0; i < nck_rn; i++) if (ck_rn[i] == r) return (int)i;
	return -1;
}

void vfs_ck_save(struct cbuf *b)
{
	cb_str(b, exe_path);
	/* the files in RAM, their pages in slots */
	nck_rn = 0;
	for (struct rnode *r = rnodes; r; r = r->next) nck_rn++;
	kfree(ck_rn);
	ck_rn = kzalloc((nck_rn + 1) * sizeof(*ck_rn));
	if (!ck_rn) { b->err = 1; return; }
	uint32_t i = 0;
	for (struct rnode *r = rnodes; r; r = r->next) ck_rn[i++] = r;
	cb_u32(b, nck_rn);
	for (i = 0; i < nck_rn; i++) {
		struct rnode *r = ck_rn[i];
		cb_str(b, r->name);
		cb_u32(b, (uint32_t)r->isdir); cb_u32(b, (uint32_t)r->linked); cb_u64(b, r->size);
		uint32_t used = 0;
		for (uint32_t k = 0; k < r->npages; k++) if (r->pages[k]) used++;
		cb_u32(b, used);
		for (uint32_t k = 0; k < r->npages; k++)
			if (r->pages[k]) { cb_u32(b, k); cb_u32(b, ck_slot()); }
	}
	/* pipes, with what is in them */
	nck_pipes = 0;
	for (uint32_t k = 0; k < nckf; k++) {
		struct file *f = ckf[k];
		if (f->op != &pipe_r_ops && f->op != &pipe_w_ops) continue;
		uint32_t j;
		for (j = 0; j < nck_pipes && ck_pipes[j] != f->priv; j++) ;
		if (j == nck_pipes) { if (nck_pipes == 16) { b->err = 1; return; } ck_pipes[nck_pipes++] = f->priv; }
	}
	cb_u32(b, nck_pipes);
	for (uint32_t j = 0; j < nck_pipes; j++) {
		struct pipe *p = ck_pipes[j];
		uint32_t len = p->w - p->r;
		cb_u32(b, len);
		for (uint32_t q = 0; q < len; q++) cb_put(b, &p->buf[(p->r + q) % PIPE_SZ], 1);
	}
	/* the open files, then the descriptors */
	cb_u32(b, nckf);
	for (uint32_t k = 0; k < nckf; k++) {
		struct file *f = ckf[k];
		int t = ck_type(f);
		if (!t) { kprintf("checkpoint: %s: a file it cannot save\n", f->path); b->err = 1; return; }
		cb_u32(b, (uint32_t)t); cb_u32(b, (uint32_t)f->flags); cb_u64(b, f->pos);
		cb_u32(b, f->mode); cb_u32(b, f->ino); cb_str(b, f->path);
		if (t == CF_RAM) cb_u32(b, (uint32_t)rn_id(f->priv));
		else if (t == CF_PIPE_R || t == CF_PIPE_W) {
			uint32_t j;
			for (j = 0; j < nck_pipes && ck_pipes[j] != f->priv; j++) ;
			cb_u32(b, j);
		} else if (t == CF_EFD) {
			struct efd *e = f->priv;
			cb_u64(b, e->count); cb_u32(b, (uint32_t)e->sem);
		}
	}
	uint32_t nfd = 0;
	for (int d = 0; d < MAXFD; d++) if (fds[d]) nfd++;
	cb_u32(b, nfd);
	for (int d = 0; d < MAXFD; d++) if (fds[d]) { cb_u32(b, (uint32_t)d); cb_u32(b, (uint32_t)vfs_ck_ref(fds[d])); }
	if (ck_bad) b->err = 1;
}

/* the RAM files' pages, in the order vfs_ck_save gave them slots */
int vfs_ck_write(void)
{
	int r = 0;
	for (uint32_t i = 0; i < nck_rn && !r; i++)
		for (uint32_t k = 0; k < ck_rn[i]->npages && !r; k++)
			if (ck_rn[i]->pages[k]) r = ck_write_page((const void *)ck_rn[i]->pages[k]);
	kfree(ck_rn); ck_rn = NULL; nck_rn = 0;
	nckf = 0;
	return r;
}

int vfs_ck_load(struct crd *r)
{
	static char exe[96];
	char path[96];
	cr_str(r, exe, sizeof(exe));
	exe_path = exe;
	for (int d = 0; d < MAXFD; d++) if (fds[d]) { file_put(fds[d]); fds[d] = NULL; }
	/* the files in RAM */
	nck_rn = cr_u32(r);
	if (r->err || nck_rn > 4096) return -1;
	ck_rn = kzalloc((nck_rn + 1) * sizeof(*ck_rn));
	if (!ck_rn) return -1;
	for (uint32_t i = 0; i < nck_rn; i++) {
		struct rnode *n = kzalloc(sizeof(*n));
		if (!n) return -1;
		cr_str(r, n->name, sizeof(n->name));
		n->isdir = (int)cr_u32(r); n->linked = (int)cr_u32(r); n->size = cr_u64(r);
		n->ino = next_ino++;
		uint32_t used = cr_u32(r);
		if (r->err) return -1;
		for (uint32_t k = 0; k < used; k++) {
			uint32_t idx = cr_u32(r), slot = cr_u32(r);
			if (r->err || idx >= (1u << 18) || rn_grow(n, idx + 1)) return -1;
			uint32_t pa = page_alloc_user();
			if (!pa || ck_read_slot(slot, (void *)pa)) return -1;
			n->pages[idx] = pa;
			ram_file_pages++;
		}
		n->next = rnodes; rnodes = n;
		ck_rn[i] = n;
	}
	/* pipes */
	nck_pipes = cr_u32(r);
	if (r->err || nck_pipes > 16) return -1;
	for (uint32_t j = 0; j < nck_pipes; j++) {
		struct pipe *p = kzalloc(sizeof(*p));
		if (!p || !(p->buf = kmalloc(PIPE_SZ))) return -1;
		uint32_t len = cr_u32(r);
		if (len > PIPE_SZ) return -1;
		cr_get(r, p->buf, len);
		p->w = len;
		ck_pipes[j] = p;
	}
	/* the open files */
	nckf = cr_u32(r);
	if (r->err || nckf > CK_MAXF) return -1;
	for (uint32_t k = 0; k < nckf; k++) {
		int t = (int)cr_u32(r), flags = (int)cr_u32(r);
		uint64_t pos = cr_u64(r);
		uint32_t mode = cr_u32(r), ino = cr_u32(r);
		cr_str(r, path, sizeof(path));
		if (r->err) return -1;
		struct file *f = NULL;
		switch (t) {
		case CF_VOL: case CF_DEV: case CF_DIR:
			if (vfs_open(path, t == CF_DIR ? O_DIRECTORY : 0, &f)) { kprintf("resume: %s does not open\n", path); return -1; }
			break;
		case CF_RAM: {
			uint32_t id = cr_u32(r);
			if (id >= nck_rn || !(f = file_new(&ram_ops, mode, path))) return -1;
			f->priv = ck_rn[id];
			ck_rn[id]->ref++;
			break;
		}
		case CF_PIPE_R: case CF_PIPE_W: {
			uint32_t id = cr_u32(r);
			if (id >= nck_pipes || !(f = file_new(t == CF_PIPE_R ? &pipe_r_ops : &pipe_w_ops, mode, path))) return -1;
			f->priv = ck_pipes[id];
			if (t == CF_PIPE_R) ck_pipes[id]->readers++; else ck_pipes[id]->writers++;
			break;
		}
		case CF_EFD: {
			struct efd *e = kzalloc(sizeof(*e));
			if (!e || !(f = file_new(&efd_ops, mode, path))) return -1;
			e->count = cr_u64(r); e->sem = (int)cr_u32(r);
			f->priv = e;
			break;
		}
		case CF_SFD:
			if (!(f = file_new(&sfd_ops, mode, path))) return -1;
			break;
		default:
			return -1;
		}
		f->flags = flags; f->pos = pos; f->mode = mode; f->ino = ino;
		f->ref = 0;		/* each descriptor and region takes one */
		ckf[k] = f;
	}
	uint32_t nfd = cr_u32(r);
	if (r->err || nfd > MAXFD) return -1;
	for (uint32_t i = 0; i < nfd; i++) {
		uint32_t d = cr_u32(r), id = cr_u32(r);
		if (r->err || d >= MAXFD || id >= nckf) return -1;
		fds[d] = ckf[id];
		ckf[id]->ref++;
	}
	kfree(ck_rn); ck_rn = NULL; nck_rn = 0;
	return r->err ? -1 : 0;
}
