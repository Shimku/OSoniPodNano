// SPDX-License-Identifier: GPL-2.0-only
/*
 * The iPod nano 7G's GPU, a PowerVR MBX Lite, as /dev/mbx (first version:
 * draws a scene into the screen's framebuffer).
 *
 * Nothing here runs at boot: the GPU is powered and set up the first time
 * a program opens /dev/mbx, so Android, Sailfish, Chat and the Linux shell
 * are exactly as before unless something asks for the GPU.
 *
 * What a scene is: the program gives the words for the GPU's tile
 * accelerator (TA) in the S5L8740's own format, cut into segments (the
 * driver rings the doorbell after each segment, as the iPod's own GL
 * driver does after each draw), and a background colour. The driver:
 *   1. sets up the TA for the 240 x 432 screen (30 x 27 tiles of 8 x 16),
 *      starts it (+0x800 = 1), streams the words with the FIFO's flow
 *      control, ends the list (0xf0000000) and waits for TA done (0x10);
 *   2. marks the region records (the last one 0xc0000000, the others
 *      0x40000000), programs the image synthesis processor (ISP) with the
 *      render target = the framebuffer at 0x0be00000 (32-bit ARGB, stride
 *      240 pixels) and starts it (real chip: +0x680 = 1; NanoEmu: +0x6ec),
 *      then waits for job done (0x44);
 * so the picture is on the screen the next time the panel is refreshed.
 *
 * Second version (for a GL library, android/gpu): buffer objects (GPU
 * memory a program maps with mmap() on /dev/mbx and fills, for textures
 * in the GPU's twiddled order or as a render target), and NANO7_MBX_SCENE2,
 * whose render target is either the screen or a buffer object (any of the
 * render formats, a stride, a size up to the screen's). A program that
 * draws the screen this way can take it over (flag 1): while its file is
 * open, fb565_lite stops copying Android's RGB565 frame to the panel, so
 * the two never overwrite each other; closing the file (also when the
 * program dies) gives the screen back and fb565_lite redraws all of it.
 * The panel's status rows at the bottom (nano7_lcd_band) are never drawn.
 * The third target, MBX_FB565, is Android's own RGB565 frame (fb565_lite's
 * buffer, which fb565_lite keeps copying to the panel as before): a GL
 * library can draw there what software GL drew before, and the way to the
 * screen stays the same. Its CPU cache lines are cleaned before and
 * dropped after each scene, so fb565_lite reads what the GPU wrote.
 *
 * Where everything comes from (all of it written by nfzerox for the iOS
 * kernel on this iPod: xnu/iokit/Drivers/KernelBuiltIn/ARM/AppleARMPlatform/
 * n31_mbx_hw.c and n31_mbx_hw.h in iOSOniPodNano, MIT): the power-domain
 * wake (PSC modes 6, 5, 3), clock ungating, the 16-pass reset, identify
 * (0xb105f00d), the GPU's MMU (8 page tables, 32 MiB), the parameter
 * allocator and its 0x68-byte template, the region records, the cold-boot
 * prefix the real chip needs before its first TA start, the TA and ISP
 * register lists and their order, and the status bits. The TA register
 * values match a frame of the iPod's own GL driver captured in NanoEmu
 * (mbx-gltest-frame.txt in NanoEmu's research notes).
 */
#include <linux/bitmap.h>
#include <linux/delay.h>
#include <linux/dma-mapping.h>
#include <linux/fs.h>
#include <linux/io.h>
#include <linux/iopoll.h>
#include <linux/miscdevice.h>
#include <linux/mm.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/vmalloc.h>

/* ---- the user interface (also in initramfs/mbxtest.c) ---- */
struct nano7_mbx_info {
	__u32 id, rev, emu, scenes_ok, scenes_fail, last_err;
	__u32 tex_va, tex_bytes;	/* the texture area, in GPU addresses */
};
struct nano7_mbx_scene {
	__u32 nwords;		/* TA words */
	__u32 nsegs;		/* segments: doorbell after each */
	__u64 words;		/* user pointer to nwords __u32 */
	__u64 segs;		/* user pointer to nsegs __u32 (lengths, summing to nwords) */
	__u32 bg;		/* ISP background word (+0x63c), 0 = as iOS */
	__u32 flags;		/* 0 */
};
#define NANO7_MBX_INFO	_IOR('M', 0, struct nano7_mbx_info)
#define NANO7_MBX_SCENE	_IOW('M', 1, struct nano7_mbx_scene)
struct nano7_mbx_tex {
	__u32 offset;		/* into the texture area */
	__u32 len;
	__u64 data;		/* user pointer to len bytes, copied in */
};
#define NANO7_MBX_TEX	_IOW('M', 2, struct nano7_mbx_tex)
struct nano7_mbx_bo {
	__u32 size;		/* in: bytes (rounded up to pages) */
	__u32 handle;		/* out */
	__u32 gpu_va;		/* out: its GPU address */
	__u32 pad;
	__u64 mmap_off;		/* out: the offset to mmap() it at */
};
#define NANO7_MBX_BO_NEW	_IOWR('M', 3, struct nano7_mbx_bo)
#define NANO7_MBX_BO_FREE	_IOW('M', 4, __u32)
struct nano7_mbx_scene2 {
	__u32 nwords, nsegs;
	__u64 words, segs;
	__u32 bg;		/* ISP background word (+0x63c), 0 = as iOS */
	__u32 target;		/* 0 = the screen, else a buffer object's handle */
	__u32 offset;		/* buffer targets: bytes into the buffer */
	__u32 stride;		/* buffer targets: bytes a row, a multiple of 4 */
	__u32 fmt;		/* buffer targets: +0x650 (0xe ARGB8888, 1 RGB565, 2 ARGB4444, 3 ARGB1555) */
	__u32 width, height;	/* buffer targets: pixels, up to 240 x 432 */
	__u32 flags;		/* screen: SCENE2_OWN = take the screen over while open */
};
#define NANO7_MBX_SCENE2	_IOW('M', 5, struct nano7_mbx_scene2)
#define SCENE2_OWN	1u
#define MBX_FB565	0xffffffffu	/* target: Android's RGB565 frame */
#define MAX_WORDS	(64 * 1024)
#define MAX_SEGS	4096

/* ---- the GPU's memory layout (n31_mbx_hw.h) ---- */
#define TOTAL_PAGES	8192u		/* 32 MiB of GPU virtual space */
#define PB_PAGES	16u		/* tile pointers + region array */
#define AUX_PAGES	4u		/* parameter allocator workspace */
#define PARAM_DATA	128u
#define PARAM_PAGES	(PARAM_DATA + 2u)
#define DYN_FIRST	160u
#define PB_VA		(1u << 12)
#define SCENE_OFF	0x4004u
#define SCENE_VA	(PB_VA + SCENE_OFF)
#define AUX_VA		((1u + PB_PAGES) << 12)
#define PARAM_VA	((1u + PB_PAGES + AUX_PAGES) << 12)
#define FB_PA		0x0be00000u
#define FB_BYTES	(240u * 432u * 4u)
#define FB_PAGES	((FB_BYTES + 4095u) >> 12)
#define FB_VA		(DYN_FIRST << 12)
/* textures: 64 pages of their own, at 2 MiB in GPU addresses (above
 * everything else), filled with NANO7_MBX_TEX; layer word 1 of a draw
 * carries (address >> 7). Separate pages: the GPU's MMU joins them. */
#define TEX_PAGES	64u
#define TEX_VA		(512u << 12)
/* buffer objects: GPU pages from BO_FIRST up, at most BO_MAX_PAGES a
 * buffer and BO_ALL_PAGES (12 MiB) in all; mmap offsets in BO_SLOT pages */
#define BO_FIRST	((TEX_VA >> 12) + TEX_PAGES)
#define BO_MAX_PAGES	1024u
#define BO_ALL_PAGES	3072u
#define BO_SLOT		1024u
#define BO_HANDLES	256u

/* the screen: 240 x 432, 30 x 27 tiles of 8 x 16 */
#define SW		240u
#define SH		432u
#define NX		((SW + 7u) / 8u)
#define NY		((SH + 15u) / 16u)

/* status bits (+0x12c) */
#define RENDER_DONE	0x10u
#define JOB_DONE	0x44u
#define OVERFLOW_BIT	0x20u

static const u32 param_template[0x68 / 4] = {
	0xe0000000u, 0x00000000u, 0x00000000u, 0x00000000u,
	0x02200e80u, 0, 0, 0, 0, 0, 0,
	0x3f800000u, 0x3f800000u, 0x3f800000u, 0x3f800000u,
	0x3f800000u, 0x3f800000u, 0, 0, 0, 0, 0, 0, 0, 0, 0
};

/* the cold-boot VGP/TA prefix (n31_mbx_hw.c gMbxPrefix): streamed before
 * the first TA start on the real chip, with the tile region word as its
 * second word; NanoEmu does not need it */
static const u32 mbx_prefix[] = {
	0x10000010u, 0x2003801au, 0x80000004u, 0x01000700u, 0x90000007u, 0xe4e4e408u,
	0x4c440000u, 0xe4e4e408u, 0x4c840010u, 0xe4e4e408u, 0x4d040020u, 0xe4e4e408u,
	0x4e040030u, 0xe4e4c601u, 0x07c1000fu, 0xe4e4e401u, 0x03c20003u, 0xe4e4e408u,
	0x14461003u, 0xe4e4e408u, 0x14861013u, 0x80000008u, 0x00000c08u, 0x9008000cu,
	0xe4e4e408u, 0x410400a0u, 0xe4e4e408u, 0x40440080u, 0xe4e4e408u, 0x40840090u,
	0xe4e4e408u, 0x420400b0u, 0xe4aaaa4au, 0x67ca0000u, 0x80000010u, 0x0660180du,
	0x900d0018u, 0xe4e4aa01u, 0x53c10004u, 0xe400e40au, 0x57c60044u, 0xe455e409u,
	0x57c60045u, 0xe4e4ff04u, 0x57ca0053u, 0xe400e404u, 0x4bc60055u, 0xe455e404u,
	0x57c60055u, 0xe400ff22u, 0x53c10073u, 0xe4e4e404u, 0x4bca0042u, 0xe455ff22u,
	0x53c10073u, 0xe4e4e404u, 0x57ca0045u, 0xe400e402u, 0x004a0032u, 0xe455e402u,
	0x008a0035u, 0x80000020u, 0x06501e1eu, 0x901e001eu, 0xe4e4e408u, 0x150600d0u,
	0x80000040u, 0x0500291fu, 0x901f0029u, 0x5500e403u, 0x57d45cc1u, 0xe4e4e412u,
	0x47c2000cu, 0xe4e4e401u, 0x6bc11006u, 0xe4e4e401u, 0x6fc11007u, 0xe4e4e401u,
	0x4bc11004u, 0xe4e4e405u, 0x77c20000u, 0xe4e4e407u, 0x444600c5u, 0xe4e4e407u,
	0x448600d5u, 0xe4e4e407u, 0x450600e5u, 0xe4e4e404u, 0x43ca000du, 0xe4e4e401u,
	0x77c11008u, 0x80000080u, 0x00803533u, 0x90330035u, 0xe4e4e407u, 0x57ca0011u,
	0xe4e4e406u, 0x57c20005u, 0xe4e4e404u, 0x47ca0051u, 0x80000100u, 0x05103c36u,
	0x9036003cu, 0xe4e4e402u, 0x73c6404cu, 0xe4e4e404u, 0x57c680ebu, 0xe4e4e407u,
	0x5bc680c1u, 0xe4e4e403u, 0x4be682dau, 0xe4e4e412u, 0x47c2000cu, 0xe400e40au,
	0x5bc64036u, 0xe4e4e403u, 0x4bea0256u, 0x80000200u, 0x05105141u, 0x90410051u,
	0xe4e4e402u, 0x73c6404cu, 0xe4e4e442u, 0x57c9800bu, 0xe4e4e407u, 0x5fca0055u,
	0xe4e4e40au, 0x5fc65067u, 0xe4e4e406u, 0x5bc20007u, 0xe4e4e410u, 0x5fca0067u,
	0xe4e4e404u, 0x5bca0065u, 0xe4e4e407u, 0x5fc69017u, 0xe4e4e407u, 0x63ca0061u,
	0xe4e4e405u, 0x5fc20007u, 0xe400e40au, 0x5bc64038u, 0xe4e4e404u, 0x57ca007au,
	0xe4e4e403u, 0x4be682d5u, 0xe4e4e404u, 0x57ca007bu, 0xe4e4e404u, 0x57c680e5u,
	0xe4e4e412u, 0x47c2000cu, 0xe4e4e403u, 0x4bea0256u, 0x80000400u, 0x01106363u,
	0x90630063u, 0xe4e4c601u, 0x07c10004u, 0x80000800u, 0x05506865u, 0x90650068u,
	0xe4e4e401u, 0x03c00000u, 0xe455c604u, 0x07c40042u, 0xe4e4e401u, 0x0fc00003u,
	0xe4e4e401u, 0x13c00004u, 0x80001000u, 0x00806969u, 0x90690069u, 0xe4e4e401u,
	0x0fc00003u, 0x80002000u, 0x00806e6eu, 0x906e006eu, 0xe4e4e401u, 0x13c00004u,
	0x80004000u, 0x05507473u, 0x90730074u, 0xe4e4aa04u, 0x57c9009bu, 0xe4e4e433u,
	0x0a020005u, 0xa0100011u, 0x00000000u, 0x00000000u, 0x3f800000u, 0x3f800000u,
	0x00000000u, 0x00000000u, 0xbf800000u, 0x3f800000u, 0xa0530054u, 0x00000000u,
	0x00000000u, 0x3f800000u, 0x00000000u, 0x40e00000u, 0x3f808084u, 0x40e00000u,
	0x40e00000u, 0xa0660066u, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u,
};

struct mbx {
	struct device *dev;
	void __iomem *core, *fifo, *bell, *psc, *clk;
	struct mutex lock;
	bool ready, emu, prefix_pending;
	u32 id, rev, fifo_free, since_rearm, scenes_ok, scenes_fail;
	int last_err;
	/* the GPU's memory (coherent: no cache lines to clean) */
	u32 *pt[8];
	dma_addr_t pt_pa[8];
	u32 *pb;
	dma_addr_t pb_pa;
	u32 *aux;
	dma_addr_t aux_pa;
	u32 *param[PARAM_PAGES];
	dma_addr_t param_pa[PARAM_PAGES];
	u8 *tex[TEX_PAGES];		/* the NANO7_MBX_TEX area: made on its first use */
	dma_addr_t tex_pa[TEX_PAGES];
	bool tex_ready;
	u32 *words, *segs;		/* the scene being sent */
	u32 words_cap;			/* words that fit in words (grown as scenes need) */
	/* buffer objects, by handle (1..BO_HANDLES-1) */
	struct mbx_bo *bo[BO_HANDLES];
	unsigned long va_used[(8192u - BO_FIRST + BITS_PER_LONG - 1) / BITS_PER_LONG];
	u32 bo_pages;
	struct file *owner;		/* the file that has the screen (SCENE2_OWN) */
	u32 fb565_first;		/* GPU page of Android's RGB565 frame, 0 = not mapped */
	u32 fb565_pages;
	dma_addr_t fb565_dma;
};

struct mbx_bo {
	struct file *file;		/* its owner: freed when that file closes */
	u32 npages, first;		/* GPU page of its start (VA = first << 12) */
	void **cpu;
	dma_addr_t *pa;
};

/* lcd.c: the status rows at the bottom; set while the GPU draws the screen */
extern int nano7_lcd_band;
extern int nano7_lcd_gpu;
#include "nano7-fb565.h"

static struct mbx *the_mbx;

#define CORE(m, o)	((m)->core + (o))
static inline u32 core_r(struct mbx *m, u32 o) { return readl(CORE(m, o)); }
static inline void core_w(struct mbx *m, u32 o, u32 v) { writel(v, CORE(m, o)); }
static inline u32 psc_r(struct mbx *m, u32 o) { return readl(m->psc + o); }
static inline void psc_w(struct mbx *m, u32 o, u32 v) { writel(v, m->psc + o); }
static inline u32 clk_r(struct mbx *m, u32 o) { return readl(m->clk + o); }
static inline void clk_w(struct mbx *m, u32 o, u32 v) { writel(v, m->clk + o); }

/* the GPU page table entry for GPU page p: the physical page, 0 = none */
static void pte_set(struct mbx *m, u32 p, u32 pa)
{
	m->pt[p >> 10][p & 1023u] = pa & ~0xfffu;
}

static int wait_any(struct mbx *m, u32 o, u32 mask, u32 us)
{
	u32 v;

	return readl_poll_timeout_atomic(CORE(m, o), v, v & mask, 1, us);
}

static int wait_clear(struct mbx *m, u32 o, u32 mask, u32 us)
{
	u32 v;

	return readl_poll_timeout_atomic(CORE(m, o), v, !(v & mask), 1, us);
}

static bool identify(struct mbx *m)
{
	u32 sig;

	m->id = core_r(m, 0xf00);
	m->rev = core_r(m, 0xf10);
	if (core_r(m, 0xff0) == 0xb105f00du)
		return true;
	sig = (core_r(m, 0xff0) & 0xffu) | ((core_r(m, 0xff4) & 0xffu) << 8) |
	      ((core_r(m, 0xff8) & 0xffu) << 16) | ((core_r(m, 0xffc) & 0xffu) << 24);
	return sig == 0xb105f00du || m->id == 0x01020003u;
}

static void mbx_reset(struct mbx *m, u32 us, u32 passes)
{
	u32 i;

	for (i = 0; i < passes; i++) {
		core_w(m, 0x134, 0xffff);
		core_w(m, 0x080, 0x111);
		udelay(us);
		core_w(m, 0x080, 0);
		udelay(us);
	}
}

static void ungate(struct mbx *m)
{
	clk_w(m, 0x58, clk_r(m, 0x58) & ~(1u << 12));
	clk_w(m, 0x68, clk_r(m, 0x68) & ~((1u << 17) | 0xe0u));
	udelay(100);
}

static void power_wake(struct mbx *m)
{
	static const struct { u32 mode, param; } domains[3] = {
		{ 6, 0x00140065u }, { 5, 0x001d00e2u }, { 3, 0x00330080u },
	};
	u32 i, bit, v;

	ungate(m);
	if (identify(m))
		return;
	for (i = 0; i < 3; i++) {
		bit = 1u << domains[i].mode;
		if (psc_r(m, 0x14) & bit) {
			psc_w(m, 0x1c, domains[i].param);
			psc_w(m, 0x100, psc_r(m, 0x100) & ~bit);
			psc_w(m, 0x0c, bit);
			readl_poll_timeout_atomic(m->psc + 0x14, v, !(v & bit), 1, 2000);
			udelay(1000);
			psc_w(m, 0x100, psc_r(m, 0x100) | bit);
		}
		ungate(m);
		if (identify(m))
			return;
	}
}

static void ev_ack(struct mbx *m, u32 bits)
{
	core_w(m, 0x130, 0);
	core_w(m, 0x134, bits);
	core_w(m, 0x130, 0x8775);
}

static void mbx_wake(struct mbx *m)
{
	core_w(m, 0x12c, 1);
	ev_ack(m, 1);
}

static bool ctx_init(struct mbx *m)
{
	bool ok;

	core_w(m, 0x134, 0x100);
	core_w(m, 0x810, 0);
	core_w(m, 0x81c, 1);
	ok = wait_any(m, 0x12c, 0x100, 25000) == 0;
	ev_ack(m, 0x100);
	return ok;
}

static bool mmu_enable(struct mbx *m)
{
	u32 i;

	for (i = 0; i < 8; i++)
		core_w(m, 0x1000 + 4 * i, (u32)m->pt_pa[i] & 0x7fffffffu);
	core_w(m, 0x1020, core_r(m, 0x1020) & ~1u);
	if (wait_clear(m, 0x1020, 0x10000, 25000))
		return false;
	core_w(m, 0x1020, core_r(m, 0x1020) | 1u);
	if (wait_clear(m, 0x1020, 0x10000, 25000) && wait_any(m, 0x1020, 0x10000, 25000))
		return false;
	return true;
}

static void tlb_invalidate(struct mbx *m)
{
	if (m->emu) {
		core_w(m, 0x1020, core_r(m, 0x1020) | 0x100);
		return;
	}
	core_w(m, 0x1020, core_r(m, 0x1020) & ~1u);
	wait_clear(m, 0x1020, 0x10000, 2000);
	core_w(m, 0x1020, core_r(m, 0x1020) | 1u);
	wait_clear(m, 0x1020, 0x10000, 2000);
}

static bool param_allocator(struct mbx *m, bool full)
{
	u32 i, first = (PARAM_VA >> 12) + 1u;
	bool ok;

	for (i = 0; i < (full ? PARAM_PAGES : 1u); i++)
		memset(m->param[i], 0, PAGE_SIZE);
	memset(m->aux, 0, AUX_PAGES * PAGE_SIZE);
	memcpy(m->param[0], param_template, sizeof(param_template));
	wmb();
	core_w(m, 0x134, 0x40);
	core_w(m, 0x824, AUX_VA);
	core_w(m, 0x828, first);
	core_w(m, 0x82c, first + PARAM_DATA);
	core_w(m, 0x838, 1);
	core_w(m, 0x83c, PARAM_VA);
	core_w(m, 0x6d8, 0x09000000u);
	ok = wait_any(m, 0x12c, 0x40, 25000) == 0;
	core_w(m, 0x134, 0x40);
	return ok;
}

static void pb_regions(struct mbx *m, u32 nx, u32 ny)
{
	u32 nt = min(nx * ny, 2048u), i;
	u32 tbl = min(nt * 4u, SCENE_OFF);
	u32 regb = min(nt * 8u, PB_PAGES * (u32)PAGE_SIZE - SCENE_OFF);
	u32 *reg = &m->pb[SCENE_OFF / 4];

	memset(m->pb, 0, tbl);
	for (i = 0; i < regb / 8u; i++) {
		reg[2 * i] = 0x22000000u;
		reg[2 * i + 1] = 0;
	}
	wmb();
}

static bool core_reinit(struct mbx *m, int mode)
{
	if (mode == 2)
		mbx_reset(m, 500, 16);
	else if (mode == 1)
		mbx_reset(m, 100, 4);
	core_w(m, 0x85c, 0x80);
	core_w(m, 0x134, 0xffff);
	core_w(m, 0x130, 0x8775);
	pb_regions(m, 40, 36);
	if (!mmu_enable(m)) {
		dev_err(m->dev, "MMU enable failed (+0x1020 %08x)\n", core_r(m, 0x1020));
		return false;
	}
	if (!param_allocator(m, mode != 1)) {
		dev_err(m->dev, "parameter allocator failed (+0x12c %08x)\n", core_r(m, 0x12c));
		return false;
	}
	if (!ctx_init(m)) {
		dev_err(m->dev, "context init failed (+0x12c %08x)\n", core_r(m, 0x12c));
		return false;
	}
	m->prefix_pending = !m->emu;
	m->since_rearm = 0;
	return true;
}

/* ---- the TA FIFO, with its flow control (up to 0x74 words queued) ---- */
static int fifo_refill(struct mbx *m)
{
	ktime_t end = ktime_add_us(ktime_get(), 25000);
	u32 st, occ;

	for (;;) {
		st = core_r(m, 0x12c);
		if (st & OVERFLOW_BIT)
			return -EOVERFLOW;
		occ = (st >> 16) & 0xffu;
		if (occ < 0x74u) {
			m->fifo_free = 0x74u - occ;
			return 0;
		}
		if (ktime_after(ktime_get(), end))
			return -ETIMEDOUT;
		cpu_relax();
	}
}

static int fifo_push(struct mbx *m, const u32 *w, u32 n)
{
	u32 i = 0, take, k;
	int r;

	while (i < n) {
		if (!m->fifo_free) {
			r = fifo_refill(m);
			if (r)
				return r;
		}
		take = min(n - i, m->fifo_free);
		for (k = 0; k < take; k++)
			writel(w[i + k], m->fifo);
		m->fifo_free -= take;
		i += take;
	}
	return 0;
}

static void doorbell(struct mbx *m)
{
	wmb();
	writel(1, m->bell);
	wmb();
}

static int wait_status(struct mbx *m, u32 bits, u32 us, u32 extra)
{
	ktime_t end = ktime_add_us(ktime_get(), us);
	u32 st;
	int r;

	for (;;) {
		st = core_r(m, 0x12c);
		if (st & OVERFLOW_BIT) {
			r = -EOVERFLOW;
			break;
		}
		if ((st & bits) == bits) {
			r = 0;
			break;
		}
		if (ktime_after(ktime_get(), end)) {
			r = -ETIMEDOUT;
			break;
		}
		usleep_range(20, 50);
	}
	if (!r && extra && (st & extra) != extra)
		wait_any(m, 0x12c, extra, 2000);
	if (extra) {
		core_w(m, 0x134, 0x0c);
		core_w(m, 0x134, 0x40);
	}
	core_w(m, 0x134, 0xffff);
	return r;
}

struct mbx_target {
	u32 va, fmt, stride_words, w, h;
};

static int run_scene(struct mbx *m, u32 nwords, u32 nsegs, u32 bg, const struct mbx_target *t)
{
	u32 nx = NX, ny = NY, nt = nx * ny, nx16 = (nx + 1u) >> 1;
	u32 region = 0x20000000u | (((nx16 - 1u) & 0x3ffu) << 14) | ((ny - 1u) & 0x3ffu);
	u32 grid = ((ny - 1u) << 16) | (nx - 1u);
	u32 ta_cfg = (0xe1u | (((nx - 1u) << 19) & 0x07f00000u) | ((ny - 1u) << 10)) & ~0x00040000u;
	u32 *reg = &m->pb[SCENE_OFF / 4];
	u32 i, off = 0, regn;
	int r;

	/* re-arm the parameter allocator every 8 scenes (as iOS) */
	if (!m->prefix_pending && m->since_rearm >= 8u) {
		if (!param_allocator(m, false) && !core_reinit(m, 2))
			return -EIO;
		m->since_rearm = 0;
	}
	core_w(m, 0x134, 0xffff);
	m->fifo_free = 0;
	pb_regions(m, nx, ny);

	if (!m->prefix_pending) {
		mbx_wake(m);
		mbx_wake(m);
		/* no answer: one recovery reset (after which the real chip
		 * wants its prefix again, as at the first scene) */
		if (!ctx_init(m) && !core_reinit(m, 2))
			return -EIO;
	}
	if (m->prefix_pending) {
		m->prefix_pending = false;
		r = fifo_push(m, &mbx_prefix[0], 1);
		if (!r)
			r = fifo_push(m, &region, 1);
		if (!r)
			r = fifo_push(m, &mbx_prefix[2], ARRAY_SIZE(mbx_prefix) - 2);
		if (r)
			return r;
	}
	mbx_wake(m);

	/* the TA: as the iPod's own GL driver sets it for this screen */
	core_w(m, 0x85c, (ta_cfg & ~0x388u) | (core_r(m, 0x85c) & 0x388u) | 0x80u);
	core_w(m, 0x840, PB_VA);
	core_w(m, 0x844, SCENE_VA);
	core_w(m, 0x84c, SW << 16);
	core_w(m, 0x850, SH << 16);
	core_w(m, 0x854, 0x3727c5acu);
	core_w(m, 0x858, 0x3727c5acu);
	m->fifo_free = 0;
	core_w(m, 0x800, 1);

	for (i = 0; i < nsegs; i++) {
		r = fifo_push(m, m->words + off, m->segs[i]);
		if (r)
			goto fail;
		off += m->segs[i];
		doorbell(m);
	}
	{
		static const u32 eol = 0xf0000000u;

		r = fifo_push(m, &eol, 1);
		if (r)
			goto fail;
	}
	mbx_wake(m);
	r = wait_status(m, RENDER_DONE, 120000, 0);
	if (r) {
		dev_err(m->dev, "TA did not finish (%d, +0x12c %08x)\n", r, core_r(m, 0x12c));
		goto fail;
	}

	/* the region records, as iOS leaves them for the ISP */
	regn = min(nt * 8u, PB_PAGES * (u32)PAGE_SIZE - SCENE_OFF) / 8u;
	for (i = 0; i < regn; i++)
		reg[2 * i] |= (i == regn - 1u) ? 0xc0000000u : 0x40000000u;
	if (m->param[0][4] != 0x02200e80u) {
		m->param[0][4] = 0x02200e80u;
		m->param[0][5] = m->param[0][6] = m->param[0][7] = 0;
	}
	wmb();

	/* the ISP: RetailOS's register list and order; target = the screen */
	if (!m->emu)
		core_w(m, 0x6ec, 0);
	core_w(m, 0x608, SCENE_VA);
	core_w(m, 0x610, 0x00030000u);
	core_w(m, 0x614, 0x1e3ce508u);
	core_w(m, 0x618, 0x1e3ce508u);
	core_w(m, 0x61c, 0x00020007u);
	core_w(m, 0x63c, bg);
	core_w(m, 0x644, 0);
	core_w(m, 0x648, 1);
	core_w(m, 0x64c, 0);
	core_w(m, 0x650, t->fmt);		/* 0xe: 32-bit ARGB, as the framebuffer */
	core_w(m, 0x654, (t->w - 1u) << 16);
	core_w(m, 0x658, (t->h - 1u) << 16);
	core_w(m, 0x65c, t->va);
	core_w(m, 0x660, t->stride_words);	/* stride in 32-bit words */
	core_w(m, 0x674, 0);
	core_w(m, 0x6d0, 1);
	core_w(m, 0x6dc, 0x3f800001u);
	core_w(m, 0x860, grid);
	core_w(m, 0x60c, PARAM_VA);
	wmb();
	if (m->emu) {
		core_w(m, 0x6ec, 0);
	} else {
		core_w(m, 0x134, 0xffff);
		core_w(m, 0x680, 1);
	}
	r = wait_status(m, JOB_DONE, 150000, 0x08);
	if (r) {
		dev_err(m->dev, "ISP did not finish (%d, +0x12c %08x)\n", r, core_r(m, 0x12c));
		goto fail;
	}
	m->scenes_ok++;
	m->since_rearm++;
	return 0;
fail:
	m->scenes_fail++;
	core_reinit(m, 2);
	return r;
}

/* ---- setting up, the first time /dev/mbx is opened ---- */
static void *coherent(struct mbx *m, size_t n, dma_addr_t *pa)
{
	return dmam_alloc_coherent(m->dev, n, pa, GFP_KERNEL | __GFP_ZERO);
}

/* room for n scene words (m->lock held): grown in 16 KB steps, kept */
static int words_room(struct mbx *m, u32 n)
{
	u32 cap = round_up(n, 4096u);
	u32 *w;

	if (n <= m->words_cap)
		return 0;
	w = vmalloc(cap * sizeof(u32));
	if (!w)
		return -ENOMEM;
	vfree(m->words);
	m->words = w;
	m->words_cap = cap;
	return 0;
}

/* the NANO7_MBX_TEX area (m->lock held), the first time it is written */
static int tex_setup(struct mbx *m)
{
	u32 i;

	if (m->tex_ready)
		return 0;
	for (i = 0; i < TEX_PAGES; i++) {
		if (!m->tex[i])
			m->tex[i] = coherent(m, PAGE_SIZE, &m->tex_pa[i]);
		if (!m->tex[i])
			return -ENOMEM;
	}
	for (i = 0; i < TEX_PAGES; i++)
		pte_set(m, (TEX_VA >> 12) + i, (u32)m->tex_pa[i]);
	wmb();
	tlb_invalidate(m);
	m->tex_ready = true;
	return 0;
}

static int mbx_setup(struct mbx *m)
{
	u32 i, us;
	bool ok;

	if (m->ready)
		return 0;
	for (i = 0; i < 8; i++) {
		m->pt[i] = coherent(m, PAGE_SIZE, &m->pt_pa[i]);
		if (!m->pt[i])
			return -ENOMEM;
	}
	m->pb = coherent(m, PB_PAGES * PAGE_SIZE, &m->pb_pa);
	m->aux = coherent(m, AUX_PAGES * PAGE_SIZE, &m->aux_pa);
	if (!m->pb || !m->aux)
		return -ENOMEM;
	for (i = 0; i < PARAM_PAGES; i++) {
		m->param[i] = coherent(m, PAGE_SIZE, &m->param_pa[i]);
		if (!m->param[i])
			return -ENOMEM;
	}
	/* the texture area and the words buffer come when something needs them
	 * (tex_setup, words_room): Android and Sailfish use buffer objects and
	 * small scenes, so they would hold 512 KB for nothing */
	m->segs = vmalloc(MAX_SEGS * sizeof(u32));
	if (!m->segs)
		return -ENOMEM;

	power_wake(m);
	ok = identify(m);
	for (i = 0, us = 500; !ok && i < 3; i++, us *= 4) {
		mbx_reset(m, us, i ? 1 : 16);
		ok = identify(m);
	}
	if (!ok) {
		dev_err(m->dev, "no GPU answer (id %08x rev %08x clk58 %08x clk68 %08x psc14 %08x)\n",
			m->id, m->rev, clk_r(m, 0x58), clk_r(m, 0x68), psc_r(m, 0x14));
		return -ENODEV;
	}

	/* the static mappings (page 0 stays empty), then the screen */
	for (i = 0; i < PB_PAGES; i++)
		pte_set(m, (PB_VA >> 12) + i, (u32)m->pb_pa + i * PAGE_SIZE);
	for (i = 0; i < AUX_PAGES; i++)
		pte_set(m, (AUX_VA >> 12) + i, (u32)m->aux_pa + i * PAGE_SIZE);
	for (i = 0; i < PARAM_PAGES; i++)
		pte_set(m, (PARAM_VA >> 12) + i, (u32)m->param_pa[i]);
	for (i = 0; i < FB_PAGES; i++)
		pte_set(m, DYN_FIRST + i, FB_PA + i * PAGE_SIZE);
	wmb();

	m->emu = core_r(m, 0xff0) == 0xb105f00du;
	if (!core_reinit(m, 0))
		return -EIO;
	tlb_invalidate(m);
	m->ready = true;
	dev_info(m->dev, "PowerVR MBX Lite ready: id %08x rev %08x%s\n", m->id, m->rev,
		 m->emu ? " (NanoEmu)" : "");
	return 0;
}

static int mbx_open(struct inode *inode, struct file *f)
{
	struct mbx *m = the_mbx;
	int r;

	mutex_lock(&m->lock);
	r = mbx_setup(m);
	mutex_unlock(&m->lock);
	return r;
}

/* ---- buffer objects ---- */
static void bo_destroy(struct mbx *m, u32 h)
{
	struct mbx_bo *b = m->bo[h];
	u32 i;

	if (!b)
		return;
	for (i = 0; i < b->npages; i++)
		pte_set(m, b->first + i, 0);
	wmb();
	tlb_invalidate(m);
	for (i = 0; i < b->npages; i++)
		if (b->cpu[i])
			dma_free_coherent(m->dev, PAGE_SIZE, b->cpu[i], b->pa[i]);
	bitmap_clear(m->va_used, b->first - BO_FIRST, b->npages);
	m->bo_pages -= b->npages;
	kfree(b->cpu);
	kfree(b->pa);
	kfree(b);
	m->bo[h] = NULL;
}

static int mbx_bo_free(struct mbx *m, struct file *f, u32 h)
{
	if (!h || h >= BO_HANDLES || !m->bo[h] || m->bo[h]->file != f)
		return -EINVAL;
	bo_destroy(m, h);
	return 0;
}

static int mbx_bo_new(struct mbx *m, struct file *f, void __user *arg)
{
	struct nano7_mbx_bo req;
	struct mbx_bo *b;
	u32 n, h, i;
	unsigned long first;
	int r = -ENOMEM;

	if (copy_from_user(&req, arg, sizeof(req)))
		return -EFAULT;
	n = DIV_ROUND_UP(req.size, PAGE_SIZE);
	if (!n || n > BO_MAX_PAGES)
		return -EINVAL;
	mutex_lock(&m->lock);
	if (m->bo_pages + n > BO_ALL_PAGES)
		goto out;
	for (h = 1; h < BO_HANDLES && m->bo[h]; h++)
		;
	if (h == BO_HANDLES)
		goto out;
	first = bitmap_find_next_zero_area(m->va_used, 8192u - BO_FIRST, 0, n, 0);
	if (first + n > 8192u - BO_FIRST)
		goto out;
	b = kzalloc(sizeof(*b), GFP_KERNEL);
	if (!b)
		goto out;
	b->cpu = kcalloc(n, sizeof(*b->cpu), GFP_KERNEL);
	b->pa = kcalloc(n, sizeof(*b->pa), GFP_KERNEL);
	b->file = f;
	b->npages = n;
	b->first = BO_FIRST + first;
	m->bo[h] = b;
	bitmap_set(m->va_used, first, n);
	m->bo_pages += n;
	if (!b->cpu || !b->pa) {
		bo_destroy(m, h);
		goto out;
	}
	for (i = 0; i < n; i++) {
		b->cpu[i] = dma_alloc_coherent(m->dev, PAGE_SIZE, &b->pa[i], GFP_KERNEL | __GFP_ZERO);
		if (!b->cpu[i]) {
			bo_destroy(m, h);
			goto out;
		}
		pte_set(m, b->first + i, (u32)b->pa[i]);
	}
	wmb();
	tlb_invalidate(m);
	req.handle = h;
	req.gpu_va = b->first << 12;
	req.pad = 0;
	req.mmap_off = (u64)h * BO_SLOT << PAGE_SHIFT;
	r = 0;
	if (copy_to_user(arg, &req, sizeof(req))) {
		bo_destroy(m, h);
		r = -EFAULT;
	}
out:
	mutex_unlock(&m->lock);
	return r;
}

static int mbx_mmap(struct file *f, struct vm_area_struct *vma)
{
	struct mbx *m = the_mbx;
	unsigned long n = vma_pages(vma), h = vma->vm_pgoff / BO_SLOT, i;
	struct mbx_bo *b;
	int r = 0;

	if (vma->vm_pgoff % BO_SLOT || !h || h >= BO_HANDLES)
		return -EINVAL;
	mutex_lock(&m->lock);
	b = m->bo[h];
	if (!b || b->file != f || n > b->npages) {
		mutex_unlock(&m->lock);
		return -EINVAL;
	}
	/* as the GPU sees it: uncached, writes combined (no cache lines to clean) */
	vma->vm_page_prot = pgprot_writecombine(vma->vm_page_prot);
	vm_flags_set(vma, VM_IO | VM_DONTEXPAND | VM_DONTDUMP | VM_DONTCOPY);
	for (i = 0; i < n && !r; i++)
		r = remap_pfn_range(vma, vma->vm_start + i * PAGE_SIZE, PHYS_PFN(b->pa[i]),
				    PAGE_SIZE, vma->vm_page_prot);
	mutex_unlock(&m->lock);
	return r;
}

static int fb565_map(struct mbx *m);

static int mbx_scene2(struct mbx *m, struct file *f, void __user *arg)
{
	struct nano7_mbx_scene2 sc;
	struct mbx_target t;
	u32 i, sum = 0;
	int r;

	if (copy_from_user(&sc, arg, sizeof(sc)))
		return -EFAULT;
	if (!sc.nwords || sc.nwords > MAX_WORDS || !sc.nsegs || sc.nsegs > MAX_SEGS ||
	    (sc.flags & ~SCENE2_OWN) || (sc.target && sc.flags))
		return -EINVAL;
	mutex_lock(&m->lock);
	r = words_room(m, sc.nwords);
	if (r)
		goto out;
	r = -EFAULT;
	if (copy_from_user(m->words, u64_to_user_ptr(sc.words), sc.nwords * sizeof(u32)) ||
	    copy_from_user(m->segs, u64_to_user_ptr(sc.segs), sc.nsegs * sizeof(u32)))
		goto out;
	for (i = 0; i < sc.nsegs; i++)
		sum += m->segs[i];
	r = -EINVAL;
	if (sum != sc.nwords)
		goto out;
	if (sc.target == MBX_FB565) {
		r = fb565_map(m);
		if (r)
			goto out;
		t = (struct mbx_target){ m->fb565_first << 12, 1, nano7_fb565.width / 2u,
					 nano7_fb565.width, nano7_fb565.height };
		dma_sync_single_for_device(m->dev, m->fb565_dma, nano7_fb565.len, DMA_BIDIRECTIONAL);
		r = run_scene(m, sc.nwords, sc.nsegs, sc.bg, &t);
		dma_sync_single_for_cpu(m->dev, m->fb565_dma, nano7_fb565.len, DMA_BIDIRECTIONAL);
		m->last_err = r;
		goto out;
	}
	if (!sc.target) {
		int band = READ_ONCE(nano7_lcd_band);

		if (m->owner && m->owner != f) {
			r = -EBUSY;
			goto out;
		}
		/* the status rows at the bottom stay lcd.c's */
		t = (struct mbx_target){ FB_VA, 0xe, SW, SW, SH };
		if (band > 0 && band < (int)SH)
			t.h = SH - band;
		if (sc.flags & SCENE2_OWN) {
			m->owner = f;
			WRITE_ONCE(nano7_lcd_gpu, 1);
		}
	} else {
		struct mbx_bo *b = sc.target < BO_HANDLES ? m->bo[sc.target] : NULL;
		u32 bpp = sc.fmt == 0xe ? 4u : 2u;

		if (!b || b->file != f || (sc.fmt != 0xe && (sc.fmt < 1 || sc.fmt > 3)) ||
		    !sc.width || sc.width > SW || !sc.height || sc.height > SH ||
		    sc.stride & 3u || sc.stride < sc.width * bpp || sc.offset & 127u ||
		    (u64)sc.offset + (u64)sc.stride * sc.height > (u64)b->npages * PAGE_SIZE)
			goto out;
		t = (struct mbx_target){ (b->first << 12) + sc.offset, sc.fmt, sc.stride / 4u,
					 sc.width, sc.height };
	}
	r = run_scene(m, sc.nwords, sc.nsegs, sc.bg, &t);
	m->last_err = r;
out:
	mutex_unlock(&m->lock);
	return r;
}

/* Android's RGB565 frame into the GPU's address space (once; it never moves) */
static int fb565_map(struct mbx *m)
{
	unsigned long first;
	u32 n, i;

	if (m->fb565_first)
		return 0;
	if (!nano7_fb565.va || nano7_fb565.width > SW || nano7_fb565.height > SH ||
	    nano7_fb565.width & 1u)
		return -ENODEV;
	n = DIV_ROUND_UP(nano7_fb565.len, PAGE_SIZE);
	first = bitmap_find_next_zero_area(m->va_used, 8192u - BO_FIRST, 0, n, 0);
	if (first + n > 8192u - BO_FIRST)
		return -ENOMEM;
	m->fb565_dma = dma_map_single(m->dev, nano7_fb565.va, nano7_fb565.len, DMA_BIDIRECTIONAL);
	if (dma_mapping_error(m->dev, m->fb565_dma))
		return -ENOMEM;
	bitmap_set(m->va_used, first, n);
	m->fb565_first = BO_FIRST + first;
	m->fb565_pages = n;
	for (i = 0; i < n; i++)
		pte_set(m, m->fb565_first + i, (u32)nano7_fb565.pa + i * PAGE_SIZE);
	wmb();
	tlb_invalidate(m);
	dev_info(m->dev, "Android's RGB565 frame (%ux%u) at GPU address %08x\n",
		 nano7_fb565.width, nano7_fb565.height, m->fb565_first << 12);
	return 0;
}

static int mbx_release(struct inode *inode, struct file *f)
{
	struct mbx *m = the_mbx;
	u32 h;

	mutex_lock(&m->lock);
	for (h = 1; h < BO_HANDLES; h++)
		if (m->bo[h] && m->bo[h]->file == f)
			bo_destroy(m, h);
	if (m->owner == f) {
		m->owner = NULL;
		WRITE_ONCE(nano7_lcd_gpu, 0);
	}
	mutex_unlock(&m->lock);
	return 0;
}

static long mbx_ioctl(struct file *f, unsigned int cmd, unsigned long arg)
{
	struct mbx *m = the_mbx;
	struct nano7_mbx_info info;
	struct nano7_mbx_scene sc;
	struct nano7_mbx_tex tx;
	u32 i, sum = 0, done;
	long r;

	switch (cmd) {
	case NANO7_MBX_INFO:
		mutex_lock(&m->lock);
		info = (struct nano7_mbx_info){ m->id, m->rev, m->emu, m->scenes_ok, m->scenes_fail, m->last_err,
						TEX_VA, TEX_PAGES * PAGE_SIZE };
		mutex_unlock(&m->lock);
		return copy_to_user((void __user *)arg, &info, sizeof(info)) ? -EFAULT : 0;
	case NANO7_MBX_SCENE:
		if (copy_from_user(&sc, (void __user *)arg, sizeof(sc)))
			return -EFAULT;
		if (sc.flags || !sc.nwords || sc.nwords > MAX_WORDS || !sc.nsegs || sc.nsegs > MAX_SEGS)
			return -EINVAL;
		mutex_lock(&m->lock);
		r = words_room(m, sc.nwords);
		if (r)
			goto out;
		r = -EFAULT;
		if (copy_from_user(m->words, u64_to_user_ptr(sc.words), sc.nwords * sizeof(u32)) ||
		    copy_from_user(m->segs, u64_to_user_ptr(sc.segs), sc.nsegs * sizeof(u32)))
			goto out;
		for (i = 0; i < sc.nsegs; i++)
			sum += m->segs[i];
		r = -EINVAL;
		if (sum != sc.nwords)
			goto out;
		{
			struct mbx_target t = { FB_VA, 0xe, SW, SW, SH };

			r = run_scene(m, sc.nwords, sc.nsegs, sc.bg, &t);
		}
		m->last_err = r;
out:
		mutex_unlock(&m->lock);
		return r;
	case NANO7_MBX_SCENE2:
		return mbx_scene2(m, f, (void __user *)arg);
	case NANO7_MBX_BO_NEW:
		return mbx_bo_new(m, f, (void __user *)arg);
	case NANO7_MBX_BO_FREE:
		if (get_user(i, (u32 __user *)arg))
			return -EFAULT;
		mutex_lock(&m->lock);
		r = mbx_bo_free(m, f, i);
		mutex_unlock(&m->lock);
		return r;
	case NANO7_MBX_TEX:
		if (copy_from_user(&tx, (void __user *)arg, sizeof(tx)))
			return -EFAULT;
		if (tx.offset > TEX_PAGES * PAGE_SIZE || tx.len > TEX_PAGES * PAGE_SIZE - tx.offset)
			return -EINVAL;
		mutex_lock(&m->lock);
		r = tex_setup(m);
		for (done = 0; done < tx.len && !r; ) {
			u32 o = tx.offset + done, n = min_t(u32, tx.len - done, PAGE_SIZE - (o & (PAGE_SIZE - 1)));

			if (copy_from_user(m->tex[o >> PAGE_SHIFT] + (o & (PAGE_SIZE - 1)),
					   u64_to_user_ptr(tx.data) + done, n))
				r = -EFAULT;
			done += n;
		}
		wmb();
		mutex_unlock(&m->lock);
		return r;
	}
	return -ENOTTY;
}

static const struct file_operations mbx_fops = {
	.owner = THIS_MODULE,
	.open = mbx_open,
	.release = mbx_release,
	.unlocked_ioctl = mbx_ioctl,
	.mmap = mbx_mmap,
};

static struct miscdevice mbx_misc = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "mbx",
	.fops = &mbx_fops,
};

static int mbx_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct mbx *m;
	struct resource *res;
	void __iomem **maps[5];
	int i;

	m = devm_kzalloc(dev, sizeof(*m), GFP_KERNEL);
	if (!m)
		return -ENOMEM;
	m->dev = dev;
	mutex_init(&m->lock);
	maps[0] = &m->core; maps[1] = &m->fifo; maps[2] = &m->bell; maps[3] = &m->psc; maps[4] = &m->clk;
	/* plain mappings: the power and clock blocks are shared with other drivers */
	for (i = 0; i < 5; i++) {
		res = platform_get_resource(pdev, IORESOURCE_MEM, i);
		if (!res)
			return -EINVAL;
		*maps[i] = devm_ioremap(dev, res->start, resource_size(res));
		if (!*maps[i])
			return -ENOMEM;
	}
	if (dma_set_mask_and_coherent(dev, DMA_BIT_MASK(32)))
		return -EIO;
	the_mbx = m;
	return misc_register(&mbx_misc);
}

static const struct of_device_id mbx_of_match[] = {
	{ .compatible = "apple,s5l8740-mbx" },
	{ }
};

static struct platform_driver mbx_driver = {
	.probe = mbx_probe,
	.driver = {
		.name = "nano7-mbx",
		.of_match_table = mbx_of_match,
		.suppress_bind_attrs = true,
	},
};
builtin_platform_driver(mbx_driver);
