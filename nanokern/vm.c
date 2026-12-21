/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * nanokern: the program's address space, as a sorted list of regions:
 * anonymous memory, files (the program itself, QEMU's guest RAM file),
 * device memory (the framebuffer), the stack, and the hole where the kernel
 * sees the RAM (0x08000000-0x0c000000). No page is there until it is
 * touched: a fault brings it in (zeroed, or read from its file). A file's
 * pages are the program's own: writes never go back to the iPod's flash,
 * also for MAP_SHARED (QEMU's share=on guest RAM file is only read).
 */
#include "hw.h"
#include "lib.h"
#define NK_KERNEL
#include "vdso.h"
#include "mmu.h"
#include "proc.h"
#include "vfs.h"
#include "swap.h"
#include "ckpt.h"

#define MAP_SHARED	0x01
#define MAP_PRIVATE	0x02
#define MAP_FIXED	0x10
#define MAP_ANON	0x20

#define RG_ANON	1
#define RG_FILE	2
#define RG_DEV	4
#define RG_HOLE	8
#define RG_VDSO	16		/* the clock's pages (vdso.h): the kernel's, never freed */

struct region {
	uint32_t start, end;
	int prot, kind;
	struct file *file;
	uint64_t foff;			/* the file's offset at start */
	uint64_t fend;			/* file bytes stop at this file offset (beyond: zeros) */
	struct region *next;
};
static struct region *regions;
uint32_t user_brk, user_brk_start, mmap_top = 0x37800000u;
#define STACK_TOP 0x38000000u
#define BRK_LIMIT 0x08000000u
static uint32_t user_pages;
uint32_t vm_faults_file, vm_faults_zero, vm_faults_swap, vm_soft_faults;

static struct region *find(uint32_t a)
{
	for (struct region *r = regions; r && r->start <= a; r = r->next) if (a < r->end) return r;
	return NULL;
}

static struct region *add_region(uint32_t s, uint32_t e, int prot, int kind)
{
	struct region *r = kzalloc(sizeof(*r)), **pp = &regions;
	if (!r) return NULL;
	r->start = s; r->end = e; r->prot = prot; r->kind = kind;
	while (*pp && (*pp)->start < s) pp = &(*pp)->next;
	r->next = *pp; *pp = r;
	return r;
}

static void free_region(struct region *r)
{
	if (r->file) file_put(r->file);
	kfree(r);
}

/* split so that a region boundary falls at a */
static void split_at(uint32_t a)
{
	struct region *r = find(a);
	if (!r || r->start == a) return;
	struct region *t = kzalloc(sizeof(*t));
	if (!t) panic("no memory to split a region");
	*t = *r;
	t->start = a;
	if (t->file) { t->foff += a - r->start; t->file->ref++; }
	r->end = a;
	r->next = t;
}

/*
 * A resumed program's pages in its saved file (ckpt.c): for each region
 * that was saved, which pages the file holds, which of them were in RAM
 * when it was saved ("hot": all of these first in the file, region after
 * region, so the resume reads them in one go), which were all zeros, and
 * which of these still stand: an unmap, MADV_DONTNEED or mremap forgets
 * them (the page is then what its region gives). A page read from the file
 * is like a file's page: dropped, not compressed, when memory runs low and
 * it was not changed.
 */
struct img_ext {
	uint32_t va, npages, hslot0, cslot0;
	uint32_t *bits, *hot, *zbits, *live, *hrank, *crank;
};
static struct img_ext *imgx;
static uint32_t nimgx;
uint32_t vm_faults_img;

/* 0: not in the file, 1: a page of zeros, 2: in *slot */
/* the extents in address order, apart (vm_ck_load checks): found by halves.
 * Each page fault of a resumed program asks, and a Mac has about 420 of
 * them: looking at each was 17 KB read a fault (0.7% of the iPod's time in
 * the cache model) */
static int img_sorted;

static struct img_ext *img_ext_of(uint32_t va)
{
	if (img_sorted) {
		uint32_t lo = 0, hi = nimgx;
		while (lo < hi) {
			uint32_t mid = (lo + hi) / 2;
			if (imgx[mid].va <= va) lo = mid + 1; else hi = mid;
		}
		if (!lo) return NULL;
		struct img_ext *x = &imgx[lo - 1];
		return va - x->va < x->npages * PAGE_SIZE ? x : NULL;
	}
	for (uint32_t i = 0; i < nimgx; i++) {
		struct img_ext *x = &imgx[i];
		if (va >= x->va && va - x->va < x->npages * PAGE_SIZE) return x;
	}
	return NULL;
}

static int img_find(uint32_t va, uint32_t *slot)
{
	{
		struct img_ext *x = img_ext_of(va);
		if (!x) return 0;
		uint32_t k = (va - x->va) >> 12, w = k >> 5, m = 1u << (k & 31);
		if (!(x->live[w] & m)) return 0;
		if (x->zbits[w] & m) return 1;
		if (x->hot[w] & m)
			*slot = x->hslot0 + x->hrank[w] + (uint32_t)__builtin_popcount(x->hot[w] & (m - 1));
		else
			*slot = x->cslot0 + x->crank[w] + (uint32_t)__builtin_popcount(x->bits[w] & ~x->hot[w] & (m - 1));
		return 2;
	}
}

static void img_forget(uint32_t s, uint32_t e)
{
	for (uint32_t i = 0; i < nimgx; i++) {
		struct img_ext *x = &imgx[i];
		uint32_t xe = x->va + x->npages * PAGE_SIZE;
		for (uint32_t a = s > x->va ? s : x->va; a < e && a < xe; a += PAGE_SIZE) {
			uint32_t k = (a - x->va) >> 12;
			x->live[k >> 5] &= ~(1u << (k & 31));
		}
	}
}

/* an entry gone: its page (or its compressed copy) freed */
static void drop_entry(uint32_t va, int dev)
{
	uint32_t *p = pte_ptr(va, 0);
	if (!p || !*p) return;
	uint32_t e = *p;
	pte_write(p, 0, va);
	if (e & 2 || e & SW_RES) {
		uint32_t pa = e & ~0xfffu;
		if (dev) return;
		pf_flags[PFN(pa)] = 0;
		page_free(pa);
		user_pages--;
	} else if (e & SW_SWAP) {
		swap_drop(e >> 4);
	}
}

static void unmap_pages(struct region *r, uint32_t s, uint32_t e)
{
	for (uint32_t a = s; a < e; a += PAGE_SIZE) drop_entry(a, r->kind & (RG_DEV | RG_VDSO));
	if (nimgx) img_forget(s, e);
}

static void unmap_range(uint32_t s, uint32_t e)
{
	split_at(s);
	split_at(e);
	for (struct region **pp = &regions; *pp; ) {
		struct region *r = *pp;
		if (r->start >= s && r->end <= e && !(r->kind & RG_HOLE)) {
			unmap_pages(r, r->start, r->end);
			*pp = r->next;
			free_region(r);
		} else {
			pp = &r->next;
		}
	}
}

void vm_init(void)
{
	add_region(RAM_BASE, 0x0c000000u, 0, RG_HOLE);
	add_region(0x38000000u, 0xffffffffu, 0, RG_HOLE);
	add_region(STACK_TOP - 0x00800000u, STACK_TOP, PROT_R | PROT_W, RG_ANON);	/* 8 MB of stack */
	add_region(0, 0x10000, 0, RG_HOLE);			/* NULL */
	add_region(VDSO_VA, VDSO_VA + VDSO_PAGES * PAGE_SIZE, PROT_R | PROT_X, RG_VDSO);
}

int vm_map_anon(uint32_t va, uint32_t len, int prot)
{
	return add_region(va, va + len, prot, RG_ANON) ? 0 : -ENOMEM;
}

int vm_map_file(uint32_t va, uint32_t len, int prot, struct file *f, uint64_t off, uint32_t file_bytes)
{
	struct region *r = add_region(va, va + len, prot, f->op->phys ? RG_DEV : RG_FILE);
	if (!r) return -ENOMEM;
	r->file = f; f->ref++;
	r->foff = off;
	r->fend = file_bytes == ~0u ? ~0ull : off + file_bytes;
	return 0;
}

long sys_brk(uint32_t want)
{
	if (want < user_brk_start) return user_brk;
	want = (want + 0xfff) & ~0xfffu;
	if (want > BRK_LIMIT) return user_brk;
	if (want > user_brk) {
		for (struct region *r = regions; r; r = r->next)
			if (r->start < want && r->end > user_brk) return user_brk;
		/* grow the brk region (or start it) */
		struct region *b = user_brk > user_brk_start ? find(user_brk - 1) : NULL;
		if (b && b->kind == RG_ANON && b->end == user_brk) b->end = want;
		else if (!add_region(user_brk, want, PROT_R | PROT_W, RG_ANON)) return user_brk;
	} else if (want < user_brk) {
		unmap_range(want, user_brk);
	}
	user_brk = want;
	return user_brk;
}

static int range_free(uint32_t s, uint32_t e)
{
	for (struct region *r = regions; r && r->start < e; r = r->next) if (r->end > s) return 0;
	return 1;
}

/*
 * a free range of len bytes, from the top down: the highest gap between
 * the regions (in address order) below mmap_top and 4 MB above the break
 * that holds it, in one pass. It began again at each region in the way,
 * and a resumed Mac has about 420 of them across the kernel's heap: 1.7%
 * of the iPod's time in the cache model (nanocache), for QEMU's mallocs
 */
static uint32_t find_free(uint32_t len)
{
	uint32_t lo = user_brk + 0x00400000u, prev_end = 0, best = 0;
	if (lo < user_brk) return 0;
	for (struct region *r = regions;; r = r->next) {
		uint32_t gap_lo = prev_end > lo ? prev_end : lo;
		uint32_t gap_hi = r && r->start < mmap_top ? r->start : mmap_top;
		if (gap_hi >= gap_lo && gap_hi - gap_lo >= len) best = gap_hi - len;
		if (!r || r->start >= mmap_top) break;
		if (r->end > prev_end) prev_end = r->end;
	}
	return best;
}

long sys_mmap2(uint32_t addr, uint32_t len, uint32_t prot, uint32_t flags, uint32_t fd, uint32_t pgoff)
{
	len = (len + 0xfff) & ~0xfffu;
	if (!len) return -EINVAL;
	struct file *f = NULL;
	if (!(flags & MAP_ANON)) {
		f = file_get((int)fd);
		if (!f) return -EBADF;
		if (!f->op->read && !f->op->phys) return -ENODEV;
	}
	uint32_t s;
	if (flags & MAP_FIXED) {
		s = addr & ~0xfffu;
		if (s & 0xfff || s + len < s) return -EINVAL;
		for (struct region *r = regions; r; r = r->next)
			if ((r->kind & RG_HOLE) && r->start < s + len && r->end > s) return -ENOMEM;
		unmap_range(s, s + len);
	} else if (addr && !(addr & 0xfff) && addr + len > addr && range_free(addr, addr + len)) {
		s = addr;
	} else if (!(s = find_free(len))) {
		return -ENOMEM;
	}
	int r = f ? vm_map_file(s, len, (int)prot, f, (uint64_t)pgoff * 4096u, ~0u) : vm_map_anon(s, len, (int)prot);
	if (r) return r;
	return (long)s;
}

long sys_munmap(uint32_t addr, uint32_t len)
{
	if (addr & 0xfff) return -EINVAL;
	unmap_range(addr, (addr + len + 0xfff) & ~0xfffu);
	return 0;
}

long sys_mprotect(uint32_t addr, uint32_t len, uint32_t prot)
{
	uint32_t s = addr & ~0xfffu, e = (addr + len + 0xfff) & ~0xfffu;
	split_at(s);
	split_at(e);
	for (struct region *r = regions; r && r->start < e; r = r->next) {
		if (r->end <= s || (r->kind & RG_HOLE)) continue;
		r->prot = (int)prot;
		for (uint32_t a = r->start; a < r->end; a += PAGE_SIZE) {
			uint32_t *p = pte_ptr(a, 0);
			if (!p || !(*p & (2 | SW_RES))) continue;
			uint32_t pa = *p & ~0xfffu;
			int pr = (int)prot;
			if (!(r->kind & RG_DEV) && (pf_flags[PFN(pa)] & (PF_FILE | PF_DIRTY)) == PF_FILE) pr &= ~PROT_W;
			pte_write(p, pte_make(pa, pr | ((r->kind & RG_DEV) ? PROT_NC : 0)), a);
			if (!pte_make(pa, pr)) pte_write(p, pa | SW_RES, a);	/* PROT_NONE: kept, not mapped */
			if ((prot & PROT_X) && !(r->kind & RG_DEV)) icache_sync_range(pa, PAGE_SIZE);
		}
	}
	return 0;
}

/*
 * where the program's memory is, in the log each minute, one line: for
 * each mapping of 4 MB or more (the Mac's RAM file, QEMU's code cache, its
 * heap) KB in RAM + KB compressed (by class), the rest together, then the
 * pool's own figures
 */
void vm_census(void)
{
	extern uint32_t swap_size(uint32_t h);
	extern uint32_t zpool_pages, zpool_bytes, zpool_moves;
	char b[240];
	int k = ksnprintf(b, sizeof(b), "census (KB in RAM+compressed):");
	uint32_t ores = 0, oswb = 0;
	for (struct region *r = regions; r; r = r->next) {
		if (r->kind & (RG_HOLE | RG_DEV)) continue;
		uint32_t res = 0, swb = 0;
		for (uint32_t a = r->start; a < r->end; a += PAGE_SIZE) {
			uint32_t *p = pte_ptr(a, 0);
			if (!p) { a = (a & ~0xfffffu) + 0x100000u - PAGE_SIZE; continue; }
			uint32_t e = *p;
			if ((e & 2) || (e & SW_RES)) res++;
			else if (e & SW_SWAP) swb += swap_size(e >> 4);
		}
		if (r->end - r->start >= (4u << 20) && k < 180)
			k += ksnprintf(b + k, sizeof(b) - k, " %s %uM %u+%u,", (r->kind & RG_FILE) ? "file" : "anon",
				(r->end - r->start) >> 20, res * 4, swb / 1024);
		else { ores += res * 4; oswb += swb / 1024; }
	}
	kprintf("%s rest %u+%u; pool %u in %u, %u moved\n", b, ores, oswb, zpool_bytes / 1024, zpool_pages * 4, zpool_moves);
}

#define MADV_DONTNEED 4
long sys_madvise(uint32_t addr, uint32_t len, uint32_t advice)
{
	if (advice != MADV_DONTNEED) return 0;
	uint32_t s = addr & ~0xfffu, e = (addr + len + 0xfff) & ~0xfffu;
	for (struct region *r = regions; r && r->start < e; r = r->next) {
		if (r->end <= s || (r->kind & (RG_HOLE | RG_DEV))) continue;
		unmap_pages(r, r->start > s ? r->start : s, r->end < e ? r->end : e);
	}
	return 0;
}

long sys_mremap(uint32_t old, uint32_t olen, uint32_t nlen, uint32_t flags, uint32_t naddr)
{
	olen = (olen + 0xfff) & ~0xfffu;
	nlen = (nlen + 0xfff) & ~0xfffu;
	if (nlen <= olen) {
		if (nlen < olen) unmap_range(old + nlen, old + olen);
		return (long)old;
	}
	struct region *r = find(old);
	if (!r || r->kind != RG_ANON || r->end != old + olen) return -ENOMEM;
	if (range_free(old + olen, old + nlen)) { r->end = old + nlen; return (long)old; }
	if (!(flags & 1)) return -ENOMEM;		/* MREMAP_MAYMOVE */
	uint32_t s = find_free(nlen);
	if (!s) return -ENOMEM;
	if (r->start != old) { split_at(old); r = find(old); }
	/* pages still only in a resumed program's file come into RAM first */
	for (uint32_t k = 0; nimgx && k < olen; k += PAGE_SIZE) {
		uint32_t *p = pte_ptr(old + k, 0), slot;
		if ((!p || !*p) && img_find(old + k, &slot)) {
			if (vm_fault(old + k, 0, 0)) return -ENOMEM;
			/* changed from now on: compressed, not dropped, if memory runs low */
			pf_flags[PFN(user_pte(old + k) & ~0xfffu)] |= PF_DIRTY;
		}
	}
	if (nimgx) img_forget(old, old + olen);
	struct region *n = add_region(s, s + nlen, r->prot, RG_ANON);
	if (!n) return -ENOMEM;
	for (uint32_t k = 0; k < olen; k += PAGE_SIZE) {
		uint32_t *p = pte_ptr(old + k, 0), e;
		if (!p || !(e = *p)) continue;
		pte_write(p, 0, old + k);
		uint32_t *q = pte_ptr(s + k, 1);
		if (!q) panic("mremap: no table");
		if (e & (2 | SW_RES)) pf_va[PFN(e & ~0xfffu)] = s + k;
		else if (e & SW_SWAP) swap_owner(e >> 4, s + k);	/* zcompact finds it here now */
		pte_write(q, e, s + k);
	}
	/* the old range: its pages moved, the region goes */
	for (struct region **pp = &regions; *pp; pp = &(*pp)->next)
		if (*pp == r) { *pp = r->next; free_region(r); break; }
	return (long)s;
}

/* a page fault from the program, or from the kernel touching its memory */
int vm_fault(uint32_t addr, int write, int exec)
{
	struct region *r = find(addr);
	if (!r || (r->kind & RG_HOLE)) return -1;
	if (write && !(r->prot & PROT_W)) return -1;
	if (exec && !(r->prot & PROT_X)) return -1;
	if (!r->prot) return -1;
	uint32_t va = addr & ~0xfffu, *p = pte_ptr(va, 1);
	if (!p) return -1;
	uint32_t pte = *p;
	if (r->kind & RG_VDSO) {
		uint32_t pa; int pr;
		if (vdso_page(va - r->start, &pa, &pr) || (exec && !(pr & PROT_X)) || write) return -1;
		pte_write(p, pte_make(pa, pr), va);
		return 0;
	}
	int nc = (r->kind & RG_DEV) ? PROT_NC : 0;
	if (r->kind & RG_DEV) {
		uint32_t pa = (pte & 2) ? pte & ~0xfffu : r->file->op->phys(r->file, r->foff + (va - r->start));
		if (!pa) return -1;
		pte_write(p, pte_make(pa, r->prot | nc), va);
		return 0;
	}
	if (pte & (2 | SW_RES)) {
		/* there: used again since the clock passed, or written for the
		 * first time (a file's page becomes the program's own), or rights
		 * from before an mprotect */
		uint32_t pa = pte & ~0xfffu, pfn = PFN(pa);
		if (write) pf_flags[pfn] |= PF_DIRTY;
		int pr = r->prot;
		if ((pf_flags[pfn] & (PF_FILE | PF_DIRTY)) == PF_FILE) pr &= ~PROT_W;
		pte_write(p, pte_make(pa, pr), va);
		vm_soft_faults++;
		return 0;
	}
	uint32_t pa = page_alloc_user();
	if (!pa) panic("out of memory (fault at %x, %u pages in use, %u KB compressed in %u pages)",
		       addr, user_pages, zpool_bytes / 1024, zpool_pages);
	pte = *p;	/* making room may have moved its compressed page (zcompact) */
	user_pages++;
	uint32_t pfn = PFN(pa);
	int pr = r->prot;
	uint32_t slot;
	int in_img = (pte & SW_SWAP) || !nimgx ? 0 : img_find(va, &slot);
	if (pte & SW_SWAP) {
		swap_in(pte >> 4, pa);
		pf_flags[pfn] = PF_USER | PF_DIRTY | ((r->kind & RG_FILE) ? PF_FILE : 0);
		vm_faults_swap++;
	} else if (in_img) {
		/* a resumed program's page, from its saved file (or zeros) */
		if (in_img == 2) {
			if (ck_read_slot(slot, (void *)pa)) panic("resume: its saved file cannot be read (page %x)", va);
		} else {
			memset((void *)pa, 0, PAGE_SIZE);
		}
		vm_faults_img++;
		pf_flags[pfn] = PF_USER | PF_FILE | (write ? PF_DIRTY : 0);
		if (!write) pr &= ~PROT_W;		/* the first write marks it changed */
	} else if (r->kind & RG_FILE) {
		vm_faults_file++;
		uint64_t off = r->foff + (va - r->start);
		uint32_t n = 0;
		if (off < r->fend) {
			uint64_t lim = r->fend - off;
			n = lim < PAGE_SIZE ? (uint32_t)lim : PAGE_SIZE;
		}
		long got = n ? vfs_read_kernel(r->file, (void *)pa, n, off) : 0;
		if (got < 0) { page_free(pa); user_pages--; return -1; }
		if ((uint32_t)got < PAGE_SIZE) memset((uint8_t *)pa + got, 0, PAGE_SIZE - (uint32_t)got);
		pf_flags[pfn] = PF_USER | PF_FILE | (write ? PF_DIRTY : 0);
		if (!write) pr &= ~PROT_W;		/* the first write marks it changed */
	} else {
		vm_faults_zero++;
		memset((void *)pa, 0, PAGE_SIZE);
		pf_flags[pfn] = PF_USER | PF_DIRTY;
	}
	pf_va[pfn] = va;
	if (r->prot & PROT_X) icache_sync_range(pa, PAGE_SIZE);
	pte_write(p, pte_make(pa, pr), va);
	return 0;
}

uint32_t vm_user_pages(void) { return user_pages; }

/* ---- the program's memory, from the kernel ---- */
int user_ptr(uint32_t va, int write, void **k)
{
	uint32_t pte = user_pte(va);
	if (!(pte & 2) || (write && (pte & (1u << 9)))) {
		if (vm_fault(va, write, 0)) return -1;
		pte = user_pte(va);
	}
	if (write) pf_flags[PFN(pte & ~0xfffu)] |= PF_DIRTY;
	*k = (void *)((pte & ~0xfffu) | (va & 0xfff));
	return 0;
}

/* a page of the program kept in RAM while the kernel reads or writes it */
void vm_pin(void *k, int on)
{
	uint32_t pfn = PFN((uint32_t)k & ~0xfffu);
	if (pfn >= NPAGES) return;
	if (on) pf_flags[pfn] |= PF_PIN; else pf_flags[pfn] &= ~PF_PIN;
}

int copy_from_user(void *dst, uint32_t src, uint32_t n)
{
	uint8_t *d = dst;
	while (n) {
		void *k; uint32_t m = PAGE_SIZE - (src & 0xfff);
		if (m > n) m = n;
		if (user_ptr(src, 0, &k)) return -1;
		memcpy(d, k, m); d += m; src += m; n -= m;
	}
	return 0;
}

int copy_to_user(uint32_t dst, const void *src, uint32_t n)
{
	const uint8_t *s = src;
	while (n) {
		void *k; uint32_t m = PAGE_SIZE - (dst & 0xfff);
		if (m > n) m = n;
		if (user_ptr(dst, 1, &k)) return -1;
		memcpy(k, s, m); s += m; dst += m; n -= m;
	}
	return 0;
}

int put_user32(uint32_t dst, uint32_t v) { return copy_to_user(dst, &v, 4); }
int get_user32(uint32_t src, uint32_t *v) { return copy_from_user(v, src, 4); }

int strncpy_from_user(char *dst, uint32_t src, uint32_t n)
{
	for (uint32_t i = 0; i < n; i++) {
		void *k;
		if (user_ptr(src + i, 0, &k)) return -EFAULT;
		dst[i] = *(char *)k;
		if (!dst[i]) return (int)i;
	}
	return -ENAMETOOLONG;
}

/* ---- saved and resumed (ckpt.c) ---- */
#define SAVED(r) (!((r)->kind & (RG_HOLE | RG_VDSO)))
#define PAGED(r) (!((r)->kind & (RG_HOLE | RG_VDSO | RG_DEV)))

void vm_ck_files(void)
{
	for (struct region *r = regions; r; r = r->next)
		if (SAVED(r) && r->file) vfs_ck_ref(r->file);
}

/* what a page is for the save: 0 nothing to save (never touched, or still
 * what its file holds), 1 zeros, 2 its contents, 3 its contents and it is
 * in RAM now */
static int page_kind(struct region *r, uint32_t va)
{
	uint32_t *p = pte_ptr(va, 0), e = p ? *p : 0, slot;
	if (!e) return nimgx ? img_find(va, &slot) : 0;
	if (e & (2 | SW_RES)) {
		uint32_t pa = e & ~0xfffu, pfn = PFN(pa);
		uint32_t f = pf_flags[pfn] & (PF_FILE | PF_DIRTY);
		if (f == PF_FILE && (r->kind & RG_FILE) && !(nimgx && img_find(va, &slot))) return 0;
		const uint32_t *w = (const uint32_t *)pa;
		for (int i = 0; i < 1024; i++) if (w[i]) return 3;
		return 1;
	}
	if (e & SW_SWAP) return (e >> 4) == ZZERO ? 1 : 2;
	return 0;
}

static struct ck_ext { struct region *r; uint32_t *bits, *hot, *zbits, words; } *ckx;
static uint32_t nckx;

void vm_ck_save(struct cbuf *b)
{
	uint32_t n = 0;
	for (struct region *r = regions; r; r = r->next) if (SAVED(r)) n++;
	cb_u32(b, n);
	for (struct region *r = regions; r; r = r->next) {
		if (!SAVED(r)) continue;
		cb_u32(b, r->start); cb_u32(b, r->end);
		cb_u32(b, (uint32_t)r->prot); cb_u32(b, (uint32_t)r->kind);
		cb_u32(b, r->file ? (uint32_t)vfs_ck_ref(r->file) : ~0u);
		cb_u64(b, r->foff); cb_u64(b, r->fend);
	}
	/* the pages, region by region: bitmaps of the saved ones, of those in
	 * RAM now, of the zero ones; slots: first every region's pages in RAM,
	 * then every region's others */
	uint32_t nh = 0, nc = 0, nz = 0, npaged = 0;
	for (struct region *r = regions; r; r = r->next) if (PAGED(r)) npaged++;
	kfree(ckx);
	ckx = kzalloc(npaged * sizeof(*ckx));
	nckx = 0;
	if (!ckx) { b->err = 1; return; }
	for (struct region *r = regions; r; r = r->next) {
		if (!PAGED(r)) continue;
		uint32_t pages = (r->end - r->start) / PAGE_SIZE, words = (pages + 31) / 32;
		struct ck_ext *x = &ckx[nckx++];
		x->r = r; x->words = words;
		x->bits = kzalloc(words * 4); x->hot = kzalloc(words * 4); x->zbits = kzalloc(words * 4);
		if (!x->bits || !x->hot || !x->zbits) { b->err = 1; return; }
		for (uint32_t k = 0; k < pages; k++) {
			uint32_t va = r->start + k * PAGE_SIZE;
			if (!pte_ptr(va, 0) && !nimgx) { k = (((va & ~0xfffffu) + 0x100000u - r->start) / PAGE_SIZE) - 1; continue; }
			int kind = page_kind(r, va);
			uint32_t m = 1u << (k & 31);
			if (kind >= 2) x->bits[k >> 5] |= m;
			if (kind == 3) { x->hot[k >> 5] |= m; nh++; } else if (kind == 2) nc++;
			if (kind == 1) { x->zbits[k >> 5] |= m; nz++; }
		}
	}
	uint32_t base_h = 0, base_c = 0;
	for (uint32_t i = 0; i < nh; i++) { uint32_t sl = ck_slot(); if (!i) base_h = sl; }
	for (uint32_t i = 0; i < nc; i++) { uint32_t sl = ck_slot(); if (!i) base_c = sl; }
	cb_u32(b, nckx);
	uint32_t h = base_h, c = base_c;
	for (uint32_t i = 0; i < nckx; i++) {
		struct ck_ext *x = &ckx[i];
		cb_u32(b, x->r->start); cb_u32(b, (x->r->end - x->r->start) / PAGE_SIZE);
		cb_u32(b, h); cb_u32(b, c);
		cb_put(b, x->bits, x->words * 4);
		cb_put(b, x->hot, x->words * 4);
		cb_put(b, x->zbits, x->words * 4);
		for (uint32_t w = 0; w < x->words; w++) {
			h += (uint32_t)__builtin_popcount(x->hot[w]);
			c += (uint32_t)__builtin_popcount(x->bits[w] & ~x->hot[w]);
		}
	}
	kprintf("checkpoint: %u regions, %u pages in RAM and %u others saved, %u of zeros\n", nckx, nh, nc, nz);
}

static int write_one(uint32_t va)
{
	static uint8_t pg[PAGE_SIZE];
	uint32_t *p = pte_ptr(va, 0), e = p ? *p : 0, slot;
	if (e & (2 | SW_RES)) return ck_write_page((const void *)(e & ~0xfffu));
	if (e & SW_SWAP) return swap_peek(e >> 4, pg) ? -EIO : ck_write_page(pg);
	if (img_find(va, &slot) == 2) return ck_read_slot(slot, pg) ? -EIO : ck_write_page(pg);
	return -EINVAL;
}

/* the saved pages, in the order vm_ck_save gave them slots */
int vm_ck_write(void)
{
	int r = 0;
	for (int pass = 0; pass < 2 && !r; pass++)
		for (uint32_t i = 0; i < nckx && !r; i++) {
			struct ck_ext *x = &ckx[i];
			for (uint32_t k = 0; k < x->words * 32 && !r; k++) {
				uint32_t m = 1u << (k & 31), w = k >> 5;
				int cold = !(x->hot[w] & m);
				if (!(x->bits[w] & m) || cold != pass) continue;	/* pass 0: those in RAM, 1: the others */
				r = write_one(x->r->start + k * PAGE_SIZE);
			}
		}
	for (uint32_t i = 0; i < nckx; i++) { kfree(ckx[i].bits); kfree(ckx[i].hot); kfree(ckx[i].zbits); }
	kfree(ckx); ckx = NULL; nckx = 0;
	return r;
}

int vm_ck_load(struct crd *rd)
{
	uint32_t n = cr_u32(rd);
	if (rd->err || n > 4096) return -1;
	for (uint32_t i = 0; i < n; i++) {
		uint32_t s = cr_u32(rd), e = cr_u32(rd), prot = cr_u32(rd), kind = cr_u32(rd), fid = cr_u32(rd);
		uint64_t foff = cr_u64(rd), fend = cr_u64(rd);
		if (rd->err) return -1;
		struct region *r = add_region(s, e, (int)prot, (int)kind);
		if (!r) return -1;
		if (fid != ~0u) {
			struct file *f = vfs_ck_file(fid);
			if (!f) return -1;
			r->file = f; f->ref++;
		}
		r->foff = foff; r->fend = fend;
	}
	uint32_t nx = cr_u32(rd);
	if (rd->err || nx > n) return -1;
	imgx = kzalloc(nx * sizeof(*imgx));
	if (!imgx && nx) return -1;
	for (uint32_t i = 0; i < nx; i++) {
		struct img_ext *x = &imgx[i];
		x->va = cr_u32(rd); x->npages = cr_u32(rd); x->hslot0 = cr_u32(rd); x->cslot0 = cr_u32(rd);
		uint32_t words = (x->npages + 31) / 32;
		if (rd->err || x->npages > (1u << 20)) return -1;
		uint32_t *mem = kmalloc(words * 4 * 6);
		if (!mem && words) return -1;
		x->bits = mem; x->hot = mem + words; x->zbits = mem + 2 * words;
		x->live = mem + 3 * words; x->hrank = mem + 4 * words; x->crank = mem + 5 * words;
		cr_get(rd, x->bits, words * 4);
		cr_get(rd, x->hot, words * 4);
		cr_get(rd, x->zbits, words * 4);
		uint32_t hc = 0, cc = 0;
		for (uint32_t w = 0; w < words; w++) {
			x->live[w] = x->bits[w] | x->zbits[w];
			x->hrank[w] = hc; x->crank[w] = cc;
			hc += (uint32_t)__builtin_popcount(x->hot[w]);
			cc += (uint32_t)__builtin_popcount(x->bits[w] & ~x->hot[w]);
		}
		nimgx = i + 1;
	}
	img_sorted = 1;
	for (uint32_t i = 0; i + 1 < nimgx; i++)
		if (imgx[i].va + imgx[i].npages * PAGE_SIZE > imgx[i + 1].va) img_sorted = 0;
	return rd->err ? -1 : 0;
}

/* the pages that were in RAM when it was saved, read in one go (they are
 * one after another in the file), while there is room: *pages, *ms */
void vm_ck_preload(uint32_t *pages, uint32_t *ms)
{
	extern void ckpt_progress(uint32_t done, uint32_t total);
	uint32_t t0 = now_us(), n = 0, total = 0, seen = 0;
	for (uint32_t i = 0; i < nimgx; i++)
		for (uint32_t w = 0; w < (imgx[i].npages + 31) / 32; w++) total += (uint32_t)__builtin_popcount(imgx[i].hot[w]);
	for (uint32_t i = 0; i < nimgx; i++) {
		struct img_ext *x = &imgx[i];
		for (uint32_t k = 0; k < x->npages; k++) {
			if (!(x->hot[k >> 5] & (1u << (k & 31)))) continue;
			if (pages_free_count() < 2048) goto out;	/* 8 MB left for what comes next */
			uint32_t va = x->va + k * PAGE_SIZE, *p = pte_ptr(va, 0);
			if ((++seen & 255) == 0) ckpt_progress(seen, total);
			if (p && *p) continue;
			if (!vm_fault(va, 0, 0)) n++;
		}
	}
out:
	*pages = n;
	*ms = (now_us() - t0) / 1000;
}
