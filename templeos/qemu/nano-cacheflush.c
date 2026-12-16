// SPDX-License-Identifier: MIT
/*
 * __clear_cache for the iPod's QEMU. QEMU writes the ARM code it makes from
 * the guest's x86 code into memory and then runs it; before that the CPU's
 * caches must hold it (util/cacheflush.c: __builtin___clear_cache, which
 * calls __clear_cache). The Arm toolchain's libgcc is the bare-metal one
 * (arm-none-eabi), where __clear_cache does nothing ("bx lr"). NanoEmu
 * models no caches, so TempleOS ran there; on the iPod's Cortex-A5 (write-
 * back data cache, VIPT aliasing instruction cache) QEMU then ran stale
 * code and stopped with a segmentation fault a few seconds in (14 Dec, the
 * first iPod test). This one asks Linux to do it: the ARM cacheflush call.
 * Linked before libgcc, so it is the one QEMU gets.
 */
void __clear_cache(void *beg, void *end)
{
	register unsigned long r0 __asm__("r0") = (unsigned long)beg;
	register unsigned long r1 __asm__("r1") = (unsigned long)end;
	register unsigned long r2 __asm__("r2") = 0;
	register unsigned long r7 __asm__("r7") = 0x0f0002;	/* __ARM_NR_cacheflush */

	__asm__ volatile("svc #0" : "+r"(r0) : "r"(r1), "r"(r2), "r"(r7) : "memory");
}
