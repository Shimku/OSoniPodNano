/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * nanokern: the program saved in NanoEmu and resumed on the iPod (ckpt.h).
 *
 * Saving (NanoEmu only, "nanokern checkpoint HOSTPATH"): the program
 * writes to /proc/nanokern/checkpoint; inside that write, with every other
 * thread stopped where the kernel last left it, the description and the
 * pages go to HOSTPATH through ARM semihosting. A thread asleep in a
 * system call is saved to make that call again (as Linux restarts one
 * after a signal): a futex wait checks its word again, a poll looks again,
 * a sleep sleeps. The asking thread's write returns its byte count.
 *
 * Resuming ("nanokern resume PATH"): the header, the description and the
 * volume's files the program had open are checked first (sizes and three
 * samples of each: the resume only fits the files it was saved with, and
 * the CPU's features: QEMU's translated code is made for them); any
 * mismatch and the program starts from the beginning as it always did.
 * Then the clock goes on from the saved time, the screen comes back, the
 * files, the memory regions and the threads; the saved pages are read from
 * PATH when first touched, as a file's pages are, so they cost no memory
 * until used and can be dropped again (no compressing).
 */
#include "hw.h"
#include "lib.h"
#include "mmu.h"
#include "proc.h"
#include "vfs.h"
#include "hwcap.h"
#include "ckpt.h"

#define CK_MAGIC	"NKCKPT01"
#define CK_VERSION	2		/* 2: 32 D registers a thread, the program's code range */
#define CK_END		0x21444e45u	/* "END!" */
struct ck_hdr {
	char magic[8];
	uint32_t version, hdr_size;
	uint32_t meta_off, meta_len, meta_crc;
	uint32_t slots_off, nslots;
	uint32_t hwcap, fb_slots;
	uint64_t now;			/* now64() when it was saved */
};

const char *ckpt_out_path, *ckpt_in_path;
char ckpt_note[72];		/* for the load readout: how the resume went */
uint32_t cpu_hwcap(void), cpu_features(uint32_t mvfr[2]);
void sched_resume_clock(uint64_t saved);
void status_set(const char *s);
extern int fb_owned, lcd_auto;

/* ---- the description ---- */
void cb_put(struct cbuf *b, const void *d, uint32_t n)
{
	if (b->err) return;
	if (b->n + n > b->cap) {
		uint32_t cap = b->cap ? b->cap : 16384;
		while (cap < b->n + n) cap *= 2;
		uint8_t *p = kmalloc(cap);
		if (!p) { b->err = 1; return; }
		if (b->p) { memcpy(p, b->p, b->n); kfree(b->p); }
		b->p = p; b->cap = cap;
	}
	memcpy(b->p + b->n, d, n);
	b->n += n;
}
void cb_u32(struct cbuf *b, uint32_t v) { cb_put(b, &v, 4); }
void cb_u64(struct cbuf *b, uint64_t v) { cb_put(b, &v, 8); }
void cb_str(struct cbuf *b, const char *s) { uint32_t n = strlen(s); cb_u32(b, n); cb_put(b, s, n); }

void cr_get(struct crd *r, void *d, uint32_t n)
{
	if (r->err || n > r->n - r->at) { r->err = 1; memset(d, 0, n); return; }
	memcpy(d, r->p + r->at, n);
	r->at += n;
}
uint32_t cr_u32(struct crd *r) { uint32_t v; cr_get(r, &v, 4); return v; }
uint64_t cr_u64(struct crd *r) { uint64_t v; cr_get(r, &v, 8); return v; }
void cr_str(struct crd *r, char *s, uint32_t cap)
{
	uint32_t n = cr_u32(r);
	if (n >= cap) { r->err = 1; n = 0; }
	cr_get(r, s, n);
	s[n] = 0;
}

/* ---- the file on the emulator's computer (ARM semihosting) ---- */
static uint32_t semihost(uint32_t op, const void *arg)
{
	register uint32_t r0 asm("r0") = op;
	register const void *r1 asm("r1") = arg;
	asm volatile("svc 0x123456" : "+r"(r0) : "r"(r1) : "memory");
	return r0;
}
static int out_h = -1;
static uint32_t slots_given, slots_written;

static int out_write(const void *p, uint32_t n)
{
	uint32_t a[3] = { (uint32_t)out_h, (uint32_t)p, n };
	return semihost(0x05, a) ? -EIO : 0;	/* the bytes not written */
}

uint32_t ck_slot(void) { return slots_given++; }

int ck_write_page(const void *page)
{
	slots_written++;
	return out_write(page, PAGE_SIZE);
}

/* ---- the saved file on the iPod ---- */
static struct file *img;
static uint32_t img_slots_off, img_nslots;

int ck_read_slot(uint32_t slot, void *page)
{
	if (!img || slot >= img_nslots) return -EINVAL;
	return vfs_read_kernel(img, page, PAGE_SIZE, (uint64_t)img_slots_off + (uint64_t)slot * PAGE_SIZE) == PAGE_SIZE ? 0 : -EIO;
}

#define FB_BYTES ((uint32_t)FB_W * FB_H * 4u)
#define FB_SLOTS ((FB_BYTES + PAGE_SIZE - 1) / PAGE_SIZE)

static long ckpt_save_all(uint32_t n);

/* the program's write to /proc/nanokern/checkpoint (n bytes): NanoEmu's
 * only, long with interrupts off, so without the watchdog (dev.c) */
long ckpt_save(uint32_t n)
{
	extern void watchdog_arm(int on);
	watchdog_arm(0);
	long r = ckpt_save_all(n);
	watchdog_arm(1);
	return r;
}

static long ckpt_save_all(uint32_t n)
{
	static uint8_t pg[PAGE_SIZE];
	if (!ckpt_out_path) return -EPERM;
	uint64_t t0 = now64();
	vfp_sync(current);
	struct cbuf b = { 0 };
	slots_given = slots_written = 0;
	for (uint32_t i = 0; i < FB_SLOTS; i++) ck_slot();	/* the screen: slots 0.. */
	cb_u32(&b, CK_VERSION);
	cb_u32(&b, (uint32_t)fb_owned);
	cb_u32(&b, user_brk); cb_u32(&b, user_brk_start); cb_u32(&b, mmap_top);
	extern uint32_t prog_code_lo, prog_code_hi;
	cb_u32(&b, prog_code_lo); cb_u32(&b, prog_code_hi);
	vfs_ck_begin();
	vm_ck_files();
	vfs_ck_guards(&b);
	vfs_ck_save(&b);
	vm_ck_save(&b);
	sched_ck_save(&b, current, n);
	signal_ck_save(&b);
	cb_u32(&b, CK_END);
	if (b.err) { kprintf("checkpoint: no memory for the description, or a file it cannot save\n"); kfree(b.p); return -ENOMEM; }

	struct ck_hdr *h = (struct ck_hdr *)pg;
	memset(pg, 0, sizeof(pg));
	memcpy(h->magic, CK_MAGIC, 8);
	h->version = CK_VERSION;
	h->hdr_size = sizeof(*h);
	h->meta_off = PAGE_SIZE;
	h->meta_len = b.n;
	h->meta_crc = crc32_le(0, b.p, b.n);
	h->slots_off = (PAGE_SIZE + b.n + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1);
	h->nslots = slots_given;
	h->hwcap = exe_hwcap;		/* what the program was told (proc.c) */
	h->fb_slots = FB_SLOTS;
	h->now = t0;
	uint32_t slots_off = h->slots_off, nslots = h->nslots;
	uint32_t a[3] = { (uint32_t)ckpt_out_path, 5 /* "wb" */, strlen(ckpt_out_path) };
	out_h = (int)semihost(0x01, a);
	if (out_h < 0) { kfree(b.p); return -EIO; }
	int r = out_write(pg, PAGE_SIZE) || out_write(b.p, b.n);
	memset(pg, 0, sizeof(pg));
	if (!r && slots_off > PAGE_SIZE + b.n) r = out_write(pg, slots_off - PAGE_SIZE - b.n);
	kfree(b.p);
	/* the slots, in the order they were given */
	for (uint32_t i = 0; i < FB_SLOTS && !r; i++) {
		uint32_t k = FB_BYTES - i * PAGE_SIZE;
		memset(pg, 0, sizeof(pg));
		memcpy(pg, (const uint8_t *)FB_PA + i * PAGE_SIZE, k < PAGE_SIZE ? k : PAGE_SIZE);
		r = ck_write_page(pg);
	}
	if (!r) r = vfs_ck_write();
	if (!r) r = vm_ck_write();
	uint32_t c[1] = { (uint32_t)out_h };
	semihost(0x02, c);
	out_h = -1;
	if (r || slots_written != nslots) {
		kprintf("checkpoint: writing %s failed (%d, %u of %u pages)\n", ckpt_out_path, r, slots_written, nslots);
		return -EIO;
	}
	kprintf("checkpoint: %s: %u KB described, %u pages (%u MB), in %u ms\n", ckpt_out_path,
		(slots_off - PAGE_SIZE) / 1024, nslots, nslots / 256, (uint32_t)((now64() - t0) / 1000));
	return n;
}

/* the boot screen's line while the saved pages come in */
void ckpt_progress(uint32_t done, uint32_t total)
{
	static uint32_t last = ~0u;
	uint32_t pct = total ? done * 100u / total : 100u;
	if (pct / 5 == last) return;
	last = pct / 5;
	char b[40];
	ksnprintf(b, sizeof(b), "starting: %u%%", pct);
	status_set(b);
}

/* "nanokern resume PATH": 0 when the program runs again from PATH */
int ckpt_resume(const char *path)
{
	static uint8_t pg[PAGE_SIZE];
	struct file *f;
	int r = vfs_open(path, 0, &f);
	if (r) { kprintf("resume: no %s (%d): the program starts from the beginning\n", path, r); return r; }
	const struct ck_hdr *h = (const struct ck_hdr *)pg;
	const char *why = NULL;
	uint64_t size = file_size(f);
	if (vfs_read_kernel(f, pg, PAGE_SIZE, 0) != PAGE_SIZE || memcmp(h->magic, CK_MAGIC, 8) ||
	    h->version != CK_VERSION || h->hdr_size != sizeof(*h) || h->meta_off != PAGE_SIZE)
		why = "not a saved program of this kernel";
	else if (h->meta_len > (1u << 20) || h->slots_off < PAGE_SIZE + h->meta_len || h->fb_slots != FB_SLOTS ||
		 (uint64_t)h->slots_off + (uint64_t)h->nslots * PAGE_SIZE > size)
		why = "cut short";
	else if (!hwcap_fits(h->hwcap, cpu_features(NULL))) {
		static char cpu_why[64];
		ksnprintf(cpu_why, sizeof(cpu_why), "saved on another CPU (told %x, here %x)", h->hwcap, cpu_features(NULL));
		why = cpu_why;
	}
	uint8_t *meta = NULL;
	struct crd rd = { 0 };
	if (!why) {
		meta = kmalloc(h->meta_len);
		if (!meta) why = "no memory for its description";
		else if (vfs_read_kernel(f, meta, h->meta_len, PAGE_SIZE) != (long)h->meta_len ||
			 crc32_le(0, meta, h->meta_len) != h->meta_crc)
			why = "its description is damaged";
	}
	uint32_t owned = 0, brk = 0, brk0 = 0, mtop = 0, code_lo = 0, code_hi = 0;
	if (!why) {
		rd.p = meta; rd.n = h->meta_len;
		if (cr_u32(&rd) != CK_VERSION) why = "another version";
		owned = cr_u32(&rd);
		brk = cr_u32(&rd); brk0 = cr_u32(&rd); mtop = cr_u32(&rd);
		code_lo = cr_u32(&rd); code_hi = cr_u32(&rd);
	}
	static char because[120];
	if (!why && vfs_ck_check(&rd, because, sizeof(because))) why = because;
	if (why) {
		kprintf("resume: %s: %s; the program starts from the beginning\n", path, why);
		/* the load readout says so too (the screen's log lines are cut at 50) */
		ksnprintf(ckpt_note, sizeof(ckpt_note), "not resumed: %s", why);
		kfree(meta);
		file_put(f);
		return -EBADMSG;
	}
	/* from here on the resume goes through: what could differ was checked */
	uint64_t saved_now = h->now, t0 = now_us();
	img = f;
	img_slots_off = h->slots_off;
	img_nslots = h->nslots;
	sched_resume_clock(saved_now);
	if (vfs_ck_load(&rd) || vm_ck_load(&rd) || sched_ck_load(&rd))
		panic("resume: %s does not fit this kernel", path);
	signal_ck_load(&rd);
	if (rd.err || cr_u32(&rd) != CK_END) panic("resume: %s: its description ends early", path);
	kfree(meta);
	user_brk = brk; user_brk_start = brk0; mmap_top = mtop;
	exe_hwcap = h->hwcap;		/* what it was told, where it was saved */
	extern uint32_t prog_code_lo, prog_code_hi;
	extern int want_prof;
	void prof_init(uint32_t lo, uint32_t hi);
	prog_code_lo = code_lo; prog_code_hi = code_hi;
	if (want_prof && code_hi) prof_init(code_lo, code_hi);
	uint32_t pre, pre_ms;
	vm_ck_preload(&pre, &pre_ms);
	/* the screen as it was, and the program has it again */
	for (uint32_t i = 0; i < FB_SLOTS; i++) {
		uint32_t k = FB_BYTES - i * PAGE_SIZE;
		if (ck_read_slot(i, pg)) panic("resume: %s cannot be read", path);
		memcpy((uint8_t *)FB_PA + i * PAGE_SIZE, pg, k < PAGE_SIZE ? k : PAGE_SIZE);
	}
	lcd_auto = 1;
	fb_owned = (int)owned;
	status_set("");			/* the program's picture is up */
	ksnprintf(ckpt_note, sizeof(ckpt_note), "resumed, %u MB in %u.%u s", pre / 256, pre_ms / 1000, pre_ms % 1000 / 100);
	kprintf("resume: %s: the program runs on from %u s; %u pages saved, %u read now (%u KB/s), in %u ms\n", path,
		(uint32_t)(saved_now / 1000000u), img_nslots, pre, pre_ms ? (uint32_t)((uint64_t)pre * 4000u / pre_ms) : 0,
		(now_us() - (uint32_t)t0) / 1000);
	return 0;
}
