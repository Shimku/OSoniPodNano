/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * nanokern: the iPod's touch screen and buttons, as /dev/input/event0 and
 * event1 (Linux input events, the names nano-display.c looks for), polled
 * from the tick; the clock from the PMU; holding Home restarts the iPod.
 *
 * Touch: the SPI2 controller through iOSOniPodNano's transport
 * (n31_touch_transport.c, MIT, copied in at build time, as our Linux port's
 * touch.c uses it), every 10 ms, one contact in screen pixels.
 * Buttons: as our Linux port's buttons.c (nanort's sequence, after the iOS
 * kernel's N31PMU.cpp), every 20 ms: Home, Power and Play from the PMU on
 * I2C1 (slave 0x73, register 7 bits 4 and 5, register 8 bit 1), Volume
 * +/- from GPIO 0x3cf000a4 bits 0 and 1 (active low). Holding Home for
 * 2 seconds restarts the iPod through the watchdog (0x00100000 to
 * 0x3c800000, n31_wdt_reboot()), whatever the program is doing: the way
 * back to the iPod software.
 * The clock: the PMU's 1 Hz counter (0x40-0x43) plus the offset the iPod
 * software keeps (0x74-0x77) is Unix time; only read.
 */
#include "hw.h"
#include "lib.h"
#include "proc.h"
#include "vfs.h"
#include "IOS7LeoTouchTransport.h"

#define EV_SYN 0
#define EV_KEY 1
#define EV_ABS 3
#define BTN_TOUCH 0x14a

/* ---- touch ---- */
static const uint32_t touch_base[LEO_TOUCH_REGIONS] = { 0x3d200000, 0x3c500000, 0x3cf00000, 0x39700000 };
static LeoTouchState ts;
static int touch_ok, touch_down;
int touch_log = 1;	/* each finger down and up in the log (tests) */

static uint32_t t_read(void *c, uint32_t r, uint32_t o) { return REG32(touch_base[r & 3] + o); }
static void t_write(void *c, uint32_t r, uint32_t o, uint32_t v) { REG32(touch_base[r & 3] + o) = v; }
static uint64_t t_now(void *c) { return now64() * 1000u; }
static int t_delay(void *c, uint32_t us) { udelay(us); return 0; }

static void touch_poll(void)
{
	LeoTouchReport r;
	for (int n = 0; n < 4 && leo_touch_transport_poll(&ts, &r) == 1; n++) {
		if (r.down) {
			input_event(INPUT_TOUCH, EV_ABS, 0, r.x);
			input_event(INPUT_TOUCH, EV_ABS, 1, r.y);
		}
		if (r.down != touch_down) {
			input_event(INPUT_TOUCH, EV_KEY, BTN_TOUCH, r.down);
			if (touch_log) kprintf("touch: %s at %u,%u (%u ms)\n", r.down ? "down" : "up", r.x, r.y, (uint32_t)(now64() / 1000));
		}
		input_event(INPUT_TOUCH, EV_SYN, 0, 0);
		touch_down = r.down;
	}
}

/* ---- the PMU on I2C1 ---- */
#define I2C1 0x3c900000u
#define CLKCON 0x3c500000u
#define GPIO 0x3cf00000u
#define PMU_ADDR 0x73
#define BYTE_DONE 0x100
#define STOP_DONE 0x2000

static uint32_t r32(uint32_t o) { __asm__ volatile("dsb" ::: "memory"); uint32_t v = REG32(I2C1 + o); __asm__ volatile("dsb" ::: "memory"); return v; }
static void w32(uint32_t o, uint32_t v) { REG32(I2C1 + o) = v; __asm__ volatile("dsb" ::: "memory"); }
static uint32_t stops_lost;

static void i2c1_init(void)
{
	REG32(CLKCON + 0x4c) &= ~0x40u;
	REG32(CLKCON + 0x6c) &= ~0x1000u;
	w32(0x08, 0x40); w32(0x14, 1); w32(0x18, 0); w32(0x04, 0x80);
	w32(0x00, 0); w32(0x04, 0); w32(0x0c, 0x40); w32(0x00, 0x181);
	w32(0x04, 0x10); w32(0x28, 0);
	w32(0x20, BYTE_DONE | STOP_DONE);
}

static int byte_done(void)
{
	uint32_t t0 = now_us();
	while (now_us() - t0 < 5000)
		if ((r32(0x20) & BYTE_DONE) || !(r32(0x04) & 0x20)) return 1;
	return 0;
}

static void resume_ack(uint32_t ack)
{
	w32(0x00, (r32(0x00) & ~0x90u) | ack);
	w32(0x20, BYTE_DONE);
	w32(0x00, r32(0x00));
}

static void i2c_stop(uint32_t mode)
{
	uint32_t tries = stops_lost >= 4 ? 1 : 10;
	int done = 0;
	w32(0x20, STOP_DONE);
	w32(0x00, r32(0x00) | 0x2000);
	while (tries-- && !done) {
		w32(0x04, mode);
		resume_ack(0x80);
		uint32_t t0 = now_us();
		while (now_us() - t0 < 1000)
			if ((r32(0x20) & STOP_DONE) || !(r32(0x04) & 0x20)) { done = 1; break; }
	}
	if (!done) { stops_lost++; i2c1_init(); return; }
	stops_lost = 0;
	w32(0x00, r32(0x00) & ~0x2010u);
	w32(0x20, BYTE_DONE | STOP_DONE);
	w32(0x00, r32(0x00));
}

static int i2c_start(uint32_t mode, uint8_t addr8)
{
	udelay(30);
	uint32_t t0 = now_us();
	while ((r32(0x04) & 0x20) && now_us() - t0 < 1000)
		;
	w32(0x20, BYTE_DONE | STOP_DONE);
	w32(0x00, 0x181);
	w32(0x04, mode);
	w32(0x0c, addr8);
	w32(0x04, mode | 0x20);
	if (!byte_done()) return 0;
	return (r32(0x04) & 1) == 0;
}

static int pmu_read(uint8_t reg, uint8_t *out, uint32_t len)
{
	for (int attempt = 0; attempt < 2; attempt++) {
		int ok = 1;
		if (!i2c_start(0xd0, PMU_ADDR << 1)) { i2c_stop(0xd0); continue; }
		w32(0x0c, reg);
		resume_ack(0x80);
		if (!byte_done() || (r32(0x04) & 1)) { i2c_stop(0xd0); continue; }
		i2c_stop(0xd0);
		if (!i2c_start(0x90, (PMU_ADDR << 1) | 1)) { i2c_stop(0x90); continue; }
		for (uint32_t i = 0; i < len; i++) {
			resume_ack(i + 1 < len ? 0x80 : 0x00);
			if (!byte_done()) { ok = 0; break; }
			out[i] = r32(0x0c) & 0xff;
		}
		i2c_stop(0x90);
		if (ok) return 1;
	}
	return 0;
}

static int pmu_write(uint8_t reg, uint8_t val)
{
	if (!i2c_start(0xd0, PMU_ADDR << 1)) { i2c_stop(0xd0); return 0; }
	w32(0x0c, reg);
	resume_ack(0x80);
	if (!byte_done() || (r32(0x04) & 1)) { i2c_stop(0xd0); return 0; }
	w32(0x0c, val);
	resume_ack(0x80);
	int ok = byte_done() && !(r32(0x04) & 1);
	i2c_stop(0xd0);
	return ok;
}

/* ---- buttons ---- */
static const uint16_t keycode[5] = { 102, 116, 164, 115, 114 };	/* HOME, POWER, PLAYPAUSE, VOLUMEUP, VOLUMEDOWN */
static uint8_t r7_idle = 0x30, r8_idle = 0x02;
static uint32_t pmu_now, pending, pending_cnt, reported, garbled_run;
static uint64_t home_since;

void restart_ipod(void)
{
	__asm__ volatile("cpsid if" ::: "memory");
	kprintf("nanokern: restarting the iPod\n");
	REG32(WDT) = 0x00100000;
	__asm__ volatile("dsb" ::: "memory");
	for (;;) __asm__ volatile("wfi");
}

/*
 * Both Volume buttons held (they are GPIO, no PMU needed): after 1 s the
 * kernel's own figures over the bottom of the picture, drawn here each
 * 250 ms while they are held, so a Mac that stopped drawing can still say
 * whether the kernel runs and what each of QEMU's threads was doing; after
 * 4 s the iPod restarts, as Home's 2 s do (if the PMU, which reads Home,
 * stopped answering, this still works).
 */
static uint32_t pmu_ok, pmu_fail, pmu_fail_run, pmu_reinits;
static uint64_t vols_since, vols_drawn;

static void kernel_figures(void)
{
	extern volatile uint32_t fiq_count;
	extern int tick_fiq;
	extern char stats_last[];
	int sched_threads_text(char lines[][56], int max);
	char l[16][56];
	int n = 0;
	ksnprintf(l[n++], 56, "nanokern runs: %u s, tick %u, fiq %u%s", (uint32_t)(now64() / 1000000u), jiffies,
		  fiq_count, tick_fiq ? "" : " (off)");
	ksnprintf(l[n++], 56, "PMU reads %u ok, %u failed (%u now), %u resets", pmu_ok, pmu_fail, pmu_fail_run, pmu_reinits);
	for (const char *q = stats_last; *q && n < 5; n++) {
		int k = 0;
		while (*q && k < 53) l[n][k++] = *q++;
		l[n][k] = 0;
	}
	n += sched_threads_text(l + n, 15 - n);
	ksnprintf(l[n++], 56, "Both Volume buttons 4 s: restart the iPod");
	/* at the bottom: QEMU's own load readout (Volume -) is at the top */
	for (int i = 0; i < n; i++) {
		int k = (int)strlen(l[i]);
		while (k < 54) l[i][k++] = ' ';
		l[i][k] = 0;
		fb_text(0, 240 - (n - i) * 10, l[i], 0xffff60, 0x000000, 1);
	}
}

static void buttons_poll(void)
{
	uint32_t cur = 0, v = REG32(GPIO + 0xa4);
	uint8_t r[2], ev3;
	if (!(v & 1)) cur |= 1u << 3;
	if (!(v & 2)) cur |= 1u << 4;
	if ((cur & 0x18) == 0x18) {
		uint64_t now = now64();
		if (!vols_since) vols_since = now ? now : 1;
		else if (now - vols_since >= 4000000) restart_ipod();
		else if (now - vols_since >= 1000000 && now - vols_drawn >= 250000) { kernel_figures(); vols_drawn = now; }
	} else {
		vols_since = 0;
	}
	int ok = pmu_read(7, r, 2);
	if (ok) { pmu_ok++; pmu_fail_run = 0; }
	else if (pmu_fail++, ++pmu_fail_run >= 50) {
		/* a second without an answer: the I2C controller from the start */
		i2c1_init();
		pmu_fail_run = 0;
		pmu_reinits++;
	}
	if (ok && (((r[0] ^ r7_idle) & ~0x38u) || ((r[1] ^ r8_idle) & ~0x02u))) {
		/* a garbled read (see buttons.c): dropped; one that lasts is new idle */
		ok = 0;
		pending_cnt = 0;
		if (++garbled_run >= 25) {
			r7_idle = (r7_idle & 0x38u) | (r[0] & ~0x38u);
			r8_idle = (r8_idle & 0x02u) | (r[1] & ~0x02u);
			garbled_run = 0;
		}
	} else if (ok) {
		garbled_run = 0;
	}
	if (ok) {
		uint32_t next = 0;
		if ((r[0] ^ r7_idle) & 0x10) next |= 1u << 0;
		if ((r[0] ^ r7_idle) & 0x20) next |= 1u << 1;
		if ((r[1] ^ r8_idle) & 0x02) next |= 1u << 2;
		if (next == pending) pending_cnt++;
		else { pending = next; pending_cnt = 1; }
		if (pending_cnt >= 2 && next != pmu_now) {
			if (pmu_read(3, &ev3, 1) && ev3) pmu_write(3, ev3);	/* acknowledged, as iOS does */
			pmu_now = next;
		}
	}
	cur |= pmu_now;
	uint32_t changed = cur ^ reported;
	for (int i = 0; i < 5; i++)
		if (changed & (1u << i)) input_event(INPUT_BUTTONS, EV_KEY, keycode[i], !!(cur & (1u << i)));
	if (changed) input_event(INPUT_BUTTONS, EV_SYN, 0, 0);
	reported = cur;
	if (cur & 1) {
		uint64_t now = now64();
		if (!home_since) home_since = now ? now : 1;
		else if (now - home_since >= 2000000) restart_ipod();
	} else {
		home_since = 0;
	}
}

/* from the stop screen (interrupts off): holding Home still restarts */
static int i2c_ready;
/* the watchdog's stop screen (dev.c): the kernel may have stopped in the
 * middle of an I2C transfer, so the controller from the start */
void input_panic_reinit(void) { i2c_ready = 0; }
void input_panic_poll(void)
{
	if (!i2c_ready) { i2c1_init(); i2c_ready = 1; }
	buttons_poll();
}

/* ---- the clock ---- */
static uint64_t rtc_offset;
uint64_t realtime_offset_us(void) { return rtc_offset; }
void rtc_shift(int64_t d) { rtc_offset -= (uint64_t)d; }	/* the program's clock moved by d (sched.c) */

void input_init(void)
{
	rtc_offset = 1798761600ull * 1000000ull;	/* 1 Jan 2027 if the PMU has no time */
	i2c1_init();
	i2c_ready = 1;
	uint8_t r[2], prev[2] = { 0xff, 0xff };
	int good = 0;
	for (int i = 0; i < 6 && !good; i++) {
		if (!pmu_read(7, r, 2)) continue;
		if (r[0] == prev[0] && r[1] == prev[1] && (r[0] & 0x30) == 0x30 && (r[1] & 0x02) == 0x02) good = 1;
		prev[0] = r[0]; prev[1] = r[1];
		udelay(2000);
	}
	if (good) { r7_idle = r[0]; r8_idle = r[1]; }
	static const uint8_t regs[8] = { 0x40, 0x41, 0x42, 0x43, 0x74, 0x75, 0x76, 0x77 };
	uint8_t c[8];
	int clk = 1;
	for (int i = 0; i < 8 && clk; i++) clk = pmu_read(regs[i], &c[i], 1);
	if (clk) {
		uint32_t cnt = c[0] | c[1] << 8 | c[2] << 16 | (uint32_t)c[3] << 24;
		uint32_t off = c[4] | c[5] << 8 | c[6] << 16 | (uint32_t)c[7] << 24;
		uint32_t t = cnt + off;
		if (t >= 1500000000u) rtc_offset = (uint64_t)t * 1000000u - now64();
		kprintf("input: buttons (idle %x %x), clock %u from the PMU\n", r7_idle, r8_idle, t);
	} else {
		kprintf("input: buttons (idle %x %x), no clock from the PMU\n", r7_idle, r8_idle);
	}
	LeoTouchIO io = { 0 };
	io.read = t_read; io.write = t_write; io.now_ns = t_now; io.delay_us = t_delay;
	int ret = leo_touch_transport_init(&ts, &io);
	touch_ok = !ret;
	kprintf("input: touch screen %s (%d)\n", touch_ok ? "ready" : "did not start", ret);
}

/* from the tick */
void input_tick(void)
{
	static uint32_t n;
	n++;
	if (touch_ok && n % 10 == 0) touch_poll();
	if (n % 20 == 5) buttons_poll();
}
