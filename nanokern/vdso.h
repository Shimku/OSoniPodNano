/* SPDX-License-Identifier: MIT */
/*
 * The program's clock without a system call: three pages at the top of its
 * memory, as Linux's vDSO. QEMU asks for the time tens of thousands of
 * times a second (each PowerPC timebase read is one), and each was a trap
 * into the kernel with two 64-bit divisions. musl finds the functions
 * through AT_SYSINFO_EHDR:
 *   VDSO_VA          the code, a small shared object (vdso/vdso.c)
 *   VDSO_VA + 4 KB   what the kernel writes every tick (struct vdata)
 *   VDSO_VA + 8 KB   the timer's registers, read only (+0x84 counts µs)
 */
#ifndef NK_VDSO_H
#define NK_VDSO_H

#include <stdint.h>

#define VDSO_VA		0x377fd000u
#define VDATA_VA	(VDSO_VA + 0x1000u)
#define VTIMER_VA	(VDSO_VA + 0x2000u)
#define VDSO_PAGES	3
#define VDATA_MAGIC	0x4e4b5644u	/* "NKVD" */

struct vdata {
	volatile uint32_t seq;		/* odd while the kernel writes */
	uint32_t cnt0;			/* the µs counter at the last tick */
	uint32_t sec0, usec0;		/* the monotonic clock then */
	uint32_t rt_sec, rt_usec;	/* the real time minus the monotonic clock */
	uint32_t ctr_va;		/* where the counter reads in the program */
	uint32_t magic;
};

#ifdef NK_KERNEL
void vdso_init(void);
void vdso_tick(uint64_t now_us, uint32_t counter);
int vdso_page(uint32_t off, uint32_t *pa, int *prot);
#endif

#endif
