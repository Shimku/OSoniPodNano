/* SPDX-License-Identifier: MIT */
/*
 * nanokern's vDSO: clock_gettime in the program (see ../vdso.h). Built
 * position independent with no relocations (vdso/build.sh): the data and
 * the timer are at fixed addresses. Anything it cannot answer (other
 * clocks, a tick missed for a second) returns -ENOSYS, and musl then makes
 * the system call.
 */
#include "../vdso.h"

#define ENOSYS 38
#define VD ((const struct vdata *)VDATA_VA)
#define barrier() __asm__ __volatile__("" ::: "memory")

/* the monotonic clock in seconds and µs, or -1 */
static inline int mono(int clk, uint32_t *s, uint32_t *u)
{
	uint32_t q, c0, s0, u0, rs, ru, c, d;

	if (VD->magic != VDATA_MAGIC)
		return -1;
	/* REALTIME, MONOTONIC, MONOTONIC_RAW, REALTIME_COARSE,
	 * MONOTONIC_COARSE, BOOTTIME (the CPU times and the alarms: the
	 * system call) */
	if (clk != 0 && clk != 1 && clk != 4 && clk != 5 && clk != 6 && clk != 7)
		return -1;
	do {
		q = VD->seq;
		barrier();
		c0 = VD->cnt0;
		s0 = VD->sec0;
		u0 = VD->usec0;
		rs = VD->rt_sec;
		ru = VD->rt_usec;
		c = *(volatile const uint32_t *)VD->ctr_va;
		barrier();
	} while ((q & 1) || q != VD->seq);
	d = c - c0;
	if (d >= 1000000u)
		return -1;
	u0 += d;
	if (u0 >= 1000000u) {
		u0 -= 1000000u;
		s0++;
	}
	if (clk == 0 || clk == 5) {
		s0 += rs;
		u0 += ru;
		if (u0 >= 1000000u) {
			u0 -= 1000000u;
			s0++;
		}
	}
	*s = s0;
	*u = u0;
	return 0;
}

struct ts64 { uint32_t sec_lo, sec_hi, nsec_lo, nsec_hi; };
struct ts32 { uint32_t sec, nsec; };

int __vdso_clock_gettime64(int clk, struct ts64 *ts)
{
	uint32_t s, u;

	if (mono(clk, &s, &u))
		return -ENOSYS;
	ts->sec_lo = s;
	ts->sec_hi = 0;
	ts->nsec_lo = u * 1000u;
	ts->nsec_hi = 0;
	return 0;
}

int __vdso_clock_gettime(int clk, struct ts32 *ts)
{
	uint32_t s, u;

	if (mono(clk, &s, &u))
		return -ENOSYS;
	ts->sec = s;
	ts->nsec = u * 1000u;
	return 0;
}
