/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * nanocache: a QEMU plugin for NanoEmu that counts what the iPod's memory
 * costs, which NanoEmu itself charges nothing for. The iPod reads any block
 * bigger than its 32 KB first-level cache at 279 ns a load (its start
 * screen: 16 KB 4 ns, 256 KB 279 ns, 8 MB 279 ns: no second level), about
 * 190 of its clocks at 684 MHz, so a program that misses often runs far
 * slower there than NanoEmu's instruction count says. This models the
 * first-level data and instruction caches (physical addresses, LRU) and the
 * main TLB (virtual pages: a miss is a walk of the page tables, more loads),
 * and counts for each 256-byte piece of the program's own code (QEMU's; LO
 * to HI) and of the kernel's (KLO to KHI), and for the rest (translated
 * code) together, the instructions run, the cache misses and the TLB
 * misses, in windows of WINDOW instructions written to OUT ("w N INSNS",
 * then "b IDX INSNS DMISS IMISS TLBMISS" for each piece of QEMU's used,
 * "k IDX ..." for the kernel's, "b -1 ..." for the rest).
 * tests/cachesum.py adds them up as the iPod's time.
 *
 *   cc -O2 -fPIC $(pkg-config --cflags glib-2.0) -I QEMU_SRC/include/qemu \
 *      -bundle -Wl,-undefined,dynamic_lookup nanocache.c -o libnanocache.so
 *   -plugin libnanocache.so,lo=0x196250,hi=0x637748,klo=0x09000000,
 *      khi=0x09020000,out=FILE[,dsize=32768,
 *      dassoc=4,dline=32,isize=32768,iassoc=4,iline=32,tlb=128,tlbassoc=2,
 *      window=1250000000]
 *
 * One vCPU (NanoEmu's), so no locks. Translated blocks are counted per run
 * (their lines fetched in order), data per access.
 */
#include <glib.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <qemu-plugin.h>

QEMU_PLUGIN_EXPORT int qemu_plugin_version = QEMU_PLUGIN_VERSION;

struct cache {
	uint32_t sets, ways, shift;
	uint32_t *tag;			/* sets x ways, most recent first; 0 = empty */
};

static int cache_init(struct cache *c, uint32_t size, uint32_t ways, uint32_t line)
{
	uint32_t shift = 0;
	while ((1u << shift) < line) shift++;
	c->ways = ways;
	c->shift = shift;
	c->sets = size / line / ways;
	if (!c->sets || (c->sets & (c->sets - 1)) || (1u << shift) != line) return -1;
	c->tag = g_new0(uint32_t, (size_t)c->sets * ways);
	return 0;
}

/* 1 a hit; a miss puts the block first, the oldest out */
static inline int cache_access(struct cache *c, uint64_t addr)
{
	uint32_t blk = (uint32_t)(addr >> c->shift) | 0x80000000u;	/* never 0 */
	uint32_t *s = c->tag + (size_t)(blk & (c->sets - 1)) * c->ways;
	for (uint32_t w = 0; w < c->ways; w++) {
		if (s[w] == blk) {
			for (; w > 0; w--) s[w] = s[w - 1];
			s[0] = blk;
			return 1;
		}
	}
	for (uint32_t w = c->ways - 1; w > 0; w--) s[w] = s[w - 1];
	s[0] = blk;
	return 0;
}

struct count { uint64_t insns, dmiss, imiss, tlbmiss; };

static struct cache dc, ic, tlb;
static uint32_t lo, hi, nb, klo, khi, nk;
static struct count *cnt;		/* nb pieces of QEMU's, nk of the kernel's, then the rest */
static uint64_t window = 1250000000ull, insns_all, next_dump, nwin;
static FILE *out;
static uint32_t last_dpage = 1, last_ipage = 1;

static uint32_t piece(uint64_t va)
{
	if (va >= lo && va < hi) return (uint32_t)((va - lo) >> 8);
	if (va >= klo && va < khi) return nb + (uint32_t)((va - klo) >> 8);
	return nb + nk;
}

/* a block's instructions by piece (a block may run on into the next) */
#define SEGS 4
struct tbinfo { uint32_t va, bytes, nseg; uint32_t n[SEGS], piece[SEGS]; };

static void dump(void)
{
	fprintf(out, "w %" PRIu64 " %" PRIu64 "\n", nwin, insns_all);
	for (uint32_t i = 0; i < nb + nk + 1; i++) {
		struct count *c = &cnt[i];
		if (!c->insns && !c->dmiss && !c->imiss && !c->tlbmiss) continue;
		fprintf(out, "%c %d %" PRIu64 " %" PRIu64 " %" PRIu64 " %" PRIu64 "\n", i >= nb && i < nb + nk ? 'k' : 'b',
			i < nb ? (int)i : i < nb + nk ? (int)(i - nb) : -1, c->insns, c->dmiss, c->imiss, c->tlbmiss);
	}
	fflush(out);
	memset(cnt, 0, sizeof(*cnt) * (nb + nk + 1));
	nwin++;
}

static void tb_exec(unsigned int vcpu, void *ud)
{
	struct tbinfo *t = ud;
	struct count *c = &cnt[t->piece[0]];
	for (uint32_t s = 0; s < t->nseg; s++) {
		cnt[t->piece[s]].insns += t->n[s];
		insns_all += t->n[s];
	}
	uint32_t page = t->va >> 12;
	if (page != last_ipage) {
		last_ipage = page;
		if (!cache_access(&tlb, (uint64_t)page << 12)) c->tlbmiss++;
	}
	uint32_t line = 1u << ic.shift;
	for (uint32_t a = t->va & ~(line - 1); a < t->va + t->bytes; a += line)
		if (!cache_access(&ic, a)) c->imiss++;
	if (insns_all >= next_dump) {
		next_dump = insns_all + window;
		dump();
	}
}

static void mem_access(unsigned int vcpu, qemu_plugin_meminfo_t info, uint64_t va, void *ud)
{
	struct qemu_plugin_hwaddr *hw = qemu_plugin_get_hwaddr(info, va);
	if (hw && qemu_plugin_hwaddr_is_io(hw)) return;
	uint64_t pa = hw ? qemu_plugin_hwaddr_phys_addr(hw) : va;
	struct count *c = &cnt[(uint32_t)(uintptr_t)ud];
	if (!cache_access(&dc, pa)) c->dmiss++;
	uint32_t page = (uint32_t)(va >> 12);
	if (page != last_dpage) {
		last_dpage = page;
		if (!cache_access(&tlb, (uint64_t)page << 12)) c->tlbmiss++;
	}
}

static void tb_trans(qemu_plugin_id_t id, struct qemu_plugin_tb *tb)
{
	size_t n = qemu_plugin_tb_n_insns(tb);
	if (!n) return;
	struct qemu_plugin_insn *first = qemu_plugin_tb_get_insn(tb, 0), *last = qemu_plugin_tb_get_insn(tb, n - 1);
	uint64_t va = qemu_plugin_insn_vaddr(first);
	struct tbinfo *t = g_new(struct tbinfo, 1);	/* kept: QEMU may run the block until it is flushed */
	t->va = (uint32_t)va;
	t->bytes = (uint32_t)(qemu_plugin_insn_vaddr(last) + qemu_plugin_insn_size(last) - va);
	t->nseg = 0;
	for (size_t i = 0; i < n; i++) {
		uint32_t p = piece(qemu_plugin_insn_vaddr(qemu_plugin_tb_get_insn(tb, i)));
		if (t->nseg && (t->piece[t->nseg - 1] == p || t->nseg == SEGS)) {
			t->n[t->nseg - 1]++;
		} else {
			t->piece[t->nseg] = p;
			t->n[t->nseg++] = 1;
		}
	}
	qemu_plugin_register_vcpu_tb_exec_cb(tb, tb_exec, QEMU_PLUGIN_CB_NO_REGS, t);
	for (size_t i = 0; i < n; i++) {
		struct qemu_plugin_insn *insn = qemu_plugin_tb_get_insn(tb, i);
		qemu_plugin_register_vcpu_mem_cb(insn, mem_access, QEMU_PLUGIN_CB_NO_REGS, QEMU_PLUGIN_MEM_RW,
						 (void *)(uintptr_t)piece(qemu_plugin_insn_vaddr(insn)));
	}
}

static void at_exit(qemu_plugin_id_t id, void *p)
{
	dump();
	fclose(out);
}

QEMU_PLUGIN_EXPORT int qemu_plugin_install(qemu_plugin_id_t id, const qemu_info_t *info, int argc, char **argv)
{
	uint32_t dsize = 32768, dassoc = 4, dline = 32, isize = 32768, iassoc = 4, iline = 32, tlbn = 128, tlbassoc = 2;
	const char *path = NULL;
	for (int i = 0; i < argc; i++) {
		char *v = strchr(argv[i], '=');
		if (!v) return -1;
		*v++ = 0;
		uint64_t x = strtoull(v, NULL, 0);
		if (!strcmp(argv[i], "lo")) lo = (uint32_t)x;
		else if (!strcmp(argv[i], "hi")) hi = (uint32_t)x;
		else if (!strcmp(argv[i], "klo")) klo = (uint32_t)x;
		else if (!strcmp(argv[i], "khi")) khi = (uint32_t)x;
		else if (!strcmp(argv[i], "out")) path = v;
		else if (!strcmp(argv[i], "window")) window = x;
		else if (!strcmp(argv[i], "dsize")) dsize = (uint32_t)x;
		else if (!strcmp(argv[i], "dassoc")) dassoc = (uint32_t)x;
		else if (!strcmp(argv[i], "dline")) dline = (uint32_t)x;
		else if (!strcmp(argv[i], "isize")) isize = (uint32_t)x;
		else if (!strcmp(argv[i], "iassoc")) iassoc = (uint32_t)x;
		else if (!strcmp(argv[i], "iline")) iline = (uint32_t)x;
		else if (!strcmp(argv[i], "tlb")) tlbn = (uint32_t)x;
		else if (!strcmp(argv[i], "tlbassoc")) tlbassoc = (uint32_t)x;
		else return -1;
	}
	if (!path || hi <= lo) return -1;
	if (cache_init(&dc, dsize, dassoc, dline) || cache_init(&ic, isize, iassoc, iline) ||
	    cache_init(&tlb, tlbn * 4096, tlbassoc, 4096)) return -1;
	nb = (hi - lo + 255) / 256;
	nk = khi > klo ? (khi - klo + 255) / 256 : 0;
	cnt = g_new0(struct count, nb + nk + 1);
	out = fopen(path, "w");
	if (!out) return -1;
	fprintf(out, "nanocache lo %x hi %x klo %x khi %x d %u/%u/%u i %u/%u/%u tlb %u/%u window %" PRIu64 "\n",
		lo, hi, klo, khi, dsize, dassoc, dline, isize, iassoc, iline, tlbn, tlbassoc, window);
	next_dump = window;
	qemu_plugin_register_vcpu_tb_trans_cb(id, tb_trans);
	qemu_plugin_register_atexit_cb(id, at_exit, NULL);
	return 0;
}
