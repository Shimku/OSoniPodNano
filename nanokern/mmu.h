/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef MMU_H
#define MMU_H
#include <stdint.h>
#define PAGE_SIZE 4096u
#define PROT_R 1
#define PROT_W 2
#define PROT_X 4
#define PROT_NC 0x100	/* uncached (device memory: the framebuffer) */
#define PROT_DEV 0x200	/* a peripheral's registers, as the kernel maps them (the vDSO's timer) */
uint32_t page_alloc(void);
void page_free(uint32_t pa);
uint32_t pages_alloc_contig(uint32_t n, uint32_t align);
uint32_t pages_free_count(void);
void mmu_init(void);
int map_user_page(uint32_t va, uint32_t pa, int prot);
uint32_t unmap_user_page(uint32_t va);
uint32_t user_pte(uint32_t va);
uint32_t *pte_ptr(uint32_t va, int make);
void pte_write(uint32_t *p, uint32_t v, uint32_t va);
uint32_t pte_make(uint32_t pa, int prot);
#define NPAGES (0x04000000u / PAGE_SIZE)
#define PFN(pa) (((pa) - 0x08000000u) / PAGE_SIZE)
#define PFN_PA(n) (0x08000000u + (n) * PAGE_SIZE)
void tlb_flush_all(void);
void tlb_flush_page(uint32_t va);
void dcache_clean_range(uint32_t a, uint32_t n);
void dcache_flush_range(uint32_t a, uint32_t n);
void icache_sync_range(uint32_t a, uint32_t n);
#endif
