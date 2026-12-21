/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * nanokern: the serial console (UART3), the microsecond counter, the
 * periodic tick (timer channel B through VIC0, set up as our Linux port and
 * iOS do: mach-nano7/timer.c) and the LCD (mach-nano7/lcd.c's frame).
 */
#include "hw.h"
#include "proc.h"

volatile uint32_t jiffies;

void uart_putc(char c)
{
	uint32_t t0 = now_us();
	while ((REG32(UART3 + 0x18) & (1u << 9)) && now_us() - t0 < 2000u)
		;
	REG32(UART3 + 0x20) = (uint8_t)c;
}

uint32_t now_us(void) { return REG32(TIMER + 0x84); }

void udelay(uint32_t us)
{
	uint32_t t0 = now_us();
	while (now_us() - t0 < us)
		;
}

int real_hw(void) { return REG32(LCD) != 0; }	/* n31_is_real_hw() */

#define CH_B	0x20
#define CON	0x00
#define CMD	0x04
#define DATA0	0x08
#define PRE	0x10
#define CON_RUN	(0x70000 | (1u << 12) | (1u << 6))
#define CON_PEND 0x70000
#define TSTAT	0x118
#define VIC_IRQSTATUS	0x000
#define VIC_INTSELECT	0x00c
#define VIC_INTENABLE	0x010
#define VIC_INTENCLEAR	0x014
#define VIC_SWPRIOMASK	0x024
#define VIC_VECTADDRS	0x100
#define VIC_ADDRESS	0xf00
#define IRQ_TIMER	8

void timer_init(void)
{
	static const uint16_t chans[] = { 0x00, 0x20, 0x40, 0x60, 0xa0, 0xc0, 0xe0, 0x100 };
	uint32_t hz = real_hw() ? 4000000 : 3000000, pre = real_hw() ? 2 : 0;

	REG32(VIC_EDGE + 0x00) = 0;
	REG32(VIC_EDGE + 0x04) = 0;
	REG32(VIC_EDGE + 0x08) = 0xffffffff;
	REG32(VIC_EDGE + 0x0c) = 0xffffffff;
	REG32(VIC0 + VIC_INTENCLEAR) = 0xffffffff;
	REG32(VIC1 + VIC_INTENCLEAR) = 0xffffffff;
	REG32(VIC0 + VIC_INTSELECT) = 0;
	REG32(VIC1 + VIC_INTSELECT) = 0;
	REG32(VIC0 + VIC_SWPRIOMASK) = 0xffff;
	REG32(VIC1 + VIC_SWPRIOMASK) = 0xffff;
	for (int i = 0; i < 32; i++) {
		REG32(VIC0 + VIC_VECTADDRS + i * 4) = i;
		REG32(VIC1 + VIC_VECTADDRS + i * 4) = 32 + i;
	}
	for (unsigned i = 0; i < sizeof(chans) / sizeof(chans[0]); i++) {
		REG32(TIMER + chans[i] + CMD) = 0;
		REG32(TIMER + chans[i] + CON) = i < 4 ? CON_PEND : 0;
	}
	REG32(TIMER + TSTAT) = 0xffffffff;
	/* channel B: periodic, HZ a second */
	REG32(TIMER + CH_B + CMD) = 0;
	REG32(TIMER + CH_B + PRE) = pre;
	REG32(TIMER + CH_B + DATA0) = (hz + HZ / 2) / HZ;
	REG32(TIMER + CH_B + CON) = CON_RUN;
	REG32(TIMER + CH_B + CMD) = 3;
	REG32(VIC0 + VIC_INTENABLE) = 1u << IRQ_TIMER;
}

/* the tick's work */
static void tick_now(void)
{
	jiffies++;
	extern void timer_tick(void);
	timer_tick();
}

/* from start.S, in SVC mode, interrupts off */
void irq_handler(void)
{
	uint32_t n = REG32(VIC0 + VIC_ADDRESS);

	if (n == IRQ_TIMER) {
		uint32_t con = REG32(TIMER + CH_B + CON);
		if (con & CON_PEND) {
			REG32(TIMER + CH_B + CON) = con | CON_PEND;
			tick_now();
		}
	}
	REG32(VIC0 + VIC_ADDRESS) = 0;		/* end of interrupt, as iOS */
}

/*
 * The tick as a FIQ, and a watchdog on the kernel. The kernel runs with
 * interrupts off (only a program and the idle thread's wfi take the tick),
 * so a kernel that loops there, or a program left with interrupts off,
 * stops the tick, and the iPod freezes whole, Home with it (Home is read in
 * the tick). The kernel never masks a FIQ: with the timer's line a FIQ at
 * the VIC (VIC0 INTSELECT, bit 8) each tick comes to fiq_c, even in the
 * kernel's loops, and fiq_c sees whether the kernel still takes ticks
 * (jiffies). After 5 s without one, once the program runs, the kernel is
 * stuck: a red screen says where (kernel_stuck), and Home works there. A
 * CPU that hangs takes no FIQ either: the screen then stays as it was,
 * which says as much. fiq_init keeps the tick an IRQ, as before, if the
 * CPU is in its non-secure state (a FIQ may be a secure monitor's), the
 * monitor takes FIQs (SCR.FIQ) or no FIQ comes in 20 ms.
 */
#define WD_TICKS	5000
int tick_fiq;				/* the tick comes as a FIQ */
volatile uint32_t fiq_count;
volatile int wd_armed;			/* the watchdog counts (the program runs) */
static volatile uint32_t tick_owed, wd_j, wd_f;
void kernel_stuck(uint32_t spsr, uint32_t pc) __attribute__((noreturn));

/* start.S's fiq_entry, in FIQ mode, I and F masked: 1 = take the tick now
 * (a trap of kind 6, proc.c), where interrupts were on */
int fiq_c(uint32_t spsr, uint32_t pc)
{
	uint32_t con = REG32(TIMER + CH_B + CON);
	if (!(con & CON_PEND)) return 0;
	REG32(TIMER + CH_B + CON) = con | CON_PEND;
	fiq_count++;
	uint32_t j = jiffies;
	if (j != wd_j || !wd_armed) { wd_j = j; wd_f = fiq_count; }
	else if (fiq_count - wd_f >= WD_TICKS) kernel_stuck(spsr, pc);
	if (spsr & 0x80) { tick_owed = 1; return 0; }
	return 1;
}

/* the trap of kind 6 (proc.c) */
void tick_fiq_run(void)
{
	tick_owed = 0;
	tick_now();
}

/* a tick that came while the kernel had interrupts off: taken where the
 * IRQ would have been (proc.c, on the way back to the program; sched.c,
 * the idle thread) */
void tick_owed_run(void)
{
	if (!tick_owed) return;
	tick_owed = 0;
	tick_now();
}

void fiq_init(void)
{
	extern volatile uint32_t probe_pc;
	extern volatile int probe_failed;
	uint32_t scr = 0, tmp;
	/* SCR: readable in the secure state only (else an undefined
	 * instruction, which proc.c's trap steps over for this probe) */
	probe_failed = 0;
	__asm__ volatile("adr %1, 1f\n\tstr %1, [%2]\n1:\tmrc p15, 0, %0, c1, c1, 0" : "+r"(scr), "=&r"(tmp) : "r"(&probe_pc) : "memory");
	probe_pc = 0;
	if (probe_failed) { kprintf("fiq: the CPU is non-secure, the tick stays an IRQ\n"); return; }
	if (scr & 4) { kprintf("fiq: the monitor takes FIQs (scr %x), the tick stays an IRQ\n", scr); return; }
	REG32(VIC0 + VIC_INTSELECT) = 1u << IRQ_TIMER;
	uint32_t c0 = fiq_count, t0 = now_us();
	__asm__ volatile("cpsie f" ::: "memory");
	while (fiq_count == c0 && now_us() - t0 < 20000)
		;
	if (fiq_count == c0) {
		__asm__ volatile("cpsid f" ::: "memory");
		REG32(VIC0 + VIC_INTSELECT) = 0;
		kprintf("fiq: none came (scr %x), the tick stays an IRQ\n", scr);
		return;
	}
	tick_fiq = 1;
	kprintf("fiq: the tick is a FIQ, a watchdog on it (scr %x)\n", scr);
}

/* the program runs: from now a kernel that stops taking ticks is stuck
 * (ckpt.c's save in NanoEmu, long with interrupts off, turns it off) */
void watchdog_arm(int on)
{
	extern uint32_t stuck_test_s;
	extern uint64_t stuck_test_at;
	wd_j = jiffies; wd_f = fiq_count;
	wd_armed = on;
	if (on && stuck_test_s) stuck_test_at = now64() + (uint64_t)stuck_test_s * 1000000u;
}

/* fiq_c's: the kernel took no tick for WD_TICKS of them. In FIQ mode, on
 * its stack: where it stopped, then the stop screen (kmain.c's panic) */
void kernel_stuck(uint32_t spsr, uint32_t pc)
{
	extern char _start[], __text_end[];
	void banked_sp_lr(uint32_t mode, uint32_t out[2]);
	uint32_t mode = spsr & 0x1f, r[2] = { 0, 0 };
	if (mode != 0x11) banked_sp_lr(mode == 0x10 ? 0x1f : mode, r);
	kprintf("watchdog: no tick for %u ms: stopped at %x, mode %x (cpsr %x), lr %x, sp %x, thread %d\n",
		WD_TICKS, pc, mode, spsr, r[1], r[0], current ? current->tid : -1);
	/* return addresses on the stopped kernel's stack: where it came from */
	char b[160];
	int k = 0, n = 0;
	uint32_t sp = r[0] & ~3u, lo = (uint32_t)_start, hi = (uint32_t)__text_end;
	if (mode != 0x10 && sp >= RAM_BASE && sp < RAM_BASE + 0x04000000u)
		for (uint32_t a = sp; a < sp + 1024 && a < RAM_BASE + 0x04000000u && n < 12; a += 4) {
			uint32_t v = *(volatile uint32_t *)a;
			if (v >= lo && v < hi) { k += ksnprintf(b + k, sizeof(b) - k, " %x", v); n++; }
		}
	b[k] = 0;
	kprintf("watchdog: on its stack:%s\n", n ? b : " nothing of the kernel's");
	extern void input_panic_reinit(void);
	input_panic_reinit();
	panic("no tick for %u s: stopped at %x, lr %x, mode %x, thread %d (the log has more)",
	      WD_TICKS / 1000, pc, r[1], mode, current ? current->tid : -1);
}

/* ---- the LCD: one frame from the framebuffer to the panel ---- */
static void dsi_wait(uint32_t mask)
{
	uint32_t t0 = now_us();
	while ((REG32(DSI_HOST + 0x44) & mask) != mask && now_us() - t0 < 20000)
		;
}

static void dsi_long(uint32_t w0, uint32_t w1)
{
	REG32(DSI_HOST + 0x10) &= ~(1u << 28);
	REG32(DSI_HOST + 0x38) = w0;
	REG32(DSI_HOST + 0x38) = w1;
	REG32(DSI_HOST + 0x34) = 0x00000529;	/* DCS long write, 5 bytes */
	dsi_wait(0x500000);
}

void lcd_frame(void)
{
	uint32_t t0 = now_us();

	while ((REG32(DSI_BRIDGE + 0x8c) & 3) && now_us() - t0 < 30000)
		;
	if (REG32(DSI_BRIDGE + 0x8c) & 3)
		REG32(DSI_BRIDGE + 0x80) = 0;
	__asm__ volatile("dsb" ::: "memory");
	REG32(LCD + 0x20) = 0x002107ff;		/* 32-bit, opaque */
	REG32(LCD + 0x24) = FB_PA;
	REG32(LCD + 0x28) = FB_W;
	REG32(LCD + 0x2c) = 0;
	REG32(LCD + 0x30) = FB_W << 16 | FB_H;
	REG32(LCD + 0x34) = 0;
	REG32(LCD + 0x04) = (REG32(LCD + 0x04) & ~0x20u) | 0x10;
	REG32(DSI_BRIDGE + 0x80) = 1;
	dsi_long(0x0000002a, 0x000000ef);	/* columns 0..239 */
	dsi_long(0x0100002b, 0x000000af);	/* rows 0..431 */
	REG32(DSI_HOST + 0x34) = 0x00002c05;	/* memory write start */
	dsi_wait(0x400000);
	udelay(20000);				/* the panel reads the frame */
	REG32(DSI_BRIDGE + 0x80) = 0;
}

#include "../build/font8x8.h"

void fb_fill(uint32_t rgb)
{
	volatile uint32_t *fb = (volatile uint32_t *)FB_PA;
	for (int i = 0; i < FB_W * FB_H; i++)
		fb[i] = 0xff000000u | rgb;
}

/* text in the sideways view (the iPod on its side, Home on the right):
 * view (x, y), 432 x 240, is panel (239 - y, x) */
void fb_text(int x, int y, const char *s, uint32_t fg, uint32_t bg, int scale)
{
	volatile uint32_t *fb = (volatile uint32_t *)FB_PA;
	for (; *s; s++, x += 8 * scale) {
		const unsigned char *g = font8x8 + (unsigned char)*s * 8;
		for (int r = 0; r < 8 * scale; r++)
			for (int c = 0; c < 8 * scale; c++) {
				int vx = x + c, vy = y + r;
				if (vx < 0 || vx >= FB_H || vy < 0 || vy >= FB_W)
					continue;
				int on = g[r / scale] & (0x80 >> (c / scale));
				fb[vx * FB_W + (FB_W - 1 - vy)] = 0xff000000u | (on ? fg : bg);
			}
	}
}

/*
 * The panel refresh while a program runs, from the 1 kHz tick and without
 * waiting: a frame starts when the bridge is idle and 33 ms have passed
 * since the last (30 a second), and the bridge is released 20 ms after the
 * start, when the panel has read it (lcd.c in our Linux port waits the
 * same 20 ms by sleeping).
 */
int lcd_auto;
static int lcd_busy;
static uint32_t lcd_started;

void lcd_tick(void)
{
	uint32_t now = now_us();
	if (!lcd_auto) return;
	if (lcd_busy) {
		if (now - lcd_started >= 20000) {
			REG32(DSI_BRIDGE + 0x80) = 0;
			lcd_busy = 0;
		}
		return;
	}
	if (now - lcd_started < 33000 || (REG32(DSI_BRIDGE + 0x8c) & 3))
		return;
	__asm__ volatile("dsb" ::: "memory");
	REG32(LCD + 0x20) = 0x002107ff;
	REG32(LCD + 0x24) = FB_PA;
	REG32(LCD + 0x28) = FB_W;
	REG32(LCD + 0x2c) = 0;
	REG32(LCD + 0x30) = FB_W << 16 | FB_H;
	REG32(LCD + 0x34) = 0;
	REG32(LCD + 0x04) = (REG32(LCD + 0x04) & ~0x20u) | 0x10;
	REG32(DSI_BRIDGE + 0x80) = 1;
	dsi_long(0x0000002a, 0x000000ef);
	dsi_long(0x0100002b, 0x000000af);
	REG32(DSI_HOST + 0x34) = 0x00002c05;
	dsi_wait(0x400000);
	lcd_started = now;
	lcd_busy = 1;
}
