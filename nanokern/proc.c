/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * nanokern: the program. A static ARM Linux ELF (QEMU is one) from the
 * iPod's volume, its segments mapped from the file (pages come from the
 * flash when first touched, so QEMU's 6 MB of code costs only what runs),
 * its stack set up as Linux does (argc, argv, envp, the auxiliary vector
 * musl reads), and the kernel's entry from user mode: traps.
 */
#include "hw.h"
#include "lib.h"
#include "mmu.h"
#include "proc.h"
#include "vfs.h"
#include "hwcap.h"
#define NK_KERNEL
#include "vdso.h"

void irq_handler(void);
void vfs_set_exe(const char *p);
uint32_t exe_hwcap;
uint32_t prog_code_lo, prog_code_hi;	/* the program's own code (the profiler's range; saved with it, ckpt.c) */
int want_prof;
void prof_init(uint32_t lo, uint32_t hi);
void prof_sample(uint32_t pc, int user);
void prof_sample_lr(uint32_t pc, uint32_t lr);
extern uint64_t prof_kernel_us[6];
extern int prof_on;

static uint32_t rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint32_t rd16(const uint8_t *p) { return p[0] | p[1] << 8; }

/* the CPU's own features (hwcap.h; mvfr: its two VFP feature registers,
 * for the log), and what programs are told */
uint32_t cpu_features(uint32_t mvfr[2])
{
	uint32_t mvfr0, mvfr1;
	__asm__ volatile(".fpu vfpv3\n\tvmrs %0, mvfr0" : "=r"(mvfr0));
	__asm__ volatile(".fpu vfpv3\n\tvmrs %0, mvfr1" : "=r"(mvfr1));
	if (mvfr) { mvfr[0] = mvfr0; mvfr[1] = mvfr1; }
	return hwcap_has(mvfr0, mvfr1);
}

uint32_t cpu_hwcap(void) { return hwcap_told(cpu_features(NULL)); }

/*
 * Which core this is and what caches it lists, in lines the start screen
 * shows whole (it cuts them at 50): the iPod reads a 256 KB block as slowly
 * as an 8 MB one (279 ns), so there is no second-level cache in use. MIDR
 * names the core (Cortex-A5 410fc05x, A7 410fc07x); CLIDR lists the cache
 * levels this core knows (an A7's own L2 is there; an A5's or A9's is a
 * separate controller and is not); ACTLR holds the core's own switches
 * (an A8's L2 is enabled there). All are architectural reads at PL1.
 */
void cpu_report(void)
{
	uint32_t midr, ctr, clidr, actlr;
	__asm__ volatile("mrc p15, 0, %0, c0, c0, 0" : "=r"(midr));
	__asm__ volatile("mrc p15, 0, %0, c0, c0, 1" : "=r"(ctr));
	__asm__ volatile("mrc p15, 1, %0, c0, c0, 1" : "=r"(clidr));
	__asm__ volatile("mrc p15, 0, %0, c1, c0, 1" : "=r"(actlr));
	kprintf("cpu: midr %x, clidr %x\n", midr, clidr);
	kprintf("cpu: ctr %x, actlr %x\n", ctr, actlr);
	char b[64];
	int k = ksnprintf(b, sizeof(b), "cache:");
	for (uint32_t lv = 0; lv < 7; lv++) {
		uint32_t type = (clidr >> (lv * 3)) & 7;	/* 1 I, 2 D, 3 both apart, 4 unified */
		if (!type) break;
		for (uint32_t ind = 0; ind < 2; ind++) {
			if (ind ? !(type & 1) : type == 1) continue;	/* the data (or unified) side, then the instruction side */
			uint32_t ccs;
			/* CSSELR picks the cache, CCSIDR describes it */
			__asm__ volatile("mcr p15, 2, %1, c0, c0, 0\n\tisb\n\tmrc p15, 1, %0, c0, c0, 0" : "=r"(ccs) : "r"(lv << 1 | ind) : "memory");
			uint32_t line = 16u << (ccs & 7), ways = ((ccs >> 3) & 0x3ff) + 1, sets = ((ccs >> 13) & 0x7fff) + 1;
			k += ksnprintf(b + k, sizeof(b) - k, " L%u%s %uK/%uw/%u", lv + 1, type == 4 ? "" : ind ? "i" : "d",
				       sets * ways * line / 1024, ways, line);
		}
	}
	kprintf("%s\n", b);
}

int exec_program(const char *path, const char *const *argv, const char *const *envp)
{
	struct file *f;
	uint8_t eh[52];
	int r = vfs_open(path, 0, &f);
	if (r) return r;
	if (vfs_read_kernel(f, eh, 52, 0) != 52 || memcmp(eh, "\177ELF\1\1\1", 7) || rd16(eh + 18) != 40) {
		file_put(f);
		return -EINVAL;
	}
	uint32_t entry = rd32(eh + 24), phoff = rd32(eh + 28), phnum = rd16(eh + 44);
	uint32_t phdr_va = 0, top = 0, code_lo = 0, code_hi = 0;
	uint8_t ph[32];
	for (uint32_t i = 0; i < phnum; i++) {
		vfs_read_kernel(f, ph, 32, phoff + i * 32);
		uint32_t type = rd32(ph), off = rd32(ph + 4), va = rd32(ph + 8), fsz = rd32(ph + 16), msz = rd32(ph + 20), fl = rd32(ph + 24);
		if (type == 6) phdr_va = va;		/* PT_PHDR */
		if (type != 1 || !msz) continue;	/* PT_LOAD */
		int prot = (fl & 4 ? PROT_R : 0) | (fl & 2 ? PROT_W : 0) | (fl & 1 ? PROT_X : 0);
		/* the segment from its page start: the file's bytes, then zeros */
		uint32_t s = va & ~0xfffu, e = (va + msz + 0xfff) & ~0xfffu, lead = va - s;
		if (off < lead) { file_put(f); return -EINVAL; }
		uint32_t fend = (va + fsz + 0xfff) & ~0xfffu;
		if (fsz) {
			r = vm_map_file(s, fend - s, prot, f, off - lead, lead + fsz);
			if (r) { file_put(f); return r; }
		}
		if (e > fend || !fsz) {
			r = vm_map_anon(fsz ? fend : s, e - (fsz ? fend : s), prot);
			if (r) { file_put(f); return r; }
		}
		if (!phdr_va && off == 0) phdr_va = va + phoff;
		if ((prot & PROT_X) && !code_hi) { code_lo = va; code_hi = va + msz; }
		if (va + msz > top) top = va + msz;
	}
	file_put(f);
	prog_code_lo = code_lo; prog_code_hi = code_hi;
	if (want_prof && code_hi) prof_init(code_lo, code_hi);
	user_brk = user_brk_start = (top + 0xfff) & ~0xfffu;
	vfs_set_exe(path);

	/* the stack: the strings, then argc, argv, envp and the auxiliary vector */
	uint32_t sp = 0x38000000u, argc = 0, envc = 0;
	uint32_t av[64], ev[32];
	uint8_t rnd[16];
	for (int i = 0; i < 16; i++) rnd[i] = (uint8_t)(now_us() >> (i % 4 * 8)) ^ (uint8_t)(i * 37);
	sp -= 16; copy_to_user(sp, rnd, 16); uint32_t rnd_va = sp;
	sp -= 8; copy_to_user(sp, "v7l", 4); uint32_t plat_va = sp;
	for (; envp && envp[envc] && envc < 32; envc++) { uint32_t n = strlen(envp[envc]) + 1; sp -= n; copy_to_user(sp, envp[envc], n); ev[envc] = sp; }
	for (; argv && argv[argc] && argc < 64; argc++) { uint32_t n = strlen(argv[argc]) + 1; sp -= n; copy_to_user(sp, argv[argc], n); av[argc] = sp; }
	sp &= ~15u;
	exe_hwcap = cpu_hwcap();
	uint32_t aux[] = { 3, phdr_va, 4, 32, 5, phnum, 6, PAGE_SIZE, 9, entry, 11, 0, 12, 0, 13, 0, 14, 0,
			   16, exe_hwcap, 15, plat_va, 17, 100, 23, 0, 25, rnd_va, 33, VDSO_VA, 0, 0 };
	uint32_t words = 1 + argc + 1 + envc + 1 + sizeof(aux) / 4;
	sp -= words * 4; sp &= ~15u;
	uint32_t p = sp, z = 0;
	copy_to_user(p, &argc, 4); p += 4;
	for (uint32_t i = 0; i < argc; i++, p += 4) copy_to_user(p, &av[i], 4);
	copy_to_user(p, &z, 4); p += 4;
	for (uint32_t i = 0; i < envc; i++, p += 4) copy_to_user(p, &ev[i], 4);
	copy_to_user(p, &z, 4); p += 4;
	copy_to_user(p, aux, sizeof(aux));

	struct thread *t = thread_new();
	if (!t) return -ENOMEM;
	t->uf->pc = entry & ~1u;
	t->uf->cpsr = MODE_USR | (entry & 1 ? 0x20 : 0);
	t->uf->sp_usr = sp;
	extern void sched_enqueue(struct thread *t);
	sched_enqueue(t);
	kprintf("proc: %s: entry %x, brk %x, stack %x, hwcap %x\n", path, entry, user_brk, sp, exe_hwcap);
	return 0;
}

static void dump(struct frame *f, const char *what, uint32_t addr, uint32_t status)
{
	kprintf("nanokern: %s in thread %d at pc %x: address %x, status %x\n", what, current->tid, f->pc, addr, status);
	for (int i = 0; i < 13; i += 4)
		kprintf("  r%d %x  r%d %x  r%d %x  r%d %x\n", i, f->r[i], i + 1, i < 12 ? f->r[i + 1] : 0,
			i + 2, i < 11 ? f->r[i + 2] : 0, i + 3, i < 10 ? f->r[i + 3] : 0);
	kprintf("  sp %x  lr %x  cpsr %x\n", f->sp_usr, f->lr_usr, f->cpsr);
}

/* an instruction the kernel tries that may be undefined here (dev.c's
 * fiq_init reads SCR): stepped over, and probe_failed says so */
volatile uint32_t probe_pc;
volatile int probe_failed;
/* "nanokern stuck-test SECONDS" in run.txt (tests only): the kernel loops
 * with interrupts off at the first system call after SECONDS, for the
 * watchdog (dev.c) to find */
uint32_t stuck_test_s;
uint64_t stuck_test_at;		/* now64's, set when the watchdog is armed (dev.c) */

struct frame *trap(struct frame *f, int kind)
{
	uint32_t far = 0, fsr = 0, t0 = prof_on && from_user(f) ? now_us() : 0;
	extern void tick_fiq_run(void), tick_owed_run(void);
	switch (kind) {
	case 6:				/* the tick, as a FIQ (start.S, dev.c) */
		__asm__ volatile("cpsie f" ::: "memory");	/* the watchdog's again, here too */
		if (prof_on) { prof_sample(f->pc, from_user(f)); if (from_user(f)) prof_sample_lr(f->pc, f->lr_usr); }
		tick_fiq_run();
		kind = 1;
		break;
	case 1:
		if (prof_on) { prof_sample(f->pc, from_user(f)); if (from_user(f)) prof_sample_lr(f->pc, f->lr_usr); }
		irq_handler();
		break;
	case 2:
		if (!from_user(f)) panic("SVC from the kernel at %x", f->pc);
		if (stuck_test_at && now64() >= stuck_test_at) {
			stuck_test_at = 0; stuck_test_s = 0;
			kprintf("nanokern: stuck-test: looping with interrupts off\n");
			for (volatile int spin = 1; spin; )
				;
		}
		current->in_sys = 1;
		current->sys_r0 = f->r[0];
		f->r[0] = (uint32_t)do_syscall(f);
		current->in_sys = 0;
		break;
	case 3:
		__asm__ volatile("mrc p15, 0, %0, c6, c0, 0" : "=r"(far));
		__asm__ volatile("mrc p15, 0, %0, c5, c0, 0" : "=r"(fsr));
		if (!from_user(f)) panic("kernel data abort at %x: address %x, status %x", f->pc, far, fsr);
		if (vm_fault(far, fsr >> 11 & 1, 0)) {
			dump(f, "segmentation fault", far, fsr);
			process_exit(139);
		}
		break;
	case 4:
		__asm__ volatile("mrc p15, 0, %0, c6, c0, 2" : "=r"(far));
		__asm__ volatile("mrc p15, 0, %0, c5, c0, 1" : "=r"(fsr));
		if (!from_user(f)) panic("kernel prefetch abort at %x, status %x", far, fsr);
		if (vm_fault(far, 0, 1)) {
			dump(f, "segmentation fault (code)", far, fsr);
			process_exit(139);
		}
		break;
	default:
		if (!from_user(f) && probe_pc && f->pc == probe_pc) { probe_failed = 1; f->pc += 4; break; }
		if (!from_user(f)) panic("undefined instruction in the kernel at %x", f->pc);
		dump(f, "undefined instruction", f->pc, 0);
		process_exit(132);
	}
	if (t0) prof_kernel_us[kind] += now_us() - t0;
	if (from_user(f)) {
		tick_owed_run();
		if (need_resched) schedule();
		signal_deliver(f);
	}
	return f;
}
