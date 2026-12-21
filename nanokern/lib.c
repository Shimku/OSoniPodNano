/* SPDX-License-Identifier: GPL-2.0-only */
/* nanokern: memory and string helpers, CRC-32 (the flash map's) and a
 * kernel heap (a first-fit free list over one region) */
#include "hw.h"
#include "lib.h"

void *memcpy(void *d, const void *s, size_t n)
{
	uint8_t *dd = d; const uint8_t *ss = s;
	if (!(((uintptr_t)dd | (uintptr_t)ss | n) & 3)) {
		uint32_t *d4 = d; const uint32_t *s4 = s;
		for (size_t i = 0; i < n / 4; i++) d4[i] = s4[i];
		return d;
	}
	while (n--) *dd++ = *ss++;
	return d;
}

void *memmove(void *d, const void *s, size_t n)
{
	uint8_t *dd = d; const uint8_t *ss = s;
	if (dd < ss || dd >= ss + n) return memcpy(d, s, n);
	while (n--) dd[n] = ss[n];
	return d;
}

void *memset(void *d, int c, size_t n)
{
	uint8_t *dd = d;
	if (!(((uintptr_t)dd | n) & 3)) {
		uint32_t v = (uint8_t)c * 0x01010101u, *d4 = d;
		for (size_t i = 0; i < n / 4; i++) d4[i] = v;
		return d;
	}
	while (n--) *dd++ = (uint8_t)c;
	return d;
}

int memcmp(const void *a, const void *b, size_t n)
{
	const uint8_t *x = a, *y = b;
	for (; n; n--, x++, y++) if (*x != *y) return *x - *y;
	return 0;
}

size_t strlen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }
int strcmp(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return (uint8_t)*a - (uint8_t)*b; }
int strncmp(const char *a, const char *b, size_t n) { for (; n && *a && *a == *b; n--) a++, b++; return n ? (uint8_t)*a - (uint8_t)*b : 0; }
char *strncpy0(char *d, const char *s, size_t n) { size_t i = 0; if (!n) return d; for (; i + 1 < n && s[i]; i++) d[i] = s[i]; d[i] = 0; return d; }
int tolower_(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
int strcasecmp_(const char *a, const char *b) { while (*a && tolower_(*a) == tolower_(*b)) a++, b++; return tolower_((uint8_t)*a) - tolower_((uint8_t)*b); }

uint32_t crc32_le(uint32_t crc, const void *p, size_t n)
{
	const uint8_t *b = p;
	while (n--) {
		crc ^= *b++;
		for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xedb88320u & -(crc & 1));
	}
	return crc;
}

/* ---- the kernel heap ---- */
struct blk { size_t size; struct blk *next; };	/* size includes the header */
static struct blk *freelist;

void kheap_init(void *base, size_t size)
{
	freelist = base;
	freelist->size = size & ~7u;
	freelist->next = NULL;
}

void *kmalloc(size_t n)
{
	n = (n + sizeof(struct blk) + 7) & ~7u;
	for (struct blk **pp = &freelist; *pp; pp = &(*pp)->next) {
		struct blk *b = *pp;
		if (b->size < n) continue;
		if (b->size - n >= 64) {
			struct blk *r = (struct blk *)((char *)b + n);
			r->size = b->size - n; r->next = b->next;
			*pp = r; b->size = n;
		} else {
			*pp = b->next;
		}
		return b + 1;
	}
	return NULL;
}

void *kzalloc(size_t n) { void *p = kmalloc(n); if (p) memset(p, 0, n); return p; }

void kfree(void *p)
{
	if (!p) return;
	struct blk *b = (struct blk *)p - 1, **pp = &freelist;
	while (*pp && *pp < b) pp = &(*pp)->next;
	b->next = *pp; *pp = b;
	if (b->next && (char *)b + b->size == (char *)b->next) { b->size += b->next->size; b->next = b->next->next; }
	/* join with the one before */
	for (struct blk *q = freelist; q && q->next; q = q->next)
		if ((char *)q + q->size == (char *)q->next) { q->size += q->next->size; q->next = q->next->next; }
}

/* free bytes in the heap, and the biggest piece (for the stats line) */
size_t kheap_free(size_t *biggest)
{
	size_t f = 0, b = 0;
	for (struct blk *q = freelist; q; q = q->next) { f += q->size; if (q->size > b) b = q->size; }
	if (biggest) *biggest = b;
	return f;
}
