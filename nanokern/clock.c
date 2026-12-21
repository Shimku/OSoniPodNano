/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * nanokern: the CPU at 684 MHz, the iOS port's own switch (as our Linux
 * port's nano7-cpufreq.c "ios_boost", which Android, webOS and TempleOS
 * use; xnu/pexpert/arm/pe_s5l8740_n31.c n31_boost_cpu_clock(), nfzerox):
 * only from the exact stock state (CPU PLL1 / 2 = 342 MHz, bus dividers
 * 0x00404240, PLL1 0x03000558 locked and on, nothing else fed from PLL1),
 * first the bus dividers /2,/2,/4 -> /4,/4,/8 so the buses keep their
 * rates, then the CPU divider /2 -> /1, each write read back within
 * 200 us; on a failure the old values go back. From iOS's idle clock
 * (133 MHz) it first goes to iOS's busy one (342 MHz).
 */
#include "hw.h"

#define CLKCON	0x3c500000u
#define CPU_CLK	0x00
#define CLK_DIV	0x04
#define PLL1_CON 0x20
#define CLK_LOCK 0x40
#define CLK_EN	0x44

static int clk_wr(uint32_t off, uint32_t val)
{
	REG32(CLKCON + off) = val;
	__asm__ volatile("dsb" ::: "memory");
	for (int i = 0; i < 200; i++) {
		if (REG32(CLKCON + off) == val) return 1;
		udelay(1);
	}
	return 0;
}

void cpu_boost(void)
{
	uint32_t sys = REG32(CLKCON + CPU_CLK);
	/* iOS left the CPU at its idle clock (PLL2 / 2 = 133 MHz): first its
	 * busy one (PLL1 / 2 = 342 MHz), as iOS's own frequency scaling and our
	 * Linux port's cpufreq table do it (only the source and divider bits) */
	if ((sys & 0x300fu) == 0x2001u) {
		if (clk_wr(CPU_CLK, (sys & ~0x300fu) | 0x1001u)) {
			kprintf("clock: CPU 133 -> 342 MHz (iOS's busy clock)\n");
			sys = REG32(CLKCON + CPU_CLK);
		} else {
			clk_wr(CPU_CLK, sys);
		}
	}
	uint32_t div = REG32(CLKCON + CLK_DIV), pll = REG32(CLKCON + PLL1_CON);
	uint32_t en = REG32(CLKCON + CLK_EN), lck = REG32(CLKCON + CLK_LOCK);
	if ((sys & 0x300fu) == 0x1000u) { kprintf("clock: already 684 MHz\n"); return; }
	if ((sys & 0x300fu) != 0x1001u || div != 0x00404240u || pll != 0x03000558u ||
	    (en & 0x30003u) != 0x30003u || (lck & 3u) != 3u) {
		kprintf("clock: 684 MHz skipped, not the stock state (%x %x %x %x %x)\n", sys, div, pll, en, lck);
		return;
	}
	for (uint32_t o = 0x08; o <= 0x1c; o += 4) {
		uint32_t v = REG32(CLKCON + o);
		if ((((v >> 28) & 3u) == 1u && o != 0x1c) || (((v >> 12) & 3u) == 1u)) {
			kprintf("clock: 684 MHz skipped, +%x is fed from PLL1 (%x)\n", o, v);
			return;
		}
	}
	if (clk_wr(CLK_DIV, 0x00424642u) && clk_wr(CPU_CLK, sys & ~0xfu)) {
		kprintf("clock: CPU 342 -> 684 MHz (the iOS port's switch), buses unchanged\n");
		return;
	}
	clk_wr(CPU_CLK, sys);
	clk_wr(CLK_DIV, div);
	kprintf("clock: the 684 MHz switch did not read back: 342 MHz\n");
}
