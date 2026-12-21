/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * nanokern: the pool for compressed pages (swap.c). Objects come in classes
 * of 64-byte steps; a class's objects are packed one after another into a
 * run of 1 to ZS_MAXP pages (a zspage), the run length chosen per class to
 * waste the least, and an object may cross from one of its pages into the
 * next. One class to a page, as it was, stored the Mac's RAM in 64% of its
 * size where LZ4 had made 44%: an object of 2 to 3.4 KB took a whole page.
 *
 * The including file defines, before including:
 *   ZP_PAGE(pfn)     the page's bytes (uint8_t *)
 *   ZP_ALLOC(&pfn)   a free page: 0 and its number, or -1
 *   ZP_FREE(pfn)     a page back
 *   ZP_ZALLOC(n)     zeroed memory, ZP_KFREE(p)
 *   ZP_NPAGES        how many page numbers there are
 *   ZP_PANIC(...)
 *   ZP_MOVED(owner, old, new)  (optional) zcompact moved an object: its
 *                    owner (zs_set_owner) now finds it under the new handle
 * Handles: the zspage's first page number << 6 | the object's index.
 */
#ifndef ZPOOL_H
#define ZPOOL_H

#define ZS_MAXP 4
#define ZS_CLASSES 65		/* class c: objects of c * 64 bytes, 1 to 64 */

struct zspage {
	uint16_t pfn[ZS_MAXP];
	uint8_t cls, np, used, cap;
	uint64_t map;			/* objects in use */
	struct zspage *next;		/* on partial[cls] while not full */
	uint32_t own[];			/* each object's owner, for zcompact */
};

static struct zspage *zs_of[ZP_NPAGES];		/* by the first page */
static struct zspage *zs_partial[ZS_CLASSES];
static uint8_t zs_np[ZS_CLASSES], zs_cap[ZS_CLASSES];
uint32_t zpool_pages, zpool_objs, zpool_bytes, zpool_moves;

/* each class's run length: the most of its pages used, the shortest run on a tie */
static void zs_geometry(void)
{
	for (uint32_t c = 1; c < ZS_CLASSES; c++) {
		uint32_t best = 0, bnp = 1, bcap = 1;
		for (uint32_t np = 1; np <= ZS_MAXP; np++) {
			uint32_t cap = np * 4096 / (c * 64);
			if (cap > 64) cap = 64;
			uint32_t use = cap * c * 64 * 1000 / (np * 4096);	/* per mille */
			if (use > best) { best = use; bnp = np; bcap = cap; }
		}
		zs_np[c] = (uint8_t)bnp;
		zs_cap[c] = (uint8_t)bcap;
	}
}

/* copy n bytes at byte off of the zspage's run, in (to) or out (from) */
static void zs_copy(struct zspage *z, uint32_t off, uint8_t *buf, uint32_t n, int in)
{
	while (n) {
		uint32_t pg = off >> 12, o = off & 4095, k = 4096 - o;
		if (k > n) k = n;
		uint8_t *p = ZP_PAGE(z->pfn[pg]) + o;
		if (in) memcpy(p, buf, k);
		else memcpy(buf, p, k);
		off += k; buf += k; n -= k;
	}
}

/* room for an object of len bytes (with its 2-byte length): its handle, or ZNONE */
static uint32_t zalloc(uint32_t len)
{
	uint32_t c = (len + 2 + 63) / 64;
	if (c >= ZS_CLASSES) return ZNONE;
	if (!zs_np[1]) zs_geometry();
	struct zspage *z = zs_partial[c];
	if (!z) {
		z = ZP_ZALLOC(sizeof(*z) + zs_cap[c] * sizeof(z->own[0]));
		if (!z) return ZNONE;
		z->cls = (uint8_t)c; z->np = zs_np[c]; z->cap = zs_cap[c];
		for (uint32_t i = 0; i < z->np; i++) {
			uint32_t pfn;
			if (ZP_ALLOC(&pfn)) {
				while (i--) ZP_FREE(z->pfn[i]);
				ZP_KFREE(z);
				return ZNONE;
			}
			z->pfn[i] = (uint16_t)pfn;
		}
		zs_of[z->pfn[0]] = z;
		z->next = zs_partial[c]; zs_partial[c] = z;
		zpool_pages += z->np;
	}
	uint32_t i = (uint32_t)__builtin_ctzll(~z->map);
	z->map |= 1ull << i;
	if (++z->used == z->cap) zs_partial[c] = z->next;	/* full: off the list */
	zpool_objs++; zpool_bytes += len;
	return (uint32_t)z->pfn[0] << 6 | i;
}

static struct zspage *zs_get(uint32_t h)
{
	struct zspage *z = (h >> 6) < ZP_NPAGES ? zs_of[h >> 6] : 0;
	if (!z || !(z->map >> (h & 63) & 1)) ZP_PANIC("swap: no such object (%x)", h);
	return z;
}

/* the object's bytes in (n of them, the length first) */
static void zs_write(uint32_t h, uint8_t *buf, uint32_t n)
{
	struct zspage *z = zs_get(h);
	zs_copy(z, (h & 63) * z->cls * 64u, buf, n, 1);
}

/*
 * the object's compressed bytes: where they lie if in one page, else
 * copied out to tmp (at least 4096 bytes); *len their count
 */
static const uint8_t *zs_read(uint32_t h, uint8_t *tmp, uint32_t *len)
{
	struct zspage *z = zs_get(h);
	uint32_t off = (h & 63) * z->cls * 64u;
	uint8_t hd[2];
	zs_copy(z, off, hd, 2, 0);
	*len = hd[0] | hd[1] << 8;
	if ((off & 4095) + 2 + *len <= 4096) return ZP_PAGE(z->pfn[off >> 12]) + (off & 4095) + 2;
	zs_copy(z, off + 2, tmp, *len, 0);
	return tmp;
}

static void zs_unlist(struct zspage *z)
{
	for (struct zspage **pp = &zs_partial[z->cls]; *pp; pp = &(*pp)->next)
		if (*pp == z) { *pp = z->next; break; }
}

/* object i of z gone (freed or moved): the run's pages go when it is empty */
static void zs_release(struct zspage *z, uint32_t i)
{
	int was_full = z->used == z->cap;
	z->map &= ~(1ull << i);
	z->used--;
	if (!z->used) {
		if (!was_full) zs_unlist(z);
		zs_of[z->pfn[0]] = 0;
		for (uint32_t k = 0; k < z->np; k++) ZP_FREE(z->pfn[k]);
		zpool_pages -= z->np;
		ZP_KFREE(z);
	} else if (was_full) {
		z->next = zs_partial[z->cls]; zs_partial[z->cls] = z;
	}
}

static void zfree(uint32_t h)
{
	struct zspage *z = zs_get(h);
	uint8_t hd[2];
	zs_copy(z, (h & 63) * z->cls * 64u, hd, 2, 0);
	zpool_objs--; zpool_bytes -= hd[0] | hd[1] << 8;
	zs_release(z, h & 63);
}

/* who holds the object (a page's address for swap.c), for zcompact */
static void zs_set_owner(uint32_t h, uint32_t owner)
{
	zs_get(h)->own[h & 63] = owner;
}

/* the pages the pool holds beyond its objects (with their lengths), KB */
static uint32_t zpool_waste_kb(void)
{
	uint32_t used = (zpool_bytes + 2 * zpool_objs) / 1024;
	return zpool_pages * 4 > used ? zpool_pages * 4 - used : 0;
}

#ifdef ZP_MOVED
/*
 * Frees leave runs half empty (the Mac's RAM in a long session: 42 MB of
 * objects in 50 MB of pages). A class's objects are moved out of its
 * emptiest run into its fullest others while their free slots can take
 * them all, the emptied run's pages going back; ZP_MOVED tells each
 * object's owner its new handle. At most max objects; the pages freed.
 */
static uint32_t zcompact(uint32_t max)
{
	static uint8_t tmp[4096];
	uint32_t freed = 0;

	for (uint32_t c = 1; c < ZS_CLASSES && max; c++) {
		for (;;) {
			struct zspage *src = 0;
			uint32_t slots = 0, n = 0;
			for (struct zspage *z = zs_partial[c]; z; z = z->next) {
				slots += z->cap - z->used; n++;
				if (!src || z->used < src->used) src = z;
			}
			if (n < 2 || slots - (src->cap - src->used) < src->used || src->used > max) break;
			uint64_t m = src->map;
			uint32_t np = src->np, left = src->used;
			while (m) {
				uint32_t i = (uint32_t)__builtin_ctzll(m);
				m &= m - 1;
				struct zspage *dst = 0;
				for (struct zspage *z = zs_partial[c]; z; z = z->next)
					if (z != src && (!dst || z->used > dst->used)) dst = z;
				if (!dst) ZP_PANIC("swap: nowhere to move (%x)", c);
				uint32_t j = (uint32_t)__builtin_ctzll(~dst->map);
				dst->map |= 1ull << j;
				if (++dst->used == dst->cap) zs_unlist(dst);
				uint32_t so = i * c * 64u, dof = j * c * 64u;
				zs_copy(src, so, tmp, 2, 0);
				uint32_t len = 2 + (tmp[0] | tmp[1] << 8);
				zs_copy(src, so, tmp, len, 0);
				zs_copy(dst, dof, tmp, len, 1);
				uint32_t owner = src->own[i];
				dst->own[j] = owner;
				uint32_t oh = (uint32_t)src->pfn[0] << 6 | i, nh = (uint32_t)dst->pfn[0] << 6 | j;
				zs_release(src, i);	/* the last one frees src */
				ZP_MOVED(owner, oh, nh);
				zpool_moves++;
				max--;
				if (!--left) freed += np;
			}
		}
	}
	return freed;
}
#endif

#endif
