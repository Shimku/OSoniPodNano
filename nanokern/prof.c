/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * nanokern: where the program's time goes ("nanokern prof" in run.txt).
 * The 1 kHz tick samples the program counter it interrupted: in 256-byte
 * buckets over the program's own code (llvm-symbolizer names them against
 * the unstripped binary), else "other" (QEMU's translated code, mostly).
 * Time in the kernel for the program is counted by cause: system calls,
 * page faults (file, zero, compressed), interrupts. Each minute the log
 * gets the shares and the 150 busiest buckets ("prof: 0xADDR N"). And
 * every 10 s, for the load readout on the iPod (/proc/nanokern/prof, where
 * no log can be read): the shares of QEMU's own code and of its translated
 * code (the Mac's) in all ticks, and its six busiest buckets, by number
 * from the start of its code (hex) and share ("prof: QEMU 41%, Mac code
 * 27%; 3f1a 8.2 ..."; tests/profsum.py names them).
 */
#include "hw.h"
#include "lib.h"
#include "proc.h"

int prof_on;
uint32_t prof_lo, prof_hi;
static uint16_t *hist;
static uint32_t nb, total, other, idle_s;
uint64_t prof_kernel_us[6];		/* by trap kind: 1 IRQ, 2 SVC, 3 data abort, 4 prefetch abort */
/* "nanokern prof-lr LO HI": for samples in LO..HI (a function such as
 * memset) the caller's address is counted too, to see who calls it */
uint32_t prof_lr_lo, prof_lr_hi;
static uint16_t *lrhist;
static uint32_t lrn;
static uint16_t *whist;			/* the last 10 s (prof_window) */
static uint32_t wq, wjit, wall;
char prof_last[128];

void prof_init(uint32_t lo, uint32_t hi)
{
	prof_lo = lo; prof_hi = hi;
	nb = (hi - lo + 255) / 256;
	hist = kzalloc(nb * 2);
	prof_on = hist != NULL;
	if (prof_lr_hi) lrhist = kzalloc(nb * 2);
	whist = kzalloc(nb * 2);
	if (!whist) prof_on = 0;
	kprintf("prof: %s, code %x-%x\n", prof_on ? "on" : "no memory", lo, hi);
}

void prof_sample_lr(uint32_t pc, uint32_t lr)
{
	if (!lrhist || pc < prof_lr_lo || pc >= prof_lr_hi) return;
	if (lr >= prof_lo && lr < prof_hi) {
		uint32_t i = (lr - prof_lo) >> 8;
		if (lrhist[i] < 0xffff) lrhist[i]++;
		lrn++;
	}
}

#define JIT_RING 4096
extern uint32_t jit_ring[JIT_RING], jit_w;

void prof_sample(uint32_t pc, int user)
{
	if (!prof_on) return;
	wall++;
	if (!user) { idle_s++; return; }
	total++;
	if (pc >= prof_lo && pc < prof_hi) {
		uint32_t i = (pc - prof_lo) >> 8;
		if (hist[i] < 0xffff) hist[i]++;
		if (whist[i] < 0xffff) whist[i]++;
		wq++;
	} else {
		other++;
		wjit++;
		jit_ring[jit_w++ % JIT_RING] = pc;
	}
}

/* the samples outside the program's own code (its translated code: QEMU's
 * TCG), for the program to name (/proc/nanokern/jitpcs, read in order) */
uint32_t jit_ring[JIT_RING], jit_w;

void prof_dump(void)
{
	if (!prof_on || !total) return;
	if (real_hw()) {
		/* on the iPod no one reads the log: the readout's 10 s
		 * (prof_window) is all, and 150 lines a minute cost its CPU */
		memset(hist, 0, nb * 2);
		if (lrhist) memset(lrhist, 0, nb * 2);
		total = other = idle_s = lrn = 0;
		for (int i = 0; i < 6; i++) prof_kernel_us[i] = 0;
		return;
	}
	kprintf("prof: %u samples in the program (%u%% outside its code), %u idle; kernel ms: svc %u, data faults %u, code faults %u, irq %u\n",
		total, other * 100 / total, idle_s, (uint32_t)(prof_kernel_us[2] / 1000), (uint32_t)(prof_kernel_us[3] / 1000),
		(uint32_t)(prof_kernel_us[4] / 1000), (uint32_t)(prof_kernel_us[1] / 1000));
	for (int k = 0; k < 150; k++) {
		uint32_t best = 0, bi = 0;
		for (uint32_t i = 0; i < nb; i++) if (hist[i] > best) { best = hist[i]; bi = i; }
		if (!best) break;
		kprintf("prof: 0x%x %u\n", prof_lo + bi * 256 + 128, best);
		hist[bi] = 0;
	}
	if (lrhist && lrn) {
		kprintf("prof: callers of %x-%x (%u samples):\n", prof_lr_lo, prof_lr_hi, lrn);
		for (int k = 0; k < 12; k++) {
			uint32_t best = 0, bi = 0;
			for (uint32_t i = 0; i < nb; i++) if (lrhist[i] > best) { best = lrhist[i]; bi = i; }
			if (!best) break;
			kprintf("prof: lr 0x%x %u\n", prof_lo + bi * 256 + 128, best);
			lrhist[bi] = 0;
		}
		memset(lrhist, 0, nb * 2);
		lrn = 0;
	}
	memset(hist, 0, nb * 2);
	total = other = idle_s = 0;
	for (int i = 0; i < 6; i++) prof_kernel_us[i] = 0;
}

/* the last 10 s for the load readout (stats(), sched.c) */
void prof_window(void)
{
	if (!prof_on || !wall) return;
	int k = ksnprintf(prof_last, sizeof(prof_last), "prof: QEMU %u%%, Mac code %u%%;", wq * 100 / wall, wjit * 100 / wall);
	for (int n = 0; n < 6 && k < (int)sizeof(prof_last) - 14; n++) {
		uint32_t best = 0, bi = 0;
		for (uint32_t i = 0; i < nb; i++) if (whist[i] > best) { best = whist[i]; bi = i; }
		if (!best) break;
		uint32_t pm = best * 1000 / wall;
		k += ksnprintf(prof_last + k, sizeof(prof_last) - k, " %x %u.%u", bi, pm / 10, pm % 10);
		whist[bi] = 0;
	}
	memset(whist, 0, nb * 2);
	wq = wjit = wall = 0;
}

