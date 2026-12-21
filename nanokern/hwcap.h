/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * nanokern: AT_HWCAP from the CPU's two VFP feature registers, as Linux
 * reads them (has), what a program is told (told), and whether a program
 * saved where it was told one thing can run on here (fits). The iPod's
 * CPU is a Cortex-A5 r0p0 (MIDR 410fc050) with NEON, VFPv4 and 32 D
 * registers (MVFR 10110222 11111111). A program is told VFPv3 with 16 D
 * registers only, not NEON: Arm's errata notice for the A5 r0 (ARM-EPM-
 * 025157) has 741950, "Data hazards between non-NEON FP and certain NEON
 * instructions can deadlock the processor", in r0p0, with no workaround.
 * A build that used NEON froze the iPod whole (Home dead) within
 * minutes; without it, it did not. Nor VFPv4: its fused
 * multiply-accumulate can be wrongly rounded or signed on r0 (753869,
 * 753870, 765872, 765873). A save is taken where the CPU has every
 * feature its program was told (32 D registers do for 16). Plain
 * functions, for tests/hwcap_test.c on this computer.
 */
#ifndef NK_HWCAP_H
#define NK_HWCAP_H
#include <stdint.h>

#define HWC_BASE	((1u << 0) | (1u << 1) | (1u << 2) | (1u << 4) | (1u << 6) | (1u << 7) | (1u << 15))	/* swp half thumb fastmult vfp edsp tls */
#define HWC_NEON	(1u << 12)
#define HWC_VFPV3	(1u << 13)
#define HWC_D16		(1u << 14)
#define HWC_VFPV4	(1u << 16)
#define HWC_D32		(1u << 19)

static inline uint32_t hwcap_has(uint32_t mvfr0, uint32_t mvfr1)
{
	uint32_t c = HWC_BASE;
	if ((mvfr0 & 0xf00) >= 0x200) c |= HWC_VFPV3;
	c |= (mvfr0 & 0xf) == 2 ? HWC_D32 : HWC_D16;		/* 32 or 16 D registers */
	if ((mvfr1 & 0x000fff00) == 0x00011100) c |= HWC_NEON;
	if ((mvfr1 >> 28) == 1) c |= HWC_VFPV4;
	return c;
}

static inline uint32_t hwcap_told(uint32_t has)
{
	return (has & (HWC_BASE | HWC_VFPV3)) | (has & HWC_VFPV3 ? HWC_D16 : 0);
}

/* a program told saved can run on a CPU that has has */
static inline int hwcap_fits(uint32_t saved, uint32_t has)
{
	if (has & HWC_D32) has |= HWC_D16;
	return (saved & ~has) == 0;
}
#endif
