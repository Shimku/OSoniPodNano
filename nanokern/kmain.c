/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * nanokern: start. Memory, the tick, the flash and the iPod's volume, then
 * the program named in /MacOSX/run.txt (the Mac OS X tile's) or
 * /nanokern/run.txt (tests): its path on the first line, one argument on
 * each line after it; "env NAME=value" sets one of its environment,
 * "nanokern title TEXT" names it on the screen while it starts, "nanokern
 * prof" turns the profiler on (prof.c), "nanokern export HOSTPATH" lets the
 * program write HOSTPATH on the emulator's computer (vfs.c, NanoEmu only),
 * "nanokern checkpoint HOSTPATH" lets it save itself there (ckpt.c, NanoEmu
 * only) and "nanokern resume PATH" starts it from such a save instead (if
 * the save fits this iPod's files; else from the beginning). A status line
 * is on the screen until the program draws.
 */
#include <stdarg.h>
#include "hw.h"
#include "lib.h"
#include "fs.h"
#include "mmu.h"
#include "proc.h"
#include "vfs.h"
#include "ckpt.h"
int nand_init(void);

#define BG 0x101418
static int status_on = 1;
static const char *title = "nanokern";	/* "nanokern title Mac OS X" in run.txt */
static char status_text[56] = "starting";
extern int fb_owned;

/* the boot screen: the title, the status line and the end of the kernel's
 * log, redrawn at each log line until the program has the screen */
static void boot_draw(void)
{
	static char lines[17][56];
	fb_fill(BG);
	fb_text(16, 14, title, 0xffffff, BG, 2);
	fb_text(16, 40, status_text, 0xc9d1d9, BG, 1);
	int n = log_tail(lines, 17, 50);
	for (int i = 0; i < n; i++)
		fb_text(16, 60 + i * 10, lines[i], 0x6e7681, BG, 1);
	if (!lcd_auto) lcd_frame();
}

void log_hook(void)
{
	if (status_on && !fb_owned) boot_draw();
}

static void screen(const char *line)
{
	strncpy0(status_text, line, sizeof(status_text));
	boot_draw();
}

/* the status line: the program's own (QEMU writes one, then "\n" when its
 * picture is up: the kernel draws no more) */
void status_set(const char *s)
{
	if (!s[0]) { status_on = 0; return; }
	if (!status_on) return;
	strncpy0(status_text, s, sizeof(status_text));
	if (!fb_owned) boot_draw();
}

void panic(const char *fmt, ...)
{
	static char b[200], lines[14][56];
	va_list ap;
	__asm__ volatile("cpsid if" ::: "memory");	/* the FIQ's watchdog too (dev.c): this screen is the end */
	va_start(ap, fmt);
	extern int kvsnprintf(char *, size_t, const char *, va_list);
	kvsnprintf(b, sizeof(b), fmt, ap);
	va_end(ap);
	kprintf("nanokern: PANIC: %s\n", b);
	lcd_auto = 0;
	status_on = 0;
	const uint32_t red = 0x7a1010;
	fb_fill(red);
	fb_text(8, 6, title, 0xffffff, red, 1);
	fb_text(8 + 8 * (int)strlen(title), 6, " stopped:", 0xffffff, red, 1);
	int y = 18;
	for (int i = 0; b[i] && y < 50; y += 10) {
		char l[54];
		int k = 0;
		while (b[i] && k < 53) l[k++] = b[i++];
		l[k] = 0;
		fb_text(8, y, l, 0xffffff, red, 1);
	}
	int n = log_tail(lines, 14, 53);
	for (int i = 0; i < n; i++)
		fb_text(8, 56 + i * 10, lines[i], 0xf0b0b0, red, 1);
	fb_text(8, 228, "Hold Home 2 s to go back to the iPod", 0xffffff, red, 1);
	lcd_frame();
	/* the buttons still work: holding Home restarts the iPod */
	extern void input_panic_poll(void);
	for (;;) {
		udelay(20000);
		input_panic_poll();
	}
}

/* an error number in words, for the stop screen */
static const char *errstr(int e)
{
	switch (-e) {
	case ENOENT: return "not on the iPod";
	case EIO: return "the flash could not be read";
	case ENOMEM: return "not enough memory";
	case EINVAL: return "not a program for this iPod";
	case ENODEV: return "no flash map from the iOS app";
	default: return "error";
	}
}

/* run.txt: the program and its arguments */
static char runbuf[2048];
static const char *argv[64], *envp[32];

/* tests: run.txt put in RAM by NanoEmu's loader ("NKRN", length, CRC-32,
 * the text) instead of the one on the volume, so a test can change it
 * without making a new volume (tests/nk_emu.py NK_RUN) */
#define RUN_OVERRIDE_PA 0x09ef0000u

static int read_run(void)
{
	const uint32_t *o = (const uint32_t *)RUN_OVERRIDE_PA;
	long n;
	if (o[0] == 0x4e524b4eu && o[1] && o[1] < sizeof(runbuf) && crc32_le(0, o + 3, o[1]) == o[2]) {
		n = (long)o[1];
		memcpy(runbuf, o + 3, (size_t)n);
		kprintf("nanokern: run.txt from the test (%ld bytes)\n", n);
	} else {
		/* the Mac OS X tile's (iOS/macosx.bin), else the tests' */
		struct file *f;
		if (vfs_open("/MacOSX/run.txt", 0, &f) && vfs_open("/nanokern/run.txt", 0, &f)) return -ENOENT;
		n = vfs_read_kernel(f, runbuf, sizeof(runbuf) - 1, 0);
		file_put(f);
	}
	if (n <= 0) return -EIO;
	runbuf[n] = 0;
	int ac = 0, ec = 0;
	char *p = runbuf;
	while (*p) {
		char *e = p;
		while (*e && *e != '\n' && *e != '\r') e++;
		char c = *e;
		*e = 0;
		if (*p && *p != '#') {
			extern int want_prof;
			if (!strcmp(p, "nanokern prof")) want_prof = 1;
			else if (!strncmp(p, "nanokern prof-lr ", 17)) {
				extern uint32_t prof_lr_lo, prof_lr_hi;
				const char *q = p + 17;
				uint32_t v[2] = { 0, 0 };
				for (int k = 0; k < 2; k++) {
					while (*q == ' ') q++;
					if (q[0] == '0' && q[1] == 'x') q += 2;
					while ((*q >= '0' && *q <= '9') || (*q >= 'a' && *q <= 'f'))
						v[k] = v[k] * 16 + (uint32_t)(*q <= '9' ? *q - '0' : *q - 'a' + 10), q++;
				}
				prof_lr_lo = v[0]; prof_lr_hi = v[1];
				want_prof = 1;
			}
			else if (!strncmp(p, "nanokern title ", 15)) title = p + 15;
			else if (!strncmp(p, "nanokern stuck-test ", 20)) {
				extern uint32_t stuck_test_s;
				for (const char *q = p + 20; *q >= '0' && *q <= '9'; q++) stuck_test_s = stuck_test_s * 10 + (uint32_t)(*q - '0');
			}
			else if (!strncmp(p, "nanokern export ", 16)) { extern const char *export_path; export_path = p + 16; }
			else if (!strncmp(p, "nanokern checkpoint ", 20)) ckpt_out_path = p + 20;
			else if (!strncmp(p, "nanokern resume ", 16)) ckpt_in_path = p + 16;
			else if (!strncmp(p, "env ", 4)) { if (ec < 31) envp[ec++] = p + 4; }
			else if (ac < 63) argv[ac++] = p;
		}
		p = c ? e + 1 : e;
		while (*p == '\n' || *p == '\r') p++;
	}
	argv[ac] = NULL;
	envp[ec] = NULL;
	return ac ? 0 : -EINVAL;
}

void kmain(uint32_t dtb)
{
	kprintf("\nnanokern: start (device tree %x, %s)\n", dtb, real_hw() ? "iPod" : "NanoEmu");
	mmu_init();
	/* the kernel's heap: 2 MB, and more for a flash map of many runs (a
	 * well-used iPod's: 32 bytes a run while it loads) */
	const uint32_t *map = (const uint32_t *)NANDMAP_PA;
	uint32_t runs = map[0] == 0x4e31334eu && map[3] < 200000u ? map[3] : 0;
	uint32_t heap_pages = 512 + (runs * 32 + PAGE_SIZE - 1) / PAGE_SIZE;
	uint32_t heap = pages_alloc_contig(heap_pages, PAGE_SIZE);
	if (!heap) panic("no memory for the kernel (%u runs in the flash map)", runs);
	kheap_init((void *)heap, heap_pages * PAGE_SIZE);
	kprintf("nanokern: kernel heap %u KB (%u runs in the flash map)\n", heap_pages * 4, runs);
	sched_init();
	vm_init();
	extern void vdso_init(void);
	vdso_init();
	timer_init();
	/* the tile that started us, from the boot slot after the bundle's file
	 * table (pack_linux.py): the Mac OS X tile's name from the first frame */
	for (const char *m = (const char *)NRFS_PA; m < (const char *)NRFS_PA + 4096 - 13; m++)
		if (!memcmp(m, "N7BOOT:macosx", 13)) { title = "Mac OS X"; break; }
	extern void cpu_boost(void);
	cpu_boost();
	/* this CPU's VFP registers and what programs are told (proc.c), in a
	 * line the screen shows whole */
	extern uint32_t cpu_features(uint32_t mvfr[2]), cpu_hwcap(void);
	uint32_t mvfr[2], feat = cpu_features(mvfr);
	kprintf("cpu: mvfr %x %x, has %x, told %x\n", mvfr[0], mvfr[1], feat, cpu_hwcap());
	extern void cpu_report(void);
	cpu_report();
	extern void bench_run(void);
	bench_run();			/* this iPod's memory at the clock it runs at, for the log and the load readout */
	screen("starting");
	int r = nand_init();
	if (r) panic("the flash: %s (%d)", errstr(r), r);
	if ((r = fat_mount())) panic("the iPod's disk is not FAT32 (%d): a Mac-formatted iPod is not supported yet", r);
	vfs_init();
	extern void input_init(void);
	input_init();
	extern void fiq_init(void), watchdog_arm(int on);
	fiq_init();
	if (read_run()) {
		static const char *const dflt[] = { "/nanokern/hello", "from", "nanokern", 0 };
		for (int i = 0; i < 4; i++) argv[i] = dflt[i];
	}
	screen("starting");
	/* the program as it was saved (ckpt.c), else from the beginning */
	if (ckpt_out_path && real_hw()) {
		kprintf("nanokern: no checkpoint on the iPod (it is NanoEmu's)\n");
		ckpt_out_path = NULL;		/* semihosting is the emulator's: never on the iPod */
	}
	if (ckpt_in_path) {
		screen("resuming");
		if (!ckpt_resume(ckpt_in_path)) {
			kprintf("nanokern: %u MB free for the program\n", pages_free_count() / 256);
			watchdog_arm(1);
			idle_loop();
		}
		screen("starting");
	}
	r = exec_program(argv[0], argv, envp);
	if (r) panic("cannot start %s: %s (%d)", argv[0], errstr(r), r);
	kprintf("nanokern: %u MB free for the program\n", pages_free_count() / 256);
	lcd_auto = 1;
	watchdog_arm(1);
	idle_loop();
}
