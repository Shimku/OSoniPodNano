/* SPDX-License-Identifier: MIT */
/* The kernel's half of the vDSO (vdso.h): its pages, and the clock written
 * every tick */
#define NK_KERNEL
#include "vdso.h"
#include "hw.h"
#include "lib.h"
#include "mmu.h"

extern const uint8_t vdso_image[], vdso_image_end[];
static uint32_t code_pa, data_pa;
static struct vdata *vd;
uint64_t realtime_offset_us(void);

void vdso_init(void)
{
	uint32_t n = (uint32_t)(vdso_image_end - vdso_image);
	if (n > PAGE_SIZE || !(code_pa = page_alloc()) || !(data_pa = page_alloc())) {
		kprintf("vdso: none (%u bytes)\n", n);
		code_pa = 0;
		return;
	}
	memset((void *)code_pa, 0, PAGE_SIZE);
	memcpy((void *)code_pa, vdso_image, n);
	icache_sync_range(code_pa, PAGE_SIZE);
	vd = (struct vdata *)data_pa;
	memset(vd, 0, PAGE_SIZE);
	vd->ctr_va = VTIMER_VA + 0x84;		/* dev.c: now_us() */
	kprintf("vdso: %u bytes at %x\n", n, VDSO_VA);
}

/* from the timer tick, with the clock it read and the counter (the clock
 * runs ahead of the counter after a resume, sched.c) */
void vdso_tick(uint64_t now, uint32_t counter)
{
	static uint64_t last_off = ~0ull;
	if (!vd) return;
	vd->seq++;
	__asm__ __volatile__("" ::: "memory");
	vd->cnt0 = counter;
	vd->sec0 = (uint32_t)(now / 1000000u);
	vd->usec0 = (uint32_t)(now % 1000000u);
	uint64_t off = realtime_offset_us();
	if (off != last_off) {
		last_off = off;
		vd->rt_sec = (uint32_t)(off / 1000000u);
		vd->rt_usec = (uint32_t)(off % 1000000u);
	}
	vd->magic = VDATA_MAGIC;
	__asm__ __volatile__("" ::: "memory");
	vd->seq++;
}

/* the page at off in the program's vDSO: its frame and rights */
int vdso_page(uint32_t off, uint32_t *pa, int *prot)
{
	if (!code_pa) return -1;
	switch (off) {
	case 0:      *pa = code_pa; *prot = PROT_R | PROT_X; return 0;
	case 0x1000: *pa = data_pa; *prot = PROT_R; return 0;
	case 0x2000: *pa = TIMER; *prot = PROT_R | PROT_DEV; return 0;	/* device memory, as the kernel's own mapping */
	}
	return -1;
}
