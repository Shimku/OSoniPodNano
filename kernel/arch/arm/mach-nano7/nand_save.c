// SPDX-License-Identifier: GPL-2.0-only
/*
 * Saving between starts: /dev/nandsave, one file of the iPod's disk that
 * Linux may change, written to the flash the way the iOS kernel on this iPod
 * writes iOS's disk image when "Save Changes to iPod" is on.
 *
 * Built only with CONFIG_NANO7_NAND_SAVE (off in the release kernel), and
 * then used only when all of these hold; otherwise nothing here runs and
 * the flash stays read-only as with nand.c alone:
 *  - the iOS app granted a write pool in the map (header flag bit 1, an
 *    "N31W" list of free superblocks with its own CRC-32), which it does only
 *    when the person turned saving on;
 *  - the read mode is DMA (mode 4), as the iOS kernel requires;
 *  - nano7_save.enable is not 0;
 *  - a program in the initramfs registered the save file's blocks
 *    (NANDSAVE_SET_BLOCKS, once).
 *
 * What it writes, and where (iOSOniPodNano's n31_nand.c, MIT, the same page
 * format, sequence numbers and band index):
 *  - only into the granted superblocks ("bands", 16 MiB each: 1024 virtual
 *    pages of 4 sectors), in order, never one below 4, never one without all
 *    four banks good, erasing one first only when the grant says it needs it
 *    and only after reading its first page to make sure it holds no FTL
 *    context (type 0x1f);
 *  - only blocks of the registered file: each 4 KB sector carries the FTL
 *    block number that the map has for that block of the volume, so the
 *    iPod's flash translation layer sees new versions of the file's own
 *    blocks and nothing else (data pages: type 1, sequence numbers counting
 *    up from the grant's start, above the iPod's own);
 *  - a band is closed with index pages (runs of FTL blocks and their
 *    sequence numbers, type 0x1c) when it is full, as the iOS kernel does.
 * Writes collect in a 64 KB stripe (one 16 KB page on each of the four
 * banks) and go to the flash when it is full, on a flush, and before a
 * restart. When the pool is used up, writes fail (ext4 then goes read-only)
 * rather than going anywhere else.
 *
 * nano7_save.selftest=1 instead runs the iOS kernel's self-test once: a test
 * pattern into the first granted band (erased first if the grant says so),
 * read back and compared, then the band erased again; /dev/nandsave is not
 * made. It shows the program and erase sequences work on an iPod without
 * anything ending up in the iPod's translation layer.
 *
 * Every flash command this file can send is on the list in SAVE_CMD_OK()
 * (status, the error-clearing feature, row list, program, erase), and it
 * reads only through nand.c. It shares nand.c's lock for every access.
 */
#include <linux/blk-mq.h>
#include <linux/blkdev.h>
#include <linux/delay.h>
#include <linux/dma-mapping.h>
#include <linux/highmem.h>
#include <linux/init.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/module.h>
#include <linux/moduleparam.h>
#include <linux/mutex.h>
#include <linux/reboot.h>
#include <linux/slab.h>
#include <linux/sort.h>
#include <linux/uaccess.h>
#include <linux/vmalloc.h>
#include "nand-save.h"

#undef MODULE_PARAM_PREFIX
#define MODULE_PARAM_PREFIX "nano7_save."

static bool enable = true;
module_param(enable, bool, 0444);
MODULE_PARM_DESC(enable, "use the write pool the iOS app granted (default on)");
static bool selftest;
module_param(selftest, bool, 0444);
MODULE_PARM_DESC(selftest, "only test program, read back and erase on one granted band");

/* ---- The command list ------------------------------------------------- */

/* status (0x77, 0x7d, 0x79), set feature and its commit (0xef, 0xe7: only
 * the error-clearing feature), row list (0xb0, 0xb8), program (0x87, 0x8a,
 * 0x17), erase (0x67, 0x6a, 0xd7). No reset, no other feature. */
#define SAVE_CMD_OK(c) \
	((c) == 0x77 || (c) == 0x7d || (c) == 0x79 || (c) == 0xef || (c) == 0xe7 || \
	 (c) == 0xb0 || (c) == 0xb8 || (c) == 0x87 || (c) == 0x8a || (c) == 0x17 || \
	 (c) == 0x67 || (c) == 0x6a || (c) == 0xd7)

#define FMC_TM_WRITE		0x01011800u
#define FMC_TM_STATUS		0x21011800u
#define FMC_SLOW_TM		0x000ff000u
#define FMC_POLL_BIT		0x00800000u
#define FMC_STAT_POLL_CLR	0x01800000u
#define FMC_STAT_XFER_BOTH	0x00100008u
#define FMC_CTRL0_DMA_CLR	((1u << 24) | (1u << 10))
#define FMC_CTRL0_DMA_START	((1u << 24) | 1u)
#define FMC_CTRL0_DMA_SET	(1u << 24)
#define FMC_WAIT_US		100000u
#define FMC_PROG_WAIT_US	500000u
#define PPN_FEAT_ERR_CLEAR	0x3380u
#define PPN_ST_READY		0x40u
#define PPN_ST_ERASE_MASK	0x55u
#define PPN_CTRL_ERR_MASK	0x11u
#define PPN_CTRL_READY_MASK	0x42u
#define PPN_CTRL_IDLE_MASK	0x62u

#define META_TYPE_DATA		0x01u
#define META_TYPE_INDEX		0x1cu
#define META_TYPE_CXT		0x1fu
#define LBA_PAD			0xffff0000u
#define NO_VPN			0xffffffffu

#define STRIPE_SLOTS		16u	/* 4 KB slots: one 16 KB page on each bank */
#define STRIPE_PAGES		4u
#define INDEX_MAX		4096u
#define SAVE_MAX_BLOCKS		(256u * 256u)	/* a save file of up to 256 MB */

struct nanda_run {			/* a band index entry, as the iOS kernel writes it */
	u32 seq_off, seq_hi, lba, count;
};

struct prog_page {
	unsigned int ce;
	u32 row;
	bool last_on_ce;
	u8 *data;
	dma_addr_t pa;
	u32 meta[4][4];
};

struct nsave {
	struct nanda *n;
	void __iomem *fmc;
	struct device *dev;
	struct mutex lock;		/* this file's state; FMC access also takes nand.c's */
	u8 *wbuf;			/* the stripe: 64 KB, coherent */
	dma_addr_t wbuf_pa;
	u32 *prep;			/* row list: 1 KB, coherent */
	dma_addr_t prep_pa;
	u8 *page;			/* 16 KB for reads */
	struct nanda_pool pool;
	u32 band_i, slot, slots;	/* current band (pool index), next slot, slots a band */
	u64 seq, band_min_seq;
	struct nanda_run *idx;
	u32 nidx;
	u32 nstripe, stripe_blk[STRIPE_SLOTS], stripe_lba[STRIPE_SLOTS];
	u32 nblocks, *vol, *ftl, *ovl;	/* the file: volume block, FTL block, new page */
	bool ready, broken;
	u64 prog_pages, erased, closed, writes;
	struct blk_mq_tag_set tags;
	struct gendisk *disk;
};

static struct nsave *the_save;

/* ---- FMC primitives (n31_nand.c), with nand.c's lock held --------------- */

static inline void fw(struct nsave *s, u32 off, u32 v)
{
	writel(v, s->fmc + off);
}

static inline u32 fr(struct nsave *s, u32 off)
{
	return readl(s->fmc + off);
}

static int wait_any(struct nsave *s, u32 off, u32 mask, u32 us)
{
	u32 v;

	return readl_poll_timeout_atomic(s->fmc + off, v, v & mask, 1, us);
}

static int wait_eq(struct nsave *s, u32 off, u32 mask, u32 val, u32 us)
{
	u32 v;

	return readl_poll_timeout_atomic(s->fmc + off, v, (v & mask) == val, 1, us);
}

static int fmc_wt(struct nsave *s, u32 m)
{
	int r = wait_any(s, 0x48, m, FMC_WAIT_US);

	if (r && m != FMC_POLL_BIT)
		return -EIO;
	if (m == FMC_POLL_BIT)
		fw(s, 0x04, 0x20);
	fw(s, 0x48, m);
	mb();
	return r ? -EIO : 0;
}

#define fmc_cmd(s, c) ({						\
	BUILD_BUG_ON_MSG(!SAVE_CMD_OK(c), "not a save command");	\
	__fmc_cmd(s, c);						\
})

static int __fmc_cmd(struct nsave *s, u32 c)
{
	fw(s, 0x08, c);
	mb();
	return fmc_wt(s, 2);
}

static int fmc_addr_lo(struct nsave *s, unsigned int cnt, u32 a0)
{
	fw(s, 0x0c, a0);
	fw(s, 0x2c, cnt - 1);
	fw(s, 0x04, 1);
	mb();
	return fmc_wt(s, 4);
}

static void fmc_sel(struct nsave *s, unsigned int ce, u32 tm)
{
	fw(s, 0x00, tm | ((1u << ce) << 1) | 1u);
	mb();
}

static void fmc_desel(struct nsave *s)
{
	fw(s, 0x00, 1);
	mb();
}

/* deselect, keeping the write timing for the next transfer */
static void fmc_desel_wr(struct nsave *s)
{
	fw(s, 0x00, (FMC_TM_WRITE & ~0x01000000u) | 1u);
	mb();
}

static int fmc_poll_ca(struct nsave *s, u8 *st)
{
	int r;

	fw(s, 0x48, FMC_POLL_BIT);
	fw(s, 0x04, 0xca);
	mb();
	r = wait_any(s, 0x48, FMC_POLL_BIT, FMC_WAIT_US);
	*st = fr(s, 0x4c) & 0xff;
	fw(s, 0x04, 0x00030020u);
	fw(s, 0x48, FMC_STAT_POLL_CLR);
	mb();
	return r ? -EIO : 0;
}

static int fmc_wait_all(struct nsave *s, u32 mask)
{
	int r = wait_eq(s, 0x48, mask, mask, FMC_WAIT_US);

	fw(s, 0x48, mask);
	mb();
	return r ? -EIO : 0;
}

/* set feature 0x3380 (clear the error state), and nothing else */
static int ppn_clear_err_feature(struct nsave *s, unsigned int ce)
{
	u8 st = 0;
	int r;

	fmc_sel(s, ce, FMC_SLOW_TM);
	r = fmc_cmd(s, 0xef);
	if (!r)
		r = fmc_addr_lo(s, 2, PPN_FEAT_ERR_CLEAR);
	if (!r) {
		fw(s, 0x00, fr(s, 0x00) | (1u << 25));
		fw(s, 0x00, fr(s, 0x00) & 0xfefffbffu);
		fw(s, 0x14, 1);
		fw(s, 0x24, 0);
		fw(s, 0x04, 0x2e0);
		fw(s, 0x80, 1);
		fw(s, 0x48, 0x00100000u);
		fw(s, 0x04, 0x20);
		fw(s, 0x00, fr(s, 0x00) & ~(1u << 25));
		fw(s, 0x30, 3);
		fw(s, 0x14, 0x100);
		fw(s, 0x04, 0x000100e4u);
		mb();
		r = fmc_wt(s, 8);
	}
	if (!r)
		r = fmc_cmd(s, 0xe7);
	if (!r)
		r = fmc_cmd(s, 0x77);
	if (!r)
		r = fmc_cmd(s, 0x7d);
	if (!r)
		r = fmc_poll_ca(s, &st);
	return r;
}

static void ppn_clear_err(struct nsave *s, unsigned int ce)
{
	nanda_quiesce(s->n);
	fmc_sel(s, ce, FMC_TM_STATUS);
	(void)fmc_cmd(s, 0x77);
	fmc_desel(s);
	if (ppn_clear_err_feature(s, ce))
		nanda_quiesce(s->n);
	else
		fmc_desel(s);
}

static int ppn_wait_ctrl(struct nsave *s, unsigned int ce, u8 mask, u8 *out)
{
	unsigned long end = jiffies + usecs_to_jiffies(FMC_PROG_WAIT_US) + 1;
	unsigned int tries;
	u8 st = 0;

	fmc_sel(s, ce, FMC_TM_STATUS);
	fw(s, 0x48, 0x0ff00ffeu);
	mb();
	for (tries = 0;; tries++) {
		if (fmc_cmd(s, 0x79) || fmc_poll_ca(s, &st)) {
			nanda_quiesce(s->n);
			return -EIO;
		}
		if (out)
			*out = st;
		if (st & PPN_CTRL_ERR_MASK) {
			ppn_clear_err(s, ce);
			return -EBADMSG;
		}
		if ((st & mask) == mask)
			return 0;
		if (time_after(jiffies, end) || tries >= 50000) {
			nanda_quiesce(s->n);
			return -ETIMEDOUT;
		}
		udelay(10);
	}
}

/* ---- Program and erase (n31_nand.c) ---------------------------------- */

/* step 1 of a program: the row list (0xb0 .. 0xb8) for one chip */
static int ppn_prep_ce(struct nsave *s, unsigned int ce, const u32 *rows, unsigned int count)
{
	unsigned int i;
	int r;

	if (!count || count > 4)
		return -EINVAL;
	memset(s->prep, 0, 1024);
	for (i = 0; i < count; i++)
		s->prep[i] = rows[i];
	wmb();
	fmc_sel(s, ce, FMC_TM_WRITE);
	fw(s, 0x48, 0x0ff00ffeu);
	mb();
	r = fmc_cmd(s, 0xb0);
	if (!r) {
		fw(s, 0x30, count * 4 - 1);
		r = fmc_addr_lo(s, 3, (count << 8) | 0x87u);
	}
	if (!r) {
		fw(s, 0x48, 0x00100000u);
		fw(s, 0x34, (u32)s->prep_pa);
		fw(s, 0x00, (fr(s, 0x00) & ~FMC_CTRL0_DMA_CLR) | FMC_CTRL0_DMA_START);
		fw(s, 0x38, 7);
		fw(s, 0x14, 1);
		fw(s, 0x04, 0x260);
		mb();
		r = fmc_wt(s, 0x00100000u);
	}
	if (!r) {
		fw(s, 0x28, 0);
		fw(s, 0x14, 0x100);
		fw(s, 0x04, 0x24);
		mb();
		r = fmc_wt(s, 8);
	}
	if (!r)
		r = fmc_cmd(s, 0xb8);
	fmc_desel_wr(s);
	return r;
}

static int ppn_program_pages(struct nsave *s, const struct prog_page *pg, unsigned int np)
{
	u32 rows[2][4];
	unsigned int cnt[2] = { 0, 0 }, i, ce, sct, k;
	int r = 0, err = 0;
	u8 st = 0;

	if (!np || np > STRIPE_PAGES)
		return -EINVAL;
	for (i = 0; i < np; i++)
		rows[pg[i].ce & 1][cnt[pg[i].ce & 1]++] = pg[i].row;
	for (ce = 0; ce < 2; ce++) {
		if (!cnt[ce])
			continue;
		(void)ppn_wait_ctrl(s, ce, PPN_CTRL_IDLE_MASK, &st);
		if (ppn_prep_ce(s, ce, rows[ce], cnt[ce])) {
			ppn_clear_err(s, 0);
			ppn_clear_err(s, 1);
			return -EIO;
		}
	}
	for (i = 0; i < np; i++) {
		const struct prog_page *p = &pg[i];

		r = ppn_wait_ctrl(s, p->ce, PPN_CTRL_READY_MASK, &st);
		if (r) {
			dev_warn(s->dev, "program: chip %u not ready (row 0x%06x, status 0x%02x)\n",
				 p->ce, p->row, st);
			ppn_clear_err(s, 0);
			ppn_clear_err(s, 1);
			return r;
		}
		fmc_sel(s, p->ce, FMC_TM_WRITE);
		r = p->last_on_ce ? fmc_cmd(s, 0x8a) : fmc_cmd(s, 0x87);
		if (!r)
			r = fmc_addr_lo(s, 4, p->row);
		for (sct = 0; !r && sct < 4; sct++) {
			dma_addr_t pa = p->pa + sct * 4096;

			fw(s, 0x60, p->meta[sct][0]);
			fw(s, 0x64, p->meta[sct][1]);
			fw(s, 0x68, p->meta[sct][2]);
			fw(s, 0x6c, p->meta[sct][3]);
			fw(s, 0x40, 0x101);
			mb();
			r = wait_eq(s, 0x40, 1, 0, FMC_WAIT_US) ? -EIO : 0;
			if (r)
				break;
			fw(s, 0x30, 15);
			fw(s, 0x14, 0x1000);
			fw(s, 0x28, 0);
			fw(s, 0x04, 0x34);
			mb();
			r = fmc_wt(s, 8);
			if (r)
				break;
			fw(s, 0x48, FMC_STAT_XFER_BOTH);
			fw(s, 0x34, (u32)pa);
			fw(s, 0x38, 7);
			fw(s, 0x00, (fr(s, 0x00) & ~FMC_CTRL0_DMA_CLR) | FMC_CTRL0_DMA_START);
			fw(s, 0x14, 1);
			fw(s, 0x30, 1023);
			fw(s, 0x04, 0x260);
			mb();
			r = fmc_wt(s, 0x00100000u);
			for (k = 1; !r && k < 4; k++) {
				fw(s, 0x14, (k & 1) ? 0x102 : 0x201);
				fw(s, 0x34, (u32)pa + k * 1024);
				fw(s, 0x38, 7);
				fw(s, 0x00, (fr(s, 0x00) & ~FMC_CTRL0_DMA_CLR) | FMC_CTRL0_DMA_SET);
				fw(s, 0x30, 1023);
				fw(s, 0x28, 0);
				fw(s, 0x04, 0x2e4);
				mb();
				r = fmc_wait_all(s, FMC_STAT_XFER_BOTH);
			}
			if (r)
				break;
			fw(s, 0x14, 0x200);
			fw(s, 0x30, 1023);
			fw(s, 0x28, 0);
			fw(s, 0x04, 0xa4);
			mb();
			r = fmc_wt(s, 8);
		}
		if (!r)
			r = fmc_cmd(s, 0x17);
		fmc_desel_wr(s);
		if (r) {
			dev_warn(s->dev, "program: transfer failed (chip %u, row 0x%06x)\n", p->ce, p->row);
			ppn_clear_err(s, 0);
			ppn_clear_err(s, 1);
			return -EIO;
		}
	}
	for (ce = 0; ce < 2; ce++) {
		if (!cnt[ce])
			continue;
		r = ppn_wait_ctrl(s, ce, PPN_CTRL_IDLE_MASK, &st);
		if (r) {
			dev_warn(s->dev, "program: chip %u did not finish (status 0x%02x)\n", ce, st);
			err = r;
		}
		fmc_desel_wr(s);
	}
	if (err) {
		ppn_clear_err(s, 0);
		ppn_clear_err(s, 1);
	}
	fmc_desel(s);
	for (i = 0; i < np; i++)
		nanda_forget_band(s->n, (pg[i].row >> 8) & 0x7ffu);
	if (!err)
		s->prog_pages += np;
	return err;
}

static bool band_granted(struct nsave *s, u32 band)
{
	u32 i;

	for (i = 0; i < s->pool.count; i++)
		if (s->pool.band[i].band == band)
			return true;
	return false;
}

/* erase one granted band on all four banks (both dies of both chips) */
static int ppn_erase_band(struct nsave *s, u32 band)
{
	unsigned int ce, die, k;
	u32 meta[4][4];
	int r, err = 0;
	u8 st = 0;

	if (band < 4 || band >= nanda_die_blocks(s->n) || !band_granted(s, band) ||
	    nanda_good_banks(s->n, band) != 0x0f || nanda_band_live(s->n, band)) {
		dev_err(s->dev, "refusing to erase band %u\n", band);
		return -EPERM;
	}
	/* the iOS kernel's guard: never a band whose first page holds FTL context */
	memset(meta, 0, sizeof(meta));
	if (!nanda_read_page(s->n, 0, band << 8, meta, s->page) &&
	    (meta[0][0] & 0xff) == META_TYPE_CXT) {
		dev_err(s->dev, "band %u holds FTL context: not erased\n", band);
		return -EPERM;
	}
	for (ce = 0; ce < 2; ce++) {
		for (die = 0; die < 2; die++) {
			u32 row = (die << 19) | (band << 8);

			fmc_sel(s, ce, FMC_TM_WRITE);
			fw(s, 0x48, 0x0ff00ffeu);
			mb();
			r = die ? fmc_cmd(s, 0x6a) : fmc_cmd(s, 0x67);
			if (!r)
				r = fmc_addr_lo(s, 4, row);
			if (!r)
				r = fmc_cmd(s, 0xd7);
			fmc_desel_wr(s);
			if (r) {
				nanda_quiesce(s->n);
				return -EIO;
			}
		}
	}
	for (ce = 0; ce < 2; ce++) {
		fmc_sel(s, ce, FMC_TM_STATUS);
		fw(s, 0x48, 0x0ff00ffeu);
		mb();
		for (k = 0; k < 2; k++) {
			if (fmc_cmd(s, 0x77) || fmc_cmd(s, 0x7d) || fmc_poll_ca(s, &st)) {
				err = -EIO;
				break;
			}
			if ((st & PPN_ST_ERASE_MASK) != PPN_ST_READY) {
				dev_err(s->dev, "erase of band %u: chip %u status 0x%02x\n", band, ce, st);
				err = -EBADMSG;
			}
		}
		(void)fmc_cmd(s, 0x77);
		fmc_desel_wr(s);
		if (err == -EBADMSG)
			ppn_clear_err(s, ce);
	}
	fmc_desel(s);
	nanda_forget_band(s->n, band);
	if (!err)
		s->erased++;
	return err;
}

/* ---- Bands, the stripe and the band index (n31_nand.c) ----------------- */

static void meta_data(u32 out[4], u32 lba, u64 seq)
{
	out[0] = META_TYPE_DATA | (u32)(seq & 0xffff) << 16;
	out[1] = (u32)(seq >> 16);
	out[2] = lba;
	out[3] = (u32)(seq >> 16);
}

static void meta_index(u32 out[4], u32 idx_slots, u64 min_seq, u32 max_delta)
{
	out[0] = META_TYPE_INDEX | ((idx_slots & 0x7f) << 1) << 8 | (u32)(min_seq & 0xffff) << 16;
	out[1] = (u32)(min_seq >> 16);
	out[2] = max_delta;
	out[3] = 0xffffffffu;
}

static u32 idx_slots_for(u32 entries)
{
	u32 pages = DIV_ROUND_UP((entries + 1) * (u32)sizeof(struct nanda_run), 16384u);

	pages = max(pages, 1u);
	return ((pages + 3) & ~3u) * 4;		/* whole stripes */
}

static void idx_record(struct nsave *s, u32 lba, u64 seq)
{
	if (s->nidx) {
		struct nanda_run *p = &s->idx[s->nidx - 1];

		if ((p->lba == LBA_PAD && lba == LBA_PAD) ||
		    (p->lba != LBA_PAD && lba != LBA_PAD && p->lba + p->count == lba)) {
			p->count++;
			return;
		}
	}
	if (s->nidx < INDEX_MAX - 1) {
		struct nanda_run *e = &s->idx[s->nidx++];

		e->seq_off = (u32)(seq - s->band_min_seq);
		e->seq_hi = (u32)(seq >> 16);
		e->lba = lba;
		e->count = 1;
	}
}

static int ensure_band(struct nsave *s)
{
	while (s->band_i < s->pool.count) {
		struct nanda_pool_band *b = &s->pool.band[s->band_i];

		if (!s->slot) {
			if (b->needs_erase) {
				if (ppn_erase_band(s, b->band)) {
					dev_warn(s->dev, "erase of band %u failed: next band\n", b->band);
					s->band_i++;
					continue;
				}
				b->needs_erase = 0;
			}
			s->band_min_seq = s->seq;
			s->nidx = 0;
		}
		return 0;
	}
	return -ENOSPC;
}

/* lba: each slot's FTL block for data pages (the stripe's, or the pad list) */
static const u32 pad_lba[STRIPE_SLOTS] = {
	LBA_PAD, LBA_PAD, LBA_PAD, LBA_PAD, LBA_PAD, LBA_PAD, LBA_PAD, LBA_PAD,
	LBA_PAD, LBA_PAD, LBA_PAD, LBA_PAD, LBA_PAD, LBA_PAD, LBA_PAD, LBA_PAD,
};

static int fill_pages(struct nsave *s, struct prog_page *pg, u32 band, u32 slot0,
		      unsigned int np, const u32 *lba, bool index, u32 idx_slots, u32 max_delta)
{
	int last[2] = { -1, -1 };
	unsigned int p, sct, ce, x;
	u32 row;

	for (p = 0; p < np; p++) {
		if (nanda_vpn_phys(s->n, band * s->slots + slot0 + p * 4, &ce, &row, &x))
			return -EINVAL;
		pg[p].ce = ce;
		pg[p].row = row;
		pg[p].last_on_ce = false;
		pg[p].data = s->wbuf + p * 16384;
		pg[p].pa = s->wbuf_pa + p * 16384;
		for (sct = 0; sct < 4; sct++) {
			u32 v = p * 4 + sct;

			if (index)
				meta_index(pg[p].meta[sct], idx_slots, s->band_min_seq, max_delta);
			else
				meta_data(pg[p].meta[sct], lba[v], s->seq + v);
		}
		last[ce] = p;
	}
	for (ce = 0; ce < 2; ce++)
		if (last[ce] >= 0)
			pg[last[ce]].last_on_ce = true;
	return 0;
}

/* pad the band to its index area and write the index (n31_nand.c's close) */
static int close_band(struct nsave *s)
{
	struct prog_page pg[STRIPE_PAGES];
	u32 band, idx_slots, data_end, max_delta, idx_pages, done, bytes;
	unsigned int v;
	int r;

	if (s->band_i >= s->pool.count || !s->slot)
		return 0;
	band = s->pool.band[s->band_i].band;
	idx_slots = idx_slots_for(s->nidx + 1);
	if (s->slot + idx_slots > s->slots)
		goto next;
	data_end = s->slots - idx_slots;
	while (s->slot < data_end) {
		u32 n = min(data_end - s->slot, STRIPE_SLOTS);

		memset(s->wbuf, 0, n * 4096);
		r = fill_pages(s, pg, band, s->slot, n / 4, pad_lba, false, 0, 0);
		if (!r)
			r = ppn_program_pages(s, pg, n / 4);
		if (r)
			return r;
		for (v = 0; v < n; v++)
			idx_record(s, LBA_PAD, s->seq + v);
		s->slot += n;
		s->seq += n;
	}
	memset(&s->idx[s->nidx], 0, sizeof(s->idx[0]));
	max_delta = (u32)(s->seq + 1 - s->band_min_seq);
	idx_pages = idx_slots / 4;
	bytes = (s->nidx + 1) * sizeof(struct nanda_run);
	for (done = 0; done < idx_pages; done += min(idx_pages - done, STRIPE_PAGES)) {
		u32 chunk = min(idx_pages - done, STRIPE_PAGES), off = done * 16384;

		memset(s->wbuf, 0, chunk * 16384);
		if (off < bytes)
			memcpy(s->wbuf, (u8 *)s->idx + off, min(bytes - off, chunk * 16384));
		r = fill_pages(s, pg, band, data_end + done * 4, chunk, pad_lba, true, idx_slots, max_delta);
		if (!r)
			r = ppn_program_pages(s, pg, chunk);
		if (r)
			return r;
	}
	s->seq += idx_slots + 1;
	s->closed++;
	dev_info(s->dev, "band %u closed (%u runs, seq 0x%llx)\n", band, s->nidx, s->seq);
next:
	s->band_i++;
	s->slot = 0;
	s->nidx = 0;
	return 0;
}

/* the stripe to the flash: 16 slots, padded with the pad block */
static int flush_stripe(struct nsave *s)
{
	struct prog_page pg[STRIPE_PAGES];
	u8 *saved;
	unsigned int v, attempt;
	int r;

	if (!s->nstripe)
		return 0;
	for (v = s->nstripe; v < STRIPE_SLOTS; v++) {
		memset(s->wbuf + v * 4096, 0, 4096);
		s->stripe_blk[v] = NO_VPN;
		s->stripe_lba[v] = LBA_PAD;
	}
	if (s->slot && s->slot + STRIPE_SLOTS + idx_slots_for(s->nidx + STRIPE_SLOTS + 1) > s->slots) {
		saved = kmalloc(STRIPE_SLOTS * 4096, GFP_KERNEL);
		if (!saved)
			return -ENOMEM;
		memcpy(saved, s->wbuf, STRIPE_SLOTS * 4096);
		r = close_band(s);
		if (r) {
			dev_warn(s->dev, "band close failed (%d): next band\n", r);
			s->band_i++;
			s->slot = 0;
			s->nidx = 0;
		}
		memcpy(s->wbuf, saved, STRIPE_SLOTS * 4096);
		kfree(saved);
	}
	for (attempt = 0; attempt < 2; attempt++) {
		u32 band;

		if (ensure_band(s)) {
			dev_err(s->dev, "write pool used up (%u bands): not saved\n", s->pool.count);
			return -ENOSPC;
		}
		band = s->pool.band[s->band_i].band;
		r = fill_pages(s, pg, band, s->slot, STRIPE_PAGES, s->stripe_lba, false, 0, 0);
		if (!r)
			r = ppn_program_pages(s, pg, STRIPE_PAGES);
		if (!r) {
			for (v = 0; v < STRIPE_SLOTS; v++) {
				if (s->stripe_blk[v] != NO_VPN)
					s->ovl[s->stripe_blk[v]] = band * s->slots + s->slot + v;
				idx_record(s, s->stripe_lba[v], s->seq + v);
			}
			s->slot += STRIPE_SLOTS;
			s->seq += STRIPE_SLOTS;
			s->nstripe = 0;
			if (s->slot + STRIPE_SLOTS + idx_slots_for(s->nidx + STRIPE_SLOTS + 1) > s->slots &&
			    close_band(s)) {
				s->band_i++;
				s->slot = 0;
				s->nidx = 0;
			}
			return 0;
		}
		dev_warn(s->dev, "program failed in band %u at slot %u: next band\n", band, s->slot);
		s->band_i++;
		s->slot = 0;
		s->nidx = 0;
	}
	return -EIO;
}

/* ---- The file's blocks ------------------------------------------------ */

static int find_stripe(struct nsave *s, u32 blk)
{
	int i;

	for (i = (int)s->nstripe - 1; i >= 0; i--)
		if (s->stripe_blk[i] == blk)
			return i;
	return -1;
}

/* file block blk as it is now: in the stripe, written this start, or on the volume */
static int read_file_block(struct nsave *s, u32 blk, u8 *out)
{
	unsigned int ce, sct;
	u32 meta[4][4], row;
	int i = find_stripe(s, blk), r;

	if (i >= 0) {
		memcpy(out, s->wbuf + i * 4096, 4096);
		return 0;
	}
	if (s->ovl[blk] == NO_VPN)
		return nanda_read_block(s->n, s->vol[blk], out);
	r = nanda_vpn_phys(s->n, s->ovl[blk], &ce, &row, &sct);
	if (!r)
		r = nanda_read_page(s->n, ce, row, meta, s->page);
	if (!r && meta[sct][2] != s->ftl[blk])
		r = -EIO;		/* not the page this start wrote */
	if (!r)
		memcpy(out, s->page + sct * 4096, 4096);
	return r;
}

static int write_file_block(struct nsave *s, u32 blk, unsigned int off, const u8 *in,
			    unsigned int len)
{
	int i = find_stripe(s, blk), r;

	if (i < 0) {
		if (s->nstripe == STRIPE_SLOTS) {
			r = flush_stripe(s);
			if (r)
				return r;
		}
		i = s->nstripe;
		if (off || len != 4096) {
			r = read_file_block(s, blk, s->wbuf + i * 4096);
			if (r)
				return r;
		}
		s->stripe_blk[i] = blk;
		s->stripe_lba[i] = s->ftl[blk];
		s->nstripe++;
	}
	memcpy(s->wbuf + i * 4096 + off, in, len);
	s->writes++;
	if (s->nstripe == STRIPE_SLOTS)
		return flush_stripe(s);
	return 0;
}

/* ---- The block device ------------------------------------------------- */

static blk_status_t nsave_queue_rq(struct blk_mq_hw_ctx *hctx, const struct blk_mq_queue_data *bd)
{
	struct request *rq = bd->rq;
	struct nsave *s = hctx->queue->queuedata;
	sector_t pos = blk_rq_pos(rq);
	enum req_op op = req_op(rq);
	struct req_iterator iter;
	blk_status_t sts = BLK_STS_OK;
	struct bio_vec bv;
	u8 *tmp = NULL;

	blk_mq_start_request(rq);
	if (op != REQ_OP_READ && op != REQ_OP_WRITE && op != REQ_OP_FLUSH) {
		blk_mq_end_request(rq, BLK_STS_NOTSUPP);
		return BLK_STS_OK;
	}
	mutex_lock(&s->lock);
	nanda_lock(s->n);
	if (s->broken) {
		sts = BLK_STS_IOERR;
		goto out;
	}
	if (op == REQ_OP_FLUSH) {
		if (flush_stripe(s))
			sts = BLK_STS_IOERR;
		goto out;
	}
	if (op == REQ_OP_READ) {
		tmp = kmalloc(4096, GFP_NOIO);
		if (!tmp) {
			sts = BLK_STS_RESOURCE;
			goto out;
		}
	}
	rq_for_each_segment(bv, rq, iter) {
		u8 *buf = bvec_kmap_local(&bv);
		unsigned int done = 0;

		while (done < bv.bv_len) {
			unsigned int off = (pos & 7) * 512, len = min(bv.bv_len - done, 4096 - off);
			u32 blk = pos >> 3;

			if (blk >= s->nblocks) {
				sts = BLK_STS_IOERR;
				break;
			}
			if (op == REQ_OP_READ) {
				if (read_file_block(s, blk, tmp)) {
					sts = BLK_STS_IOERR;
					break;
				}
				memcpy(buf + done, tmp + off, len);
			} else if (write_file_block(s, blk, off, buf + done, len)) {
				sts = BLK_STS_IOERR;
				break;
			}
			done += len;
			pos += len >> 9;
		}
		kunmap_local(buf);
		if (sts)
			break;
	}
	if (!sts && op == REQ_OP_WRITE && (rq->cmd_flags & REQ_FUA) && flush_stripe(s))
		sts = BLK_STS_IOERR;
out:
	nanda_unlock(s->n);
	mutex_unlock(&s->lock);
	kfree(tmp);
	blk_mq_end_request(rq, sts);
	return BLK_STS_OK;
}

static const struct blk_mq_ops nsave_mq_ops = {
	.queue_rq = nsave_queue_rq,
};

/* NANDSAVE_SET_BLOCKS: the save file's 4 KB blocks of the volume, in file
 * order, once; each must be mapped, distinct and inside the FTL's size */
struct nandsave_blocks {
	__u32 count;
	__u32 flags;
	__u64 blocks;
};
#define NANDSAVE_SET_BLOCKS	_IOW('N', 0x53, struct nandsave_blocks)

static int cmp_u32(const void *a, const void *b)
{
	u32 x = *(const u32 *)a, y = *(const u32 *)b;

	return x < y ? -1 : x > y;
}

static int set_blocks(struct nsave *s, const struct nandsave_blocks __user *arg)
{
	struct nandsave_blocks b;
	u32 i, vpn, *sorted = NULL;
	int r = -EINVAL;

	if (copy_from_user(&b, arg, sizeof(b)))
		return -EFAULT;
	if (!b.count || b.count > SAVE_MAX_BLOCKS || b.flags)
		return -EINVAL;
	mutex_lock(&s->lock);
	if (s->nblocks) {
		r = -EBUSY;
		goto out;
	}
	s->vol = vmalloc(b.count * sizeof(u32));
	s->ftl = vmalloc(b.count * sizeof(u32));
	s->ovl = vmalloc(b.count * sizeof(u32));
	sorted = vmalloc(b.count * sizeof(u32));
	r = -ENOMEM;
	if (!s->vol || !s->ftl || !s->ovl || !sorted)
		goto bad;
	r = -EFAULT;
	if (copy_from_user(s->vol, u64_to_user_ptr(b.blocks), b.count * sizeof(u32)))
		goto bad;
	r = -EINVAL;
	nanda_lock(s->n);
	for (i = 0; i < b.count; i++) {
		if (nanda_lookup(s->n, s->vol[i], &vpn, &s->ftl[i]) ||
		    (s->pool.reported_lba && s->ftl[i] >= s->pool.reported_lba)) {
			nanda_unlock(s->n);
			dev_err(s->dev, "save file block %u (volume block %u) is not on the map\n",
				i, s->vol[i]);
			goto bad;
		}
		s->ovl[i] = NO_VPN;
	}
	nanda_unlock(s->n);
	memcpy(sorted, s->vol, b.count * sizeof(u32));
	sort(sorted, b.count, sizeof(u32), cmp_u32, NULL);
	for (i = 1; i < b.count; i++)
		if (sorted[i] == sorted[i - 1]) {
			dev_err(s->dev, "save file block list repeats volume block %u\n", sorted[i]);
			goto bad;
		}
	vfree(sorted);
	s->nblocks = b.count;
	set_capacity_and_notify(s->disk, (sector_t)b.count * 8);
	dev_info(s->dev, "/dev/nandsave: %u KB of the volume, saved to %u granted bands\n",
		 b.count * 4, s->pool.count);
	mutex_unlock(&s->lock);
	return 0;
bad:
	vfree(sorted);
	vfree(s->vol);
	vfree(s->ftl);
	vfree(s->ovl);
	s->vol = s->ftl = s->ovl = NULL;
out:
	mutex_unlock(&s->lock);
	return r;
}

static int nsave_ioctl(struct block_device *bdev, blk_mode_t mode, unsigned int cmd,
		       unsigned long arg)
{
	struct nsave *s = bdev->bd_disk->private_data;

	if (cmd == NANDSAVE_SET_BLOCKS)
		return set_blocks(s, (const struct nandsave_blocks __user *)arg);
	return -ENOTTY;
}

static const struct block_device_operations nsave_fops = {
	.owner = THIS_MODULE,
	.ioctl = nsave_ioctl,
};

static ssize_t save_stats_show(struct device *dev, struct device_attribute *attr, char *buf)
{
	struct nsave *s = dev_to_disk(dev)->private_data;

	return sysfs_emit(buf, "blocks %u bands %u band %u slot %u seq 0x%llx writes %llu pages %llu erased %llu closed %llu stripe %u%s\n",
			  s->nblocks, s->pool.count, s->band_i, s->slot, s->seq, s->writes,
			  s->prog_pages, s->erased, s->closed, s->nstripe, s->broken ? " broken" : "");
}
static DEVICE_ATTR_RO(save_stats);
static struct attribute *nsave_attrs[] = { &dev_attr_save_stats.attr, NULL };
static const struct attribute_group nsave_group = { .attrs = nsave_attrs };
static const struct attribute_group *nsave_groups[] = { &nsave_group, NULL };

/* before a restart (hold Home): what is in the stripe goes to the flash */
static int nsave_reboot(struct notifier_block *nb, unsigned long action, void *data)
{
	struct nsave *s = the_save;

	if (s && mutex_trylock(&s->lock)) {
		nanda_lock(s->n);
		if (s->nstripe && flush_stripe(s))
			dev_err(s->dev, "the last changes could not be saved\n");
		nanda_unlock(s->n);
		mutex_unlock(&s->lock);
	}
	return NOTIFY_DONE;
}

/* Holding Home restarts the iPod with emergency_restart(), which calls no
 * reboot notifiers: buttons.c first syncs the file systems (what ext4 has
 * not written yet reaches /dev/nandsave) and then calls this for the last
 * stripe. */
bool nano7_save_active(void)
{
	struct nsave *s = READ_ONCE(the_save);

	return s && READ_ONCE(s->nblocks);	/* a file registered (NANDSAVE_SET_BLOCKS) */
}

void nano7_save_flush(void)
{
	nsave_reboot(NULL, 0, NULL);
}

static struct notifier_block nsave_reboot_nb = {
	.notifier_call = nsave_reboot,
	.priority = 200,
};

/* ---- The self-test (n31_nand.c nand_wr_selftest) ---------------------- */

static void run_selftest(struct nsave *s)
{
	struct prog_page pg[STRIPE_PAGES];
	struct nanda_pool_band *b = &s->pool.band[0];
	u32 meta[4][4], *w, bad_words = 0, bad_meta = 0, p, k, x;
	int r;

	nanda_lock(s->n);
	if (b->needs_erase && (r = ppn_erase_band(s, b->band))) {
		dev_err(s->dev, "self-test: erase of band %u failed (%d)\n", b->band, r);
		goto out;
	}
	for (p = 0; p < STRIPE_PAGES; p++) {
		w = (u32 *)(s->wbuf + p * 16384);
		for (k = 0; k < 4096; k++)
			w[k] = 0xa55a0000u ^ (p << 20) ^ (k * 0x01010101u);
	}
	r = fill_pages(s, pg, b->band, 0, STRIPE_PAGES, pad_lba, false, 0, 0);
	if (!r)
		r = ppn_program_pages(s, pg, STRIPE_PAGES);
	if (r) {
		dev_err(s->dev, "self-test: program of band %u failed (%d)\n", b->band, r);
		goto erase;
	}
	for (p = 0; p < STRIPE_PAGES; p++) {
		memset(meta, 0, sizeof(meta));
		if (nanda_read_page(s->n, pg[p].ce, pg[p].row, meta, s->page)) {
			bad_words += 4096;
			continue;
		}
		w = (u32 *)(s->wbuf + p * 16384);
		for (k = 0; k < 4096; k++)
			bad_words += ((u32 *)s->page)[k] != w[k];
		for (x = 0; x < 16; x++)
			bad_meta += meta[x / 4][x % 4] != pg[p].meta[x / 4][x % 4];
	}
erase:
	r = ppn_erase_band(s, b->band);
	dev_info(s->dev, "self-test %s: band %u, %u of 16384 words and %u of 64 metadata words differ, erased again: %d\n",
		 !bad_words && !bad_meta && !r ? "PASSED" : "FAILED", b->band, bad_words, bad_meta, r);
out:
	nanda_unlock(s->n);
}

/* ---- Start ------------------------------------------------------------ */

static int __init nsave_init(void)
{
	struct queue_limits lim = {
		.logical_block_size = 512,
		.physical_block_size = 4096,
		.max_hw_sectors = 256,
		.features = BLK_FEAT_WRITE_CACHE | BLK_FEAT_FUA,
	};
	struct nanda *n = nanda_get();
	struct nsave *s;
	u32 i;
	int r;

	if (!n || !nanda_pool(n)->count)
		return 0;		/* no write pool: read-only, as without this file */
	for (i = 0; i < nanda_pool(n)->count; i++) {
		u32 band = nanda_pool(n)->band[i].band;

		if (band < 4 || band >= nanda_die_blocks(n) || nanda_band_live(n, band)) {
			/* the grant and the map disagree: trust neither */
			dev_err(nanda_device(n), "saving off: granted band %u %s\n", band,
				band < 4 || band >= nanda_die_blocks(n) ? "is out of range" :
				"holds data of the volume");
			return 0;
		}
	}
	if (nanda_read_mode(n) != 4) {
		dev_err(nanda_device(n), "saving off: flash reads are not DMA (mode %u)\n",
			nanda_read_mode(n));
		return 0;
	}
	if (!enable) {
		pr_info("nandsave: write pool there, saving off (nano7_save.enable=0)\n");
		return 0;
	}
	s = kzalloc(sizeof(*s), GFP_KERNEL);
	if (!s)
		return -ENOMEM;
	mutex_init(&s->lock);
	s->n = n;
	s->dev = nanda_device(n);
	s->fmc = nanda_fmc(n);
	s->pool = *nanda_pool(n);
	s->seq = s->pool.start_seq;
	s->slots = nanda_vblk_pages(n) * 4;
	s->wbuf = dmam_alloc_coherent(s->dev, STRIPE_SLOTS * 4096, &s->wbuf_pa, GFP_KERNEL);
	s->prep = dmam_alloc_coherent(s->dev, 1024, &s->prep_pa, GFP_KERNEL);
	s->page = kmalloc(16384, GFP_KERNEL);
	s->idx = vzalloc(INDEX_MAX * sizeof(*s->idx));
	if (!s->wbuf || !s->prep || !s->page || !s->idx || s->slots != 4096) {
		dev_err(s->dev, "saving off: %s\n", s->slots != 4096 ? "unexpected band size" : "no memory");
		return 0;
	}
	if (selftest) {
		run_selftest(s);
		return 0;
	}
	s->tags.ops = &nsave_mq_ops;
	s->tags.nr_hw_queues = 1;
	s->tags.queue_depth = 4;
	s->tags.numa_node = NUMA_NO_NODE;
	s->tags.flags = BLK_MQ_F_BLOCKING;
	r = blk_mq_alloc_tag_set(&s->tags);
	if (r)
		return 0;
	s->disk = blk_mq_alloc_disk(&s->tags, &lim, s);
	if (IS_ERR(s->disk)) {
		blk_mq_free_tag_set(&s->tags);
		return 0;
	}
	s->disk->major = register_blkdev(0, "nandsave");
	s->disk->first_minor = 0;
	s->disk->minors = 1;
	s->disk->fops = &nsave_fops;
	s->disk->private_data = s;
	snprintf(s->disk->disk_name, sizeof(s->disk->disk_name), "nandsave");
	set_capacity(s->disk, 0);
	r = device_add_disk(s->dev, s->disk, nsave_groups);
	if (r) {
		put_disk(s->disk);
		blk_mq_free_tag_set(&s->tags);
		return 0;
	}
	the_save = s;
	register_reboot_notifier(&nsave_reboot_nb);
	dev_info(s->dev, "saving on: %u granted bands (%u MB), sequence from 0x%llx\n",
		 s->pool.count, s->pool.count * 16, s->seq);
	return 0;
}
late_initcall(nsave_init);
