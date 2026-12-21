/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef SWAP_H
#define SWAP_H
#include <stdint.h>
#include "mmu.h"
#define SW_RES	0x4		/* invalid entry: resident, not used since the clock passed */
#define SW_SWAP	0x8		/* invalid entry: compressed, handle in 31:4 */
#define ZZERO	0x0fffffffu	/* the handle of an all-zero page */
#define ZNONE	0xffffffffu
#define PF_USER	1		/* the program's page, at pf_va */
#define PF_FILE	2		/* of a file region */
#define PF_DIRTY 4		/* changed since it was read from the file (or anonymous) */
#define PF_PIN	8		/* the kernel is using it: not now */
extern uint32_t pf_va[NPAGES];
extern uint8_t pf_flags[NPAGES];
uint32_t page_alloc_user(void);
void reclaim(uint32_t want);
uint32_t swap_out(uint32_t pa);
void swap_in(uint32_t h, uint32_t pa);
void swap_drop(uint32_t h);
int swap_peek(uint32_t h, void *dst);
void swap_owner(uint32_t h, uint32_t va);
extern uint32_t zpool_pages, zpool_objs, zpool_bytes, swap_evicted_clean, swap_evicted_dirty, swap_skipped;
#endif
