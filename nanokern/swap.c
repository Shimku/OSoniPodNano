/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * nanokern: more memory than the iPod has. When free pages run low, a clock
 * goes over the program's pages: a page used since the last pass gets
 * another chance (its entry is made invalid but kept: a touch brings it
 * back at once), an unused one goes:
 *  - a page that is still what its file holds (QEMU's code, the guest RAM
 *    file's pages the Mac has not changed since it was saved) is just
 *    freed, and read from the flash again when needed;
 *  - any other page is compressed (LZ4) into a pool (zpool.h: packed
 *    into runs of pages), and decompressed when touched; an all-zero page
 *    takes no space at all.
 * Entries for pages that are not in RAM (bits 1:0 = 00, so the MMU faults):
 *   SW_RES: resident, not used since the last pass (the page in 31:12)
 *   SW_SWAP: compressed (the pool handle in 31:4)
 */
#include "hw.h"
#include "lib.h"
#include "mmu.h"
#include "proc.h"
#include "swap.h"

uint32_t pf_va[NPAGES];
uint8_t pf_flags[NPAGES];

/* ---- LZ4 (the block format), for one 4 KB page ---- */
static uint16_t lz_hash[4096];

static uint32_t rd32u(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }

static int lz_len(uint8_t *dst, int op, int cap, uint32_t n)
{
	while (n >= 255) { if (op >= cap) return -1; dst[op++] = 255; n -= 255; }
	if (op >= cap) return -1;
	dst[op++] = (uint8_t)n;
	return op;
}

int lz4_compress_page(const uint8_t *src, uint8_t *dst, int cap)
{
	const int n = 4096, mflimit = n - 12, lastlit = n - 5;
	int ip = 0, anchor = 0, op = 0;
	memset(lz_hash, 0, sizeof(lz_hash));
	while (ip < mflimit) {
		uint32_t seq = rd32u(src + ip), h = (seq * 2654435761u) >> 20;
		int ref = (int)lz_hash[h] - 1;
		lz_hash[h] = (uint16_t)(ip + 1);
		if (ref < 0 || rd32u(src + ref) != seq) {
			ip += 1 + ((ip - anchor) >> 6);		/* faster through what does not compress */
			continue;
		}
		while (ip > anchor && ref > 0 && src[ip - 1] == src[ref - 1]) { ip--; ref--; }
		int ml = 4;
		while (ip + ml < lastlit && src[ref + ml] == src[ip + ml]) ml++;
		uint32_t ll = (uint32_t)(ip - anchor), m = (uint32_t)ml - 4;
		if (op + 1 + (int)ll + 2 + (int)(ll / 255) + (int)(m / 255) + 2 > cap) return -1;
		int tok = op++;
		dst[tok] = (uint8_t)((ll >= 15 ? 15 : ll) << 4 | (m >= 15 ? 15 : m));
		if (ll >= 15 && (op = lz_len(dst, op, cap, ll - 15)) < 0) return -1;
		memcpy(dst + op, src + anchor, ll); op += (int)ll;
		uint32_t off = (uint32_t)(ip - ref);
		dst[op++] = (uint8_t)off; dst[op++] = (uint8_t)(off >> 8);
		if (m >= 15 && (op = lz_len(dst, op, cap, m - 15)) < 0) return -1;
		ip += ml;
		anchor = ip;
	}
	uint32_t ll = (uint32_t)(n - anchor);
	if (op + 1 + (int)ll + (int)(ll / 255) + 1 > cap) return -1;
	dst[op++] = (uint8_t)((ll >= 15 ? 15 : ll) << 4);
	if (ll >= 15 && (op = lz_len(dst, op, cap, ll - 15)) < 0) return -1;
	memcpy(dst + op, src + anchor, ll); op += (int)ll;
	return op;
}

int lz4_decompress_page(const uint8_t *src, int len, uint8_t *dst)
{
	int ip = 0, op = 0;
	while (ip < len) {
		uint32_t tok = src[ip++], ll = tok >> 4, ml = tok & 15;
		if (ll == 15) { uint8_t b; do { b = src[ip++]; ll += b; } while (b == 255 && ip < len); }
		if (op + (int)ll > 4096 || ip + (int)ll > len) return -1;
		memcpy(dst + op, src + ip, ll); op += (int)ll; ip += (int)ll;
		if (ip >= len) break;
		uint32_t off = src[ip] | (uint32_t)src[ip + 1] << 8;
		ip += 2;
		if (ml == 15) { uint8_t b; do { b = src[ip++]; ml += b; } while (b == 255 && ip < len); }
		ml += 4;
		if (!off || off > (uint32_t)op || op + (int)ml > 4096) return -1;
		const uint8_t *m = dst + op - off;
		for (uint32_t i = 0; i < ml; i++) dst[op + i] = m[i];	/* may overlap */
		op += (int)ml;
	}
	return op == 4096 ? 0 : -1;
}

/* ---- the pool (zpool.h): objects packed into runs of 1 to 4 pages ---- */
static int zp_alloc(uint32_t *pfn)
{
	uint32_t pa = page_alloc();
	if (!pa) return -1;
	*pfn = PFN(pa);
	return 0;
}
#define ZP_PAGE(pfn)	((uint8_t *)PFN_PA(pfn))
#define ZP_ALLOC(p)	zp_alloc(p)
#define ZP_FREE(pfn)	page_free(PFN_PA(pfn))
#define ZP_ZALLOC(n)	kzalloc(n)
#define ZP_KFREE(p)	kfree(p)
#define ZP_NPAGES	NPAGES
#define ZP_PANIC	panic
static void swap_moved(uint32_t va, uint32_t oldh, uint32_t newh);
#define ZP_MOVED(o, a, b)	swap_moved(o, a, b)
#include "zpool.h"

/* zcompact moved the page at va to another place in the pool */
static void swap_moved(uint32_t va, uint32_t oldh, uint32_t newh)
{
	uint32_t *p = pte_ptr(va, 0);
	if (!p || *p != (SW_SWAP | oldh << 4)) panic("swap: %x is not where its page (%x) says", oldh, va);
	pte_write(p, SW_SWAP | newh << 4, va);
}

/* a compressed page's entry now at va (mremap) */
void swap_owner(uint32_t h, uint32_t va) { if (h != ZZERO) zs_set_owner(h, va); }

/* a page into the pool: its handle (ZZERO for zeros), ZNONE if it does not pay */
uint32_t swap_out(uint32_t pa)
{
	static uint8_t buf[4096];
	const uint32_t *w = (const uint32_t *)pa;
	int zero = 1;
	for (int i = 0; i < 1024; i++) if (w[i]) { zero = 0; break; }
	if (zero) return ZZERO;
	int n = lz4_compress_page((const uint8_t *)pa, buf + 2, 3400);
	if (n < 0) return ZNONE;
	uint32_t h = zalloc((uint32_t)n);
	if (h == ZNONE) return ZNONE;
	buf[0] = (uint8_t)n; buf[1] = (uint8_t)(n >> 8);
	zs_write(h, buf, (uint32_t)n + 2);
	return h;
}

void swap_in(uint32_t h, uint32_t pa)
{
	static uint8_t tmp[4096];
	if (h == ZZERO) { memset((void *)pa, 0, PAGE_SIZE); return; }
	uint32_t len;
	const uint8_t *o = zs_read(h, tmp, &len);
	if (lz4_decompress_page(o, (int)len, (uint8_t *)pa)) panic("swap: a damaged page (%x)", h);
	zfree(h);
}

void swap_drop(uint32_t h) { if (h != ZZERO) zfree(h); }

/* a compressed page's contents, the page staying compressed (ckpt.c) */
int swap_peek(uint32_t h, void *dst)
{
	static uint8_t tmp[4096];
	if (h == ZZERO) { memset(dst, 0, PAGE_SIZE); return 0; }
	uint32_t len;
	const uint8_t *o = zs_read(h, tmp, &len);
	return lz4_decompress_page(o, (int)len, dst);
}

/* the pool bytes an object takes (its class), 0 for a page of zeros */
uint32_t swap_size(uint32_t h) { return h == ZZERO ? 0 : zs_get(h)->cls * 64u; }

/* ---- the clock ---- */
uint32_t swap_evicted_clean, swap_evicted_dirty, swap_skipped;
static uint32_t hand;

static int evict(uint32_t pfn)
{
	uint32_t va = pf_va[pfn], *p = pte_ptr(va, 0);
	uint32_t pa = PFN_PA(pfn);
	if (!p) { pf_flags[pfn] = 0; page_free(pa); return 1; }
	if ((pf_flags[pfn] & (PF_FILE | PF_DIRTY)) == PF_FILE) {
		pte_write(p, 0, va);			/* read from the file again */
		swap_evicted_clean++;
	} else {
		uint32_t h = swap_out(pa);
		if (h == ZNONE) { swap_skipped++; return 0; }
		swap_owner(h, va);
		pte_write(p, SW_SWAP | h << 4, va);
		swap_evicted_dirty++;
	}
	pf_flags[pfn] = 0;
	page_free(pa);
	return 1;
}

/* free pages until there are want free (from the program's) */
void reclaim(uint32_t want)
{
	uint32_t scanned = 0;
	/* the pool's half-empty runs first: whole pages back, nothing to
	 * compress (more than 1 MB and an eighth of the pool going spare) */
	uint32_t w = zpool_waste_kb();
	if (w > 1024 && w * 8 > zpool_pages * 4) zcompact(256);
	while (pages_free_count() < want && scanned < 3 * NPAGES) {
		uint32_t pfn = hand++ % NPAGES;
		scanned++;
		if ((pf_flags[pfn] & (PF_USER | PF_PIN)) != PF_USER) continue;
		uint32_t va = pf_va[pfn], *p = pte_ptr(va, 0);
		if (!p) continue;
		if (*p & 2) {
			pte_write(p, (*p & ~0xfffu) | SW_RES, va);	/* used since: another chance */
			continue;
		}
		if (*p & SW_RES) evict(pfn);
	}
}

#define LOW_PAGES 192		/* 768 KB: the kernel's own needs come from these */
#define HIGH_PAGES 512

uint32_t page_alloc_user(void)
{
	if (pages_free_count() < LOW_PAGES) reclaim(HIGH_PAGES);
	if (pages_free_count() < 16) return 0;
	return page_alloc();
}
