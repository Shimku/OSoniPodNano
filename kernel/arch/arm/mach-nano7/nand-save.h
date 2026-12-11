/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * What the read-only flash driver (nand.c) gives the save driver
 * (nand_save.c, CONFIG_NANO7_NAND_SAVE): reads, the map, the lock and the
 * write pool the iOS app granted. Nothing here programs or erases; that
 * code is only in nand_save.c.
 */
#ifndef NANO7_NAND_SAVE_H
#define NANO7_NAND_SAVE_H

#include <linux/types.h>

struct device;
struct nanda;

/* The write pool ("N31W", after the map's runs, header flag bit 1): free
 * superblocks of the iPod's flash translation layer that the iOS app found
 * empty (no live data, not in one of its write streams, all four banks
 * good) at the handoff, fewest erases first, with a reserve kept back for
 * the iPod. Same layout as the iOS app writes for the iOS kernel. */
#define NANDA_POOL_MAX		128u

struct nanda_pool_band {
	u16 band;
	u8 needs_erase;
	u8 good_bm;
};

struct nanda_pool {
	u64 start_seq;			/* first sequence number to write */
	u32 reported_lba;		/* the translation layer's logical size, 4 KB */
	u32 count;
	struct nanda_pool_band band[NANDA_POOL_MAX];
};

struct nanda *nanda_get(void);
struct device *nanda_device(struct nanda *n);
const struct nanda_pool *nanda_pool(struct nanda *n);
void nanda_lock(struct nanda *n);
void nanda_unlock(struct nanda *n);
void __iomem *nanda_fmc(struct nanda *n);
u32 nanda_vblk_pages(struct nanda *n);
/* 4: DMA, 1: PIO (the read mode nand.c picked at start) */
u32 nanda_read_mode(struct nanda *n);
u32 nanda_die_blocks(struct nanda *n);
u8 nanda_good_banks(struct nanda *n, u32 band);
/* the volume's 4 KB block -> its virtual page and its FTL block */
int nanda_lookup(struct nanda *n, u32 blk, u32 *vpn, u32 *ftl_lba);
/* a virtual page -> chip, row and 4 KB sector, as the iOS kernel does */
int nanda_vpn_phys(struct nanda *n, u32 vpn, unsigned int *ce, u32 *row,
		   unsigned int *sect);
/* one 4 KB block of the volume, as /dev/nanda reads it */
int nanda_read_block(struct nanda *n, u32 blk, u8 *out);
/* one 16 KB flash page with its four sectors' FTL metadata, uncached */
int nanda_read_page(struct nanda *n, unsigned int ce, u32 row, u32 meta[4][4],
		    u8 *out);
/* drop cached copies of pages of this band (after it was erased or written) */
void nanda_forget_band(struct nanda *n, u32 band);
/* bring the controller back to idle after an error */
void nanda_quiesce(struct nanda *n);
/* true when the map has a block of the volume in this band */
bool nanda_band_live(struct nanda *n, u32 band);

/* For the Home-hold restart (buttons.c): whether a save file is in use,
 * and the last changes to the flash. Without CONFIG_NANO7_NAND_SAVE there
 * is nothing to save. */
#ifdef CONFIG_NANO7_NAND_SAVE
bool nano7_save_active(void);
void nano7_save_flush(void);
#else
static inline bool nano7_save_active(void) { return false; }
static inline void nano7_save_flush(void) { }
#endif

#endif
