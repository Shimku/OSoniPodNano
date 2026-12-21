/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * nanokern: threads. One process (QEMU), its threads as Linux's clone()
 * makes them, each with a 16 KB kernel stack. The kernel itself runs with
 * interrupts off and is never preempted; a thread in user mode is, by the
 * 1 kHz tick when its 10 ms are up or when a sleeping thread wakes. The run
 * queue is first in, first out. Futexes (musl's and QEMU's locks), the
 * clock, and the end of a thread and of the process.
 */
#include "hw.h"
#include "lib.h"
#include "mmu.h"
#include "proc.h"
#include "ckpt.h"

struct thread *current;
static struct thread idle;
static struct thread *all, *rq_head, *rq_tail;
static int next_tid = 1;
int need_resched;
static uint32_t slice_start;
#define SLICE_TICKS 10

/* the µs counter, 64 bits */
static uint64_t raw64(void)
{
	static uint32_t last, hi;
	uint32_t lo = now_us();
	if (lo < last) hi++;
	last = lo;
	return (uint64_t)hi << 32 | lo;
}

/* the program's clock: the counter, moved on a resume so that it goes on
 * from the time it was saved at (ckpt.c) */
static int64_t time_shift;
uint64_t now64(void) { return raw64() + (uint64_t)time_shift; }

void sched_resume_clock(uint64_t saved)
{
	extern void rtc_shift(int64_t d);
	time_shift = (int64_t)(saved - raw64());
	rtc_shift(time_shift);		/* the real time stays the real time */
	idle.ran_at = current->ran_at = now64();
}

static void rq_push(struct thread *t)
{
	if (t->on_rq || t == &idle) return;
	t->rq_next = NULL;
	if (rq_tail) rq_tail->rq_next = t; else rq_head = t;
	rq_tail = t;
	t->on_rq = 1;
}

static struct thread *rq_pop(void)
{
	struct thread *t = rq_head;
	if (!t) return NULL;
	rq_head = t->rq_next;
	if (!rq_head) rq_tail = NULL;
	t->on_rq = 0;
	return t;
}

void sched_enqueue(struct thread *t) { rq_push(t); }

/*
 * The VFP registers are each thread's own: QEMU's threads keep doubles and
 * 64-bit copies in them, so a thread switched out in the middle of that
 * must find them as it left them. The kernel itself never uses them
 * (-mfloat-abi=soft), so the CPU holds the running thread's until the next
 * switch. d16-d31 too only if programs are told the CPU has them (hwcap.h):
 * with NEON off (the iPod's Cortex-A5 r0p0: hwcap.h) they are told 16, use
 * d0-d15 only, and those are all a switch moves.
 */
static struct thread *vfp_owner;	/* whose registers the CPU holds */
static int vfp_d32;			/* programs are told of d16-d31 */

void vfp_save(struct thread *t)
{
	uint32_t s;
	__asm__ volatile(".fpu vfpv3-d16\n\tvstmia %1, {d0-d15}\n\tvmrs %0, fpscr" : "=r"(s) : "r"(t->vfp) : "memory");
	if (vfp_d32) __asm__ volatile(".fpu vfpv3\n\tvstmia %0, {d16-d31}" :: "r"(t->vfp + 16) : "memory");
	t->fpscr = s;
}

void vfp_load(const struct thread *t)
{
	__asm__ volatile(".fpu vfpv3-d16\n\tvldmia %0, {d0-d15}\n\tvmsr fpscr, %1" :: "r"(t->vfp), "r"(t->fpscr) : "memory");
	if (vfp_d32) __asm__ volatile(".fpu vfpv3\n\tvldmia %0, {d16-d31}" :: "r"(t->vfp + 16) : "memory");
}

/* t's registers into t->vfp, from the CPU if they are there */
void vfp_sync(struct thread *t)
{
	if (t == vfp_owner) vfp_save(t);
}

void sched_init(void)
{
	extern uint32_t cpu_hwcap(void);
	vfp_d32 = (cpu_hwcap() & (1u << 19)) != 0;		/* HWC_D32 (hwcap.h): told, not had */
	idle.tid = 0;
	idle.state = T_RUN;
	idle.ran_at = now64();
	current = &idle;
}

struct thread *thread_new(void)
{
	struct thread *t = kzalloc(sizeof(*t));
	if (!t) return NULL;
	t->kstack = kmalloc(KSTACK);
	if (!t->kstack) { kfree(t); return NULL; }
	t->uf = (struct frame *)(t->kstack + KSTACK - sizeof(struct frame));
	memset(t->uf, 0, sizeof(*t->uf));
	t->tid = next_tid++;
	t->state = T_RUN;
	t->ctx[8] = (uint32_t)t->uf;		/* sp */
	t->ctx[9] = (uint32_t)thread_start;	/* lr */
	t->next = all;
	all = t;
	return t;
}

struct thread *thread_by_tid(int tid)
{
	for (struct thread *t = all; t; t = t->next)
		if (t->tid == tid && t->state != T_DEAD) return t;
	return NULL;
}

static void reap(void)
{
	for (struct thread **pp = &all; *pp; ) {
		struct thread *t = *pp;
		if (t->state == T_DEAD && t != current) {
			*pp = t->next;
			if (t == vfp_owner) vfp_owner = NULL;
			kfree(t->kstack);
			kfree(t);
		} else {
			pp = &t->next;
		}
	}
}

void schedule(void)
{
	struct thread *prev = current, *next;
	need_resched = 0;
	if (prev != &idle && prev->state == T_RUN) rq_push(prev);
	next = rq_pop();
	if (!next) next = &idle;
	if (next == prev) { slice_start = jiffies; return; }
	uint64_t now = now64();
	prev->cpu_us += now - prev->ran_at;
	next->ran_at = now;
	current = next;
	slice_start = jiffies;
	/* the idle thread has no VFP state: the CPU keeps the last thread's */
	if (next != &idle && next != vfp_owner) {
		if (vfp_owner) vfp_save(vfp_owner);
		vfp_load(next);
		vfp_owner = next;
	}
	__asm__ volatile("mcr p15, 0, %0, c13, c0, 3" :: "r"(next->tls));	/* TPIDRURO */
	switch_to(prev->ctx, next->ctx);
	reap();
}

void idle_loop(void)
{
	extern void tick_owed_run(void);
	for (;;) {
		tick_owed_run();	/* a tick the kernel was too busy for (dev.c) */
		if (rq_head) schedule();
		else idle_wait();
	}
}

/* sleep until woken, the deadline (µs, now64's clock; 0 = none) or, if
 * interruptible, a signal; returns the WAKE_ reason */
int sleep_on(void *wchan, uint64_t deadline, int interruptible)
{
	struct thread *t = current;
	if (interruptible && signal_pending(t)) return WAKE_SIGNAL;
	if (deadline && deadline <= now64()) return WAKE_TIMEOUT;
	t->wchan = wchan;
	t->wake_at = deadline;
	t->intr = interruptible;
	t->wake_reason = WAKE_NONE;
	t->state = T_SLEEP;
	schedule();
	return t->wake_reason;
}

void wake_thread(struct thread *t, int reason)
{
	if (t->state != T_SLEEP) return;
	t->state = T_RUN;
	t->wake_reason = reason;
	t->wchan = NULL;
	t->wake_at = 0;
	rq_push(t);
	need_resched = 1;
}

int wake_up(void *wchan, int n)
{
	int k = 0;
	for (struct thread *t = all; t && k < n; t = t->next)
		if (t->state == T_SLEEP && t->wchan == wchan) { wake_thread(t, WAKE_EVENT); k++; }
	return k;
}

void lcd_tick(void);

/* each thread for the kernel's figures (input.c, both Volume buttons):
 * on the CPU, waiting to run, or asleep (in which system call), and where
 * its program was (QEMU's code: named on the computer) */
int sched_threads_text(char lines[][56], int max)
{
	int n = 0;
	for (struct thread *t = all; t && n < max; t = t->next) {
		if (t->state == T_DEAD) continue;
		const char *st = t == current ? "on CPU" : t->state == T_RUN ? "ready" : "asleep";
		int k = ksnprintf(lines[n], 56, "t%d %s pc %x lr %x", t->tid, st, t->uf->pc, t->uf->lr_usr);
		if (t->in_sys) ksnprintf(lines[n] + k, 56 - k, " sys %u", t->uf->r[7]);
		n++;
	}
	return n;
}

/* every 10 s in the log: each thread's share of the CPU, the idle time,
 * pages brought in (from files, zeroed), flash reads, free memory; the
 * same, short, for the program in stats_last (/proc/nanokern/stats) */
char stats_last[160] = "no figures yet (the first come 10 s after the start)";

/* the CPU's idle time so far, µs, and the time (/proc/nanokern/idle: the
 * Mac's warm-up waits for the Mac to be done by it) */
void sched_idle_text(char *b, int n)
{
	uint64_t now = now64();
	uint64_t idle_us = idle.cpu_us + (current == &idle ? now - idle.ran_at : 0);
	ksnprintf(b, n, "%u %u\n", (uint32_t)(idle_us / 1000), (uint32_t)(now / 1000));
}

static void stats(void)
{
	extern uint32_t vm_faults_file, vm_faults_zero, vm_faults_swap, vm_soft_faults, nand_reads;
	extern uint32_t zpool_pages, zpool_bytes, swap_evicted_clean, swap_evicted_dirty;
	static uint64_t last_t, last_idle, last_cpu[16], last_cpu_prev[16];
	static uint32_t last_ff, last_fz, last_fs, last_sf, last_nr, last_ec, last_ed;
	uint64_t now = now64(), span = now - last_t;
	if (!span) return;
	uint64_t idle_us = idle.cpu_us + (current == &idle ? now - idle.ran_at : 0);
	char b[200];
	int k = ksnprintf(b, sizeof(b), "stats %us (%u ticks): idle %u%%,", (uint32_t)(now / 1000000u), jiffies, (uint32_t)((idle_us - last_idle) * 100 / span));
	for (struct thread *t = all; t; t = t->next) {
		if (t->state == T_DEAD || t->tid >= 16) continue;
		uint64_t c = t->cpu_us + (t == current ? now - t->ran_at : 0);
		uint32_t pct = (uint32_t)((c - last_cpu[t->tid]) * 100 / span);
		if (pct && k < 150) k += ksnprintf(b + k, sizeof(b) - k, " t%d %u%%", t->tid, pct);
		last_cpu[t->tid] = c;
	}
	size_t hb, hf = kheap_free(&hb);
	extern uint32_t ram_file_pages;
	kprintf("%s; in: %u file %u zero %u unz %u soft; out: %u dropped %u comp; flash %u; free %u KB, pool %u KB in %u KB, tmp %u KB, heap %u KB free (%u)\n",
		b, vm_faults_file - last_ff, vm_faults_zero - last_fz, vm_faults_swap - last_fs, vm_soft_faults - last_sf,
		swap_evicted_clean - last_ec, swap_evicted_dirty - last_ed, nand_reads - last_nr,
		pages_free_count() * 4, zpool_bytes / 1024, zpool_pages * 4, ram_file_pages * 4, (uint32_t)(hf / 1024), (uint32_t)(hb / 1024));
	{
		uint32_t idle_pct = (uint32_t)((idle_us - last_idle) * 100 / span);
		int s = ksnprintf(stats_last, sizeof(stats_last), "iPod CPU %u%% busy:", 100 - (idle_pct > 100 ? 100 : idle_pct));
		for (struct thread *t = all; t && s < 90; t = t->next) {
			if (t->state == T_DEAD || t->tid >= 16) continue;
			uint32_t pct = (uint32_t)((last_cpu[t->tid] - (t->tid < 16 ? last_cpu_prev[t->tid] : 0)) * 100 / span);
			if (pct) s += ksnprintf(stats_last + s, sizeof(stats_last) - s, " t%d %u%%", t->tid, pct);
		}
		ksnprintf(stats_last + s, sizeof(stats_last) - s, "; pages in %u, flash %u, free %u KB (last 10 s)",
			(vm_faults_file - last_ff) + (vm_faults_zero - last_fz) + (vm_faults_swap - last_fs),
			nand_reads - last_nr, pages_free_count() * 4);
		for (int i = 0; i < 16; i++) last_cpu_prev[i] = last_cpu[i];
	}
	extern void prof_window(void);
	prof_window();			/* the profiler's last 10 s too (/proc/nanokern/prof) */
	last_t = now; last_idle = idle_us;
	last_ff = vm_faults_file; last_fz = vm_faults_zero; last_fs = vm_faults_swap; last_sf = vm_soft_faults;
	last_nr = nand_reads; last_ec = swap_evicted_clean; last_ed = swap_evicted_dirty;
}

/* from the timer interrupt */
void timer_tick(void)
{
	uint64_t raw = raw64(), now = raw + (uint64_t)time_shift;
	extern void vdso_tick(uint64_t now, uint32_t counter);
	vdso_tick(now, (uint32_t)raw);
	for (struct thread *t = all; t; t = t->next)
		if (t->state == T_SLEEP && t->wake_at && t->wake_at <= now)
			wake_thread(t, WAKE_TIMEOUT);
	if (current != &idle && jiffies - slice_start >= SLICE_TICKS)
		need_resched = 1;
	lcd_tick();
	extern void input_tick(void);
	input_tick();
	static uint64_t next_stats = 10000000;
	if (now >= next_stats) { next_stats = now + 10000000; stats(); }
	static uint64_t next_prof = 60000000;
	if (now >= next_prof) { next_prof = now + 60000000; extern void prof_dump(void); prof_dump(); extern void vm_census(void); vm_census(); }
}

/* ---- clone, exit ---- */
#define CLONE_VM		0x00000100
#define CLONE_THREAD		0x00010000
#define CLONE_SETTLS		0x00080000
#define CLONE_PARENT_SETTID	0x00100000
#define CLONE_CHILD_CLEARTID	0x00200000
#define CLONE_CHILD_SETTID	0x01000000

long sys_clone(struct frame *f)
{
	uint32_t flags = f->r[0], stack = f->r[1], ptid = f->r[2], tls = f->r[3], ctid = f->r[4];
	if ((flags & (CLONE_VM | CLONE_THREAD)) != (CLONE_VM | CLONE_THREAD)) {
		kprintf("clone: %x: only threads here\n", flags);
		return -ENOSYS;
	}
	struct thread *t = thread_new();
	if (!t) return -ENOMEM;
	*t->uf = *f;
	t->uf->r[0] = 0;
	if (stack) t->uf->sp_usr = stack;
	t->tls = (flags & CLONE_SETTLS) ? tls : current->tls;
	t->sigmask = current->sigmask;
	vfp_sync(current);			/* the new thread starts with its parent's VFP registers */
	memcpy(t->vfp, current->vfp, sizeof(t->vfp));
	t->fpscr = current->fpscr;
	if (flags & CLONE_PARENT_SETTID) put_user32(ptid, t->tid);
	if (flags & CLONE_CHILD_SETTID) put_user32(ctid, t->tid);
	if (flags & CLONE_CHILD_CLEARTID) t->clear_tid = ctid;
	rq_push(t);
	return t->tid;
}

long sys_exit_thread(int code)
{
	struct thread *t = current;
	if (t->clear_tid) {
		put_user32(t->clear_tid, 0);
		wake_up((void *)t->clear_tid, 1);
	}
	t->state = T_DEAD;
	int left = 0;
	for (struct thread *o = all; o; o = o->next) if (o->state != T_DEAD) left++;
	if (!left) process_exit(code);
	schedule();
	panic("a dead thread ran");
}

/* ---- futexes ---- */
int get_timespec(uint32_t uptr, int t64, uint64_t *us)
{
	int64_t sec, nsec;
	if (t64) {
		uint32_t v[4];
		if (copy_from_user(v, uptr, 16)) return -EFAULT;
		sec = (int64_t)((uint64_t)v[1] << 32 | v[0]);
		nsec = (int32_t)v[2];
	} else {
		uint32_t v[2];
		if (copy_from_user(v, uptr, 8)) return -EFAULT;
		sec = (int32_t)v[0];
		nsec = (int32_t)v[1];
	}
	if (sec < 0 || nsec < 0 || nsec >= 1000000000) return -EINVAL;
	*us = (uint64_t)sec * 1000000u + (uint64_t)nsec / 1000u;
	return 0;
}

#define FUTEX_WAIT		0
#define FUTEX_WAKE		1
#define FUTEX_REQUEUE		3
#define FUTEX_CMP_REQUEUE	4
#define FUTEX_WAIT_BITSET	9
#define FUTEX_WAKE_BITSET	10
#define FUTEX_CLOCK_REALTIME	256

long sys_futex(uint32_t uaddr, int op, uint32_t val, uint32_t ts, uint32_t uaddr2, uint32_t val3, int t64)
{
	int cmd = op & 127;
	uint32_t cur;
	switch (cmd) {
	case FUTEX_WAIT:
	case FUTEX_WAIT_BITSET: {
		uint64_t deadline = 0, t;
		if (get_user32(uaddr, &cur)) return -EFAULT;
		if (cur != val) return -EAGAIN;
		if (ts) {
			int r = get_timespec(ts, t64, &t);
			if (r) return r;
			if (cmd == FUTEX_WAIT) deadline = now64() + t;
			else if (op & FUTEX_CLOCK_REALTIME) deadline = t > realtime_offset_us() ? t - realtime_offset_us() : 1;
			else deadline = t ? t : 1;
		}
		int w = sleep_on((void *)uaddr, deadline, 1);
		if (w == WAKE_TIMEOUT) return -ETIMEDOUT;
		if (w == WAKE_SIGNAL) return -EINTR;
		return 0;
	}
	case FUTEX_WAKE:
	case FUTEX_WAKE_BITSET:
		return wake_up((void *)uaddr, (int)val);
	case FUTEX_REQUEUE:
	case FUTEX_CMP_REQUEUE: {
		if (cmd == FUTEX_CMP_REQUEUE) {
			if (get_user32(uaddr, &cur)) return -EFAULT;
			if (cur != val3) return -EAGAIN;
		}
		int n = wake_up((void *)uaddr, (int)val), moved = 0;
		for (struct thread *t = all; t && moved < (int)ts; t = t->next)
			if (t->state == T_SLEEP && t->wchan == (void *)uaddr) { t->wchan = (void *)uaddr2; moved++; }
		return n + (cmd == FUTEX_CMP_REQUEUE ? moved : 0);
	}
	default:
		kprintf("futex: op %d not there yet\n", op);
		return -ENOSYS;
	}
}

/* the end of the program */
void process_exit(int code)
{
	kprintf("nanokern: the program ended (%d)\n", code);
	uint64_t now = now64();
	current->cpu_us += now - current->ran_at;
	for (struct thread *t = all; t; t = t->next)
		kprintf("nanokern:   thread %d: %u ms on the CPU\n", t->tid, (uint32_t)(t->cpu_us / 1000));
	panic("the program ended (%d)", code);
}

/* ---- saved and resumed (ckpt.c) ---- */
#define CK_THREAD_WORDS (sizeof(struct frame) / 4)

/* every thread as it goes back to user mode: one asleep in (or woken
 * inside) a system call makes it again, the asking one gets ret */
void sched_ck_save(struct cbuf *b, struct thread *asker, uint32_t ret)
{
	uint32_t n = 0;
	for (struct thread *t = all; t; t = t->next) if (t->state != T_DEAD) n++;
	cb_u32(b, n);
	cb_u32(b, (uint32_t)next_tid);
	for (struct thread *t = all; t; t = t->next) {
		if (t->state == T_DEAD) continue;
		struct frame f = *t->uf;
		uint64_t mask = t->sigmask;
		if (t == asker) {
			f.r[0] = ret;
		} else if (t->in_sys) {
			f.r[0] = t->sys_r0;
			f.pc -= (f.cpsr & 0x20) ? 2 : 4;	/* the svc again (Thumb: 2 bytes) */
			if (t->restore_mask) mask = t->saved_mask;	/* ppoll, sigsuspend: their mask again too */
		}
		if (t == asker && t->restore_mask) mask = t->saved_mask;
		vfp_sync(t);
		cb_u32(b, (uint32_t)t->tid);
		cb_put(b, &f, sizeof(f));
		cb_u32(b, t->tls); cb_u32(b, t->clear_tid);
		cb_u64(b, mask); cb_u64(b, t->sigpending);
		cb_u32(b, t->ss_sp); cb_u32(b, t->ss_size); cb_u32(b, t->ss_flags);
		cb_put(b, t->vfp, sizeof(t->vfp));
		cb_u32(b, t->fpscr);
	}
}

int sched_ck_load(struct crd *r)
{
	uint32_t n = cr_u32(r);
	int nt = (int)cr_u32(r);
	if (r->err || n > 64) return -1;
	for (uint32_t i = 0; i < n; i++) {
		struct thread *t = thread_new();
		if (!t) return -1;
		t->tid = (int)cr_u32(r);
		cr_get(r, t->uf, sizeof(*t->uf));
		t->uf->cpsr = (t->uf->cpsr & 0xfe0ffc20u) | MODE_USR;	/* user mode, interrupts on */
		t->tls = cr_u32(r); t->clear_tid = cr_u32(r);
		t->sigmask = cr_u64(r); t->sigpending = cr_u64(r);
		t->ss_sp = cr_u32(r); t->ss_size = cr_u32(r); t->ss_flags = cr_u32(r);
		cr_get(r, t->vfp, sizeof(t->vfp));
		t->fpscr = cr_u32(r);
		t->ran_at = now64();
		rq_push(t);
	}
	next_tid = nt;
	return r->err ? -1 : 0;
}
