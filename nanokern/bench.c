/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * nanokern: how fast this iPod's memory is, at each start (about a fifth of
 * a second), in the log and the load readout. NanoEmu counts instructions
 * and charges nothing for a cache miss; on the iPod QEMU runs 3 to 8 times
 * slower than NanoEmu suggests, and these say how much of that is memory:
 *  - the time of one load that misses, following a chain through 16 KB
 *    (the L1 cache), 256 KB and 8 MB (RAM), one load per 32-byte line in a
 *    random order (no prefetch helps);
 *  - reading and copying 2 MB (bandwidth);
 *  - a loop of plain instructions (the clock).
 * The kernel's own mapping of RAM is in 1 MB sections, so there are no TLB
 * misses in these: what the program sees on top of them is its 4 KB pages.
 */
#include "hw.h"
#include "lib.h"
#include "mmu.h"

char bench_note[64];

static uint32_t rnd(uint32_t *x) { *x ^= *x << 13; *x ^= *x >> 17; *x ^= *x << 5; return *x; }

/* ns per load: a random cycle through n bytes, one step per line */
static uint32_t chase(uint32_t *buf, uint32_t bytes)
{
	uint32_t lines = bytes / 32, x = 0x9e3779b9u;
	/* Sattolo's shuffle of the lines: one cycle through all of them */
	uint32_t *next = buf;
	for (uint32_t i = 0; i < lines; i++) next[i * 8] = i;
	for (uint32_t i = lines - 1; i > 0; i--) {
		uint32_t j = rnd(&x) % i, t = next[i * 8];
		next[i * 8] = next[j * 8]; next[j * 8] = t;
	}
	for (uint32_t i = 0; i < lines; i++) next[i * 8] = (uint32_t)&buf[next[i * 8] * 8];
	uint32_t steps = lines < 65536 ? 65536 : lines, *p = buf;
	for (uint32_t i = 0; i < lines; i++) p = (uint32_t *)*p;	/* once through: the caches as they settle */
	uint32_t t0 = now_us();
	for (uint32_t i = 0; i < steps; i += 4) {
		p = (uint32_t *)*p; p = (uint32_t *)*p; p = (uint32_t *)*p; p = (uint32_t *)*p;
	}
	uint32_t us = now_us() - t0;
	__asm__ volatile("" :: "r"(p));
	return (uint32_t)((uint64_t)us * 1000u / steps);
}

void bench_run(void)
{
	const uint32_t mb = 8;
	uint32_t pa = pages_alloc_contig(mb * 256, PAGE_SIZE);
	if (!pa) { kprintf("bench: no 8 MB free\n"); return; }
	uint32_t *b = (uint32_t *)pa;
	uint32_t l1 = chase(b, 16 << 10), l2 = chase(b, 256 << 10), ram = chase(b, mb << 20);
	/* 2 MB read, and copied */
	volatile uint32_t sink = 0;
	uint32_t t0 = now_us(), s = 0;
	for (uint32_t i = 0; i < (2u << 20) / 4; i += 8) s += b[i] + b[i + 1] + b[i + 2] + b[i + 3] + b[i + 4] + b[i + 5] + b[i + 6] + b[i + 7];
	sink = s;
	uint32_t rd = now_us() - t0;
	t0 = now_us();
	memcpy(b + (4u << 20) / 4, b, 2u << 20);
	uint32_t cp = now_us() - t0;
	/* the clock: 2 million turns of a 4-instruction loop (add, add, compare,
	 * branch), one instruction a clock on the Cortex-A5 */
	t0 = now_us();
	uint32_t a = 1;
	for (uint32_t i = 0; i < 2000000u; i++) { __asm__ volatile("add %0, %0, %1" : "+r"(a) : "r"(i)); }
	uint32_t loop = now_us() - t0;
	sink = a;
	(void)sink;
	for (uint32_t k = 0; k < mb * 256; k++) page_free(pa + k * PAGE_SIZE);
	uint32_t rd_mb = rd ? (uint32_t)((2ull << 20) * 1000000u / rd >> 20) : 0;
	uint32_t cp_mb = cp ? (uint32_t)((2ull << 20) * 1000000u / cp >> 20) : 0;
	uint32_t mhz = loop ? (uint32_t)(8000000ull / loop) : 0;
	/* two lines the screen shows whole (it cuts them at 50) */
	kprintf("bench: a load from 16K %u, 256K %u, 8M %u ns\n", l1, l2, ram);
	kprintf("bench: read %u, copy %u MB/s, loop %u MHz\n", rd_mb, cp_mb, mhz);
	ksnprintf(bench_note, sizeof(bench_note), "RAM %u ns, %u MB/s, %u MHz", ram, rd_mb, mhz);
}
