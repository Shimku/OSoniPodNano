/* nanokern's AT_HWCAP (hwcap.h) on this computer: what the kernel finds
 * and tells a program on each CPU it may meet. A program saved on one
 * runs on on another only if both are told the same.
 *   cc -I nanokern nanokern/tests/hwcap_test.c -o /tmp/x && /tmp/x  (HWCAP_OK) */
#include <stdio.h>
#include "hwcap.h"

static int bad;

static void cpu(const char *name, uint32_t m0, uint32_t m1, uint32_t has, uint32_t told)
{
	uint32_t h = hwcap_has(m0, m1), t = hwcap_told(h);
	printf("%-44s mvfr %08x %08x: has %5x, told %5x\n", name, m0, m1, h, t);
	if (h != has || t != told) { printf("  wanted has %x, told %x\n", has, told); bad = 1; }
}

static void fits(const char *what, uint32_t saved, uint32_t m0, uint32_t m1, int want)
{
	int f = hwcap_fits(saved, hwcap_has(m0, m1));
	printf("%-60s %s\n", what, f ? "runs on" : "refused");
	if (f != want) { printf("  wanted %s\n", want ? "runs on" : "refused"); bad = 1; }
}

int main(void)
{
	/* Linux's names: swp half thumb fastmult vfp edsp tls = d7 | 8000 */
	cpu("the iPod (Cortex-A5 r0p0), QEMU cortex-a7", 0x10110222, 0x11111111, 0x9b0d7, 0x0e0d7);
	cpu("Cortex-A5 FPU only, VFPv4-D16 (old NanoEmu)", 0x10110221, 0x11000011, 0x1e0d7, 0x0e0d7);
	cpu("VFPv4-D16 without fused multiply-add", 0x10110221, 0x01000011, 0x0e0d7, 0x0e0d7);
	cpu("Cortex-A8, VFPv3-D32 and NEON", 0x11110222, 0x00011111, 0x8b0d7, 0x0e0d7);
	cpu("partial SIMD bits only (not NEON)", 0x10110221, 0x11000111, 0x1e0d7, 0x0e0d7);
	cpu("VFPv2 (ARM11): no VFPv3", 0x11111111, 0x00000000, 0x0c0d7, 0x080d7);
	/* a save from NanoEmu (cortex-a7, told e0d7), an older one that was told NEON (9b0d7) */
	fits("NanoEmu cortex-a7's save on the iPod", 0x0e0d7, 0x10110222, 0x11111111, 1);
	fits("NanoEmu cortex-a7's save on a VFPv4-D16 CPU without NEON", 0x0e0d7, 0x10110221, 0x11000011, 1);
	fits("a save that was told NEON on a CPU without NEON", 0x9b0d7, 0x10110221, 0x11000011, 0);
	fits("a VFPv3-D16 program's save (e0d7) on the iPod", 0x0e0d7, 0x10110222, 0x11111111, 1);
	fits("a VFPv4-D16 program's save on a Cortex-A8 (no VFPv4)", 0x1e0d7, 0x11110222, 0x00011111, 0);
	if (bad) { printf("HWCAP_BAD\n"); return 1; }
	printf("HWCAP_OK\n");
	return 0;
}
