// SPDX-License-Identifier: GPL-2.0-only
/*
 * nanokern/zpool.h on the build computer: objects of random sizes stored,
 * read back byte for byte and freed in random order, objects crossing
 * pages, pages running out, every page back at the end, half-empty runs
 * compacted (each object moved told to its owner, and intact), and how much of
 * its pages the pool fills with sizes as the Mac's RAM compresses
 * (a saved Mac OS X 10.0's ram.img through nanokern's LZ4).
 *   cc -O1 -g -Wall -o /tmp/zt nanokern/tests/zpool_test.c && /tmp/zt   -> ZPOOL_OK
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ZNONE 0xffffffffu
#define NP 8192
static uint8_t arena[NP][4096];
static uint16_t freel[NP];
static int nfree, limit = NP;
static int bad;

static int zp_alloc(uint32_t *pfn)
{
	if (!nfree || NP - nfree >= limit)
		return -1;
	*pfn = freel[--nfree];
	memset(arena[*pfn], 0xa5, 4096);	/* not zeroed, as on the iPod */
	return 0;
}
static void zp_free(uint32_t pfn)
{
	freel[nfree++] = (uint16_t)pfn;
}
static void zp_panic(const char *fmt, uint32_t h)
{
	printf("PANIC: ");
	printf(fmt, h);
	printf("\n");
	exit(1);
}
#define ZP_PAGE(pfn) (arena[pfn])
#define ZP_ALLOC(p) zp_alloc(p)
#define ZP_FREE(pfn) zp_free(pfn)
#define ZP_ZALLOC(n) calloc(1, n)
#define ZP_KFREE(p) free(p)
#define ZP_NPAGES NP
#define ZP_PANIC zp_panic
static void moved(uint32_t owner, uint32_t oldh, uint32_t newh);
#define ZP_MOVED(o, a, b) moved(o, a, b)
#include "../zpool.h"

static void check(int ok, const char *what)
{
	printf("  %s %s\n", ok ? "ok  " : "FAIL", what);
	if (!ok)
		bad++;
}

static uint32_t rnd(void)
{
	static uint32_t x = 2463534242u;

	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	return x;
}

/* an object: the 2-byte length, then len bytes from its seed */
static void fill(uint8_t *b, uint32_t len, uint32_t seed)
{
	b[0] = (uint8_t)len;
	b[1] = (uint8_t)(len >> 8);
	for (uint32_t i = 0; i < len; i++)
		b[2 + i] = (uint8_t)(seed * 2654435761u >> 24 ^ i * 31 ^ seed);
}

#define MAXO 12000
static uint32_t oh[MAXO], olen[MAXO], oseed[MAXO];
static int on;
static int moved_bad, moved_n;

/* zcompact moved object owner (an index into oh) */
static void moved(uint32_t owner, uint32_t oldh, uint32_t newh)
{
	if (owner >= (uint32_t)on || oh[owner] != oldh)
		moved_bad++;
	else
		oh[owner] = newh;
	moved_n++;
}

static int verify(int k)
{
	static uint8_t want[4096], tmp[4096];
	uint32_t len;
	const uint8_t *p = zs_read(oh[k], tmp, &len);

	fill(want, olen[k], oseed[k]);
	return len == olen[k] && !memcmp(p, want + 2, len);
}

int main(void)
{
	static uint8_t buf[4096];

	for (int i = 0; i < NP; i++)
		freel[nfree++] = (uint16_t)(NP - 1 - i);

	printf("the runs: each class fills its pages\n");
	{
		int worst = 1000;

		zs_geometry();
		for (int c = 1; c < ZS_CLASSES; c++) {
			int use = zs_cap[c] * c * 64 * 1000 / (zs_np[c] * 4096);

			if (c <= 54 && use < worst)	/* up to 3.4 KB, swap.c's largest */
				worst = use;
		}
		printf("  the emptiest class up to 3.4 KB fills %d.%d%% of its pages\n", worst / 10, worst % 10);
		check(worst >= 810, "every class used to 3.4 KB fills at least 81% (it was 41% at 2.1 KB)");
		check(zs_np[33] > 1 && zs_cap[33] * 33 * 64 > 4096, "a 2.1 KB class shares pages (it took one each before)");
	}

	printf("objects in and out, at random\n");
	{
		int ok = 1, cross = 0, full = 0, empty = 1;

		for (int step = 0; step < 200000; step++) {
			if (on < 9000 && (on < 50 || rnd() % 100 < 52)) {
				uint32_t len = 1 + rnd() % 3400, seed = rnd(), h;

				fill(buf, len, seed);
				h = zalloc(len);
				if (h == ZNONE) {
					full = 1;
					break;
				}
				zs_write(h, buf, len + 2);
				{
					struct zspage *z = zs_get(h);
					uint32_t off = (h & 63) * z->cls * 64u;

					cross += (off & 4095) + 2 + len > 4096;
				}
				oh[on] = h;
				olen[on] = len;
				oseed[on++] = seed;
			} else if (on) {
				int k = rnd() % on;

				if (!verify(k))
					ok = 0;
				zfree(oh[k]);
				oh[k] = oh[--on];
				olen[k] = olen[on];
				oseed[k] = oseed[on];
			}
		}
		for (int k = 0; k < on; k++)
			if (!verify(k))
				ok = 0;
		check(!full, "room for them all");
		check(ok, "every object read back as it was stored");
		check(cross > 1000, "objects crossing from one page into the next");
		printf("  %d objects crossed pages\n", cross);
		{
			uint32_t sum = 0;

			for (int k = 0; k < on; k++)
				sum += olen[k];
			check(zpool_objs == (uint32_t)on && zpool_bytes == sum, "the counts");
			check(zpool_pages == (uint32_t)(NP - nfree), "the pool's pages are the pages taken");
		}
		while (on) {
			zfree(oh[--on]);
		}
		check(zpool_pages == 0 && nfree == NP && zpool_objs == 0 && zpool_bytes == 0, "all freed: every page back");
		for (int c = 0; c < ZS_CLASSES; c++)
			if (zs_partial[c])
				empty = 0;
		check(empty, "no runs left on the lists");
	}

	printf("pages running out\n");
	{
		int got = 0, failed = 0;

		limit = 7;
		for (int i = 0; i < 40; i++) {
			uint32_t len = 2100 + (i % 3) * 600, h = zalloc(len);	/* 4-page runs among them */

			if (h == ZNONE) {
				failed++;
				continue;
			}
			fill(buf, len, i);
			zs_write(h, buf, len + 2);
			oh[on] = h;
			olen[on] = len;
			oseed[on++] = i;
			got++;
		}
		check(got > 0 && failed > 0, "some stored, then none: no room");
		check(zpool_pages <= 7 && zpool_pages == (uint32_t)(NP - nfree), "never more pages than there were, none lost on a failed run");
		{
			int ok = 1;

			for (int k = 0; k < on; k++)
				if (!verify(k))
					ok = 0;
			check(ok, "what was stored is intact");
		}
		while (on)
			zfree(oh[--on]);
		check(nfree == NP, "every page back");
		limit = NP;
	}

	printf("half-empty runs compacted\n");
	{
		int ok = 1;
		uint32_t before, after, sum = 0, got;

		for (int i = 0; i < 9000; i++) {
			uint32_t len = 16 + rnd() % 3385, seed = rnd(), h = zalloc(len);

			if (h == ZNONE)
				break;
			fill(buf, len, seed);
			zs_write(h, buf, len + 2);
			zs_set_owner(h, on);
			oh[on] = h;
			olen[on] = len;
			oseed[on++] = seed;
		}
		/* three in five freed at random: runs left half empty */
		for (int k = 0; k < on;) {
			if (rnd() % 5 < 3) {
				zfree(oh[k]);
				oh[k] = oh[--on];
				olen[k] = olen[on];
				oseed[k] = oseed[on];
				if (k < on)
					zs_set_owner(oh[k], k);
			} else {
				k++;
			}
		}
		before = zpool_pages;
		printf("  %d objects, %u KB in %u KB, %u KB spare\n", on, zpool_bytes / 1024, zpool_pages * 4, zpool_waste_kb());
		got = zcompact(5);
		check(moved_n <= 5, "at most the moves asked for");
		while (zcompact(1000000))
			;
		after = zpool_pages;
		printf("  compacted: %u KB in %u KB (%u pages freed, %d moves), %u KB spare\n",
		       zpool_bytes / 1024, zpool_pages * 4, before - after, moved_n, zpool_waste_kb());
		(void)got;
		check(!moved_bad, "each move told to the object's owner, at its old handle");
		for (int k = 0; k < on; k++) {
			if (!verify(k))
				ok = 0;
			sum += olen[k];
		}
		check(ok, "every object intact after the moves");
		check(after * 10 < before * 8, "a fifth of the pages back or more");
		check(zpool_waste_kb() * 10 < zpool_pages * 4, "under a tenth spare after");
		check(zpool_objs == (uint32_t)on && zpool_bytes == sum && zpool_pages == (uint32_t)(NP - nfree), "the counts");
		while (on)
			zfree(oh[--on]);
		check(zpool_pages == 0 && nfree == NP, "all freed: every page back");
	}

	printf("the Mac's RAM as LZ4 makes it\n");
	{
		/* sizes as that ram.img's 21905 pages compress (512-byte steps) */
		static const int hist[7] = { 2894, 2201, 2454, 2922, 4671, 3991, 1504 };
		double bytes = 0, old = 0;
		int n = 0;

		for (int b = 0; b < 7; b++)
			for (int i = 0; i < hist[b] / 4 && on < MAXO; i++) {
				uint32_t len = b * 512 + rnd() % 512, h;
				int c = (len + 2 + 63) / 64, cap = 4096 / (c * 64);

				if (len < 16 || len > 3400)
					continue;
				h = zalloc(len);
				if (h == ZNONE)
					break;
				oh[on++] = h;
				bytes += len;
				old += 4096.0 / (cap > 64 ? 64 : cap);
				n++;
			}
		printf("  %d pages: %.1f MB compressed, the pool %.1f MB (%.0f%% of the pages), one class a page took %.1f MB (%.0f%%)\n",
		       n, bytes / 1048576, zpool_pages * 4096.0 / 1048576, 100.0 * zpool_pages / n, old / 1048576, 100.0 * old / (n * 4096.0));
		check(zpool_pages * 4096.0 < old * 0.80, "at least a fifth less memory than one class a page");
		check(zpool_pages * 4096.0 < bytes * 1.12, "within 12% of the compressed bytes");
		while (on)
			zfree(oh[--on]);
		check(nfree == NP, "every page back");
	}

	if (bad) {
		printf("ZPOOL_FAIL (%d)\n", bad);
		return 1;
	}
	printf("ZPOOL_OK\n");
	return 0;
}
