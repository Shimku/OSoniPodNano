/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * nanokern: memory. Physical pages (a bitmap over the RAM nanokern does not
 * use itself), one translation table for the whole 4 GB (TTBCR.N = 0: one
 * process), the kernel's RAM mapped one to one with write-back caches, the
 * framebuffer and the flash map uncached (the LCD reads it), the last MB of
 * RAM uncached for the flash's DMA, the registers as device memory, all of
 * these for the kernel only. User pages through second-level tables.
 */
#include "hw.h"
#include "lib.h"
#include "mmu.h"

extern char __kernel_end[];

static uint32_t pmap_bits[NPAGES / 32];		/* 1 = in use */
static uint32_t free_pages;
static uint32_t *l1;				/* 4096 entries */

static void pset(uint32_t pfn, int used)
{
	if (used) pmap_bits[pfn / 32] |= 1u << (pfn % 32);
	else pmap_bits[pfn / 32] &= ~(1u << (pfn % 32));
}
static int pused(uint32_t pfn) { return pmap_bits[pfn / 32] >> (pfn % 32) & 1; }

static void reserve(uint32_t pa, uint32_t end)
{
	for (; pa < end; pa += PAGE_SIZE) pset((pa - RAM_BASE) / PAGE_SIZE, 1);
}

uint32_t page_alloc(void)
{
	static uint32_t hint;
	for (uint32_t i = 0; i < NPAGES; i++) {
		uint32_t pfn = (hint + i) % NPAGES;
		if (!pused(pfn)) {
			pset(pfn, 1);
			free_pages--;
			hint = pfn + 1;
			return RAM_BASE + pfn * PAGE_SIZE;
		}
	}
	return 0;
}

void page_free(uint32_t pa)
{
	uint32_t pfn = (pa - RAM_BASE) / PAGE_SIZE;
	if (pfn < NPAGES && pused(pfn)) { pset(pfn, 0); free_pages++; }
}

/* n contiguous pages, aligned to align bytes (for the translation table) */
uint32_t pages_alloc_contig(uint32_t n, uint32_t align)
{
	for (uint32_t pa = RAM_BASE; pa + n * PAGE_SIZE <= RAM_BASE + 0x03d00000; pa += align) {
		uint32_t k;
		for (k = 0; k < n && !pused((pa - RAM_BASE) / PAGE_SIZE + k); k++) ;
		if (k == n) { reserve(pa, pa + n * PAGE_SIZE); free_pages -= n; return pa; }
	}
	return 0;
}

uint32_t pages_free_count(void) { return free_pages; }

/* ---- the translation table ---- */
#define SEC_NORMAL	(0x2u | (1u << 2) | (1u << 3) | (1u << 12) | (1u << 10))	/* WB-WA, PL1 RW */
#define SEC_NC		(0x2u | (1u << 12) | (1u << 10))				/* normal uncached */
#define SEC_DEVICE	(0x2u | (1u << 2) | (1u << 4) | (1u << 10))			/* device, XN */
#define L1_COARSE	0x1u
#define PTE_SMALL	0x2u
#define PTE_WBWA	((1u << 2) | (1u << 3) | (1u << 6))
#define PTE_NC		(1u << 6)		/* TEX 001, C 0, B 0: normal, uncached */
#define PTE_DEV		(1u << 2)		/* TEX 000, C 0, B 1: device, as SEC_DEVICE */
#define PTE_AP_URW	(3u << 4)
#define PTE_AP_URO	((1u << 9) | (3u << 4))	/* AP2: read-only at PL1 and PL0 */
#define PTE_XN		0x1u

static inline void dsb(void) { __asm__ volatile("dsb" ::: "memory"); }
static inline void isb(void) { __asm__ volatile("isb" ::: "memory"); }

void tlb_flush_all(void)
{
	dsb();
	__asm__ volatile("mcr p15, 0, %0, c8, c7, 0" :: "r"(0));	/* TLBIALL */
	__asm__ volatile("mcr p15, 0, %0, c7, c5, 6" :: "r"(0));	/* BPIALL */
	dsb(); isb();
}

void tlb_flush_page(uint32_t va)
{
	dsb();
	__asm__ volatile("mcr p15, 0, %0, c8, c7, 1" :: "r"(va & ~0xfffu));	/* TLBIMVA */
	__asm__ volatile("mcr p15, 0, %0, c7, c5, 6" :: "r"(0));
	dsb(); isb();
}

void dcache_clean_range(uint32_t a, uint32_t n)
{
	for (uint32_t p = a & ~31u; p < a + n; p += 32)
		__asm__ volatile("mcr p15, 0, %0, c7, c10, 1" :: "r"(p));	/* DCCMVAC */
	dsb();
}

void dcache_flush_range(uint32_t a, uint32_t n)
{
	for (uint32_t p = a & ~31u; p < a + n; p += 32)
		__asm__ volatile("mcr p15, 0, %0, c7, c14, 1" :: "r"(p));	/* DCCIMVAC */
	dsb();
}

/* new code at a..a+n (QEMU's translated code, a loaded program) */
void icache_sync_range(uint32_t a, uint32_t n)
{
	for (uint32_t p = a & ~31u; p < a + n; p += 32)
		__asm__ volatile("mcr p15, 0, %0, c7, c11, 1" :: "r"(p));	/* DCCMVAU */
	dsb();
	__asm__ volatile("mcr p15, 0, %0, c7, c5, 0" :: "r"(0));	/* ICIALLU */
	__asm__ volatile("mcr p15, 0, %0, c7, c5, 6" :: "r"(0));	/* BPIALL */
	dsb(); isb();
}

static uint32_t *l2_for(uint32_t va, int make)
{
	uint32_t e = l1[va >> 20];
	if ((e & 3) == L1_COARSE)
		return (uint32_t *)(e & ~0x3ffu);
	if (!make || e)
		return NULL;
	/* second-level tables: 1 KB each, four from a page */
	static uint32_t pool, left;
	if (!left) {
		pool = page_alloc();
		if (!pool) return NULL;
		memset((void *)pool, 0, PAGE_SIZE);
		left = 4;
	}
	uint32_t t = pool + (4 - left) * 1024;
	left--;
	dcache_clean_range(t, 1024);
	l1[va >> 20] = t | L1_COARSE;
	dcache_clean_range((uint32_t)&l1[va >> 20], 4);
	return (uint32_t *)t;
}

int map_user_page(uint32_t va, uint32_t pa, int prot)
{
	if (va >= RAM_BASE && va < 0x0c000000u) return -EINVAL;
	if (va >= 0x38000000u && va < 0x40000000u) return -EINVAL;
	uint32_t *t = l2_for(va, 1);
	if (!t) return -ENOMEM;
	uint32_t pte = (pa & ~0xfffu) | PTE_SMALL | ((prot & PROT_DEV) ? PTE_DEV : (prot & PROT_NC) ? PTE_NC : PTE_WBWA);
	pte |= (prot & PROT_W) ? PTE_AP_URW : PTE_AP_URO;
	if (!(prot & PROT_X)) pte |= PTE_XN;
	if (!(prot & (PROT_R | PROT_W | PROT_X))) pte = 0;
	uint32_t *p = &t[(va >> 12) & 0xff];
	*p = pte;
	dcache_clean_range((uint32_t)p, 4);
	tlb_flush_page(va);
	return 0;
}

uint32_t unmap_user_page(uint32_t va)
{
	uint32_t *t = l2_for(va, 0);
	if (!t) return 0;
	uint32_t *p = &t[(va >> 12) & 0xff], old = *p;
	*p = 0;
	dcache_clean_range((uint32_t)p, 4);
	tlb_flush_page(va);
	return old & 2 ? old & ~0xfffu : 0;
}

/* the second-level entry for va (made if asked), and writing one */
uint32_t *pte_ptr(uint32_t va, int make)
{
	if (make && ((va >= RAM_BASE && va < 0x0c000000u) || va >= 0x38000000u)) return NULL;
	uint32_t *t = l2_for(va, make);
	return t ? &t[(va >> 12) & 0xff] : NULL;
}

void pte_write(uint32_t *p, uint32_t v, uint32_t va)
{
	*p = v;
	dcache_clean_range((uint32_t)p, 4);
	tlb_flush_page(va);
}

uint32_t pte_make(uint32_t pa, int prot)
{
	if (!(prot & (PROT_R | PROT_W | PROT_X))) return 0;
	uint32_t pte = (pa & ~0xfffu) | PTE_SMALL | ((prot & PROT_DEV) ? PTE_DEV : (prot & PROT_NC) ? PTE_NC : PTE_WBWA);
	pte |= (prot & PROT_W) ? PTE_AP_URW : PTE_AP_URO;
	if (!(prot & PROT_X)) pte |= PTE_XN;
	return pte;
}

uint32_t user_pte(uint32_t va)
{
	uint32_t *t = l2_for(va, 0);
	return t ? t[(va >> 12) & 0xff] : 0;
}

void mmu_init(void)
{
	/* what is not ours to give out: below and in the kernel, the device
	 * tree, the table of files, the framebuffer and map, the DMA MB */
	reserve(0x09000000u, ((uint32_t)__kernel_end + PAGE_SIZE - 1) & ~(PAGE_SIZE - 1));
	reserve(DTB_PA, DTB_PA + 0x10000u);
	reserve(NRFS_PA, 0x0c000000u);
	free_pages = 0;
	for (uint32_t i = 0; i < NPAGES; i++) if (!pused(i)) free_pages++;
	uint32_t t = pages_alloc_contig(4, 16384);
	l1 = (uint32_t *)t;
	memset(l1, 0, 16384);
	for (uint32_t mb = RAM_BASE >> 20; mb < (0x0c000000u >> 20); mb++)
		l1[mb] = (mb << 20) | (mb >= (FB_PA >> 20) ? SEC_NC : SEC_NORMAL);
	for (uint32_t mb = 0x380; mb < 0x400; mb++)
		l1[mb] = (mb << 20) | SEC_DEVICE;
	dcache_clean_range(t, 16384);
	__asm__ volatile("mcr p15, 0, %0, c3, c0, 0" :: "r"(0x55555555u));	/* DACR: clients */
	__asm__ volatile("mcr p15, 0, %0, c2, c0, 2" :: "r"(0));		/* TTBCR: N = 0 */
	__asm__ volatile("mcr p15, 0, %0, c2, c0, 0" :: "r"(t | 0x1u | (1u << 3)));	/* TTBR0, walks cached */
	__asm__ volatile("mcr p15, 0, %0, c7, c5, 0" :: "r"(0));		/* ICIALLU */
	tlb_flush_all();
	uint32_t sctlr;
	__asm__ volatile("mrc p15, 0, %0, c1, c0, 0" : "=r"(sctlr));
	sctlr |= 1u | (1u << 2) | (1u << 11) | (1u << 12);	/* M, C, Z, I */
	sctlr &= ~(1u << 1);					/* A off: unaligned allowed in normal memory */
	__asm__ volatile("mcr p15, 0, %0, c1, c0, 0" :: "r"(sctlr));
	isb();
	/* VFP for user programs: CP10 and CP11 at PL0 and PL1, then FPEXC.EN */
	uint32_t cpacr;
	__asm__ volatile("mrc p15, 0, %0, c1, c0, 2" : "=r"(cpacr));
	cpacr |= 0xfu << 20;
	__asm__ volatile("mcr p15, 0, %0, c1, c0, 2" :: "r"(cpacr));
	isb();
	__asm__ volatile(".fpu vfpv3\n\tvmsr fpexc, %0" :: "r"(1u << 30));
	kprintf("mmu: on, %u MB free\n", free_pages / 256);
}
