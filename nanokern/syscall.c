/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * nanokern: Linux's system calls (ARM EABI: the number in r7, arguments
 * in r0-r5; a 64-bit argument starts at an even register). Files are
 * vfs.c's; memory, threads, signals and time here. One that is not here is
 * named in the log once and gets -ENOSYS (musl and QEMU then take another
 * way: epoll, io_uring, membarrier, timerfd).
 */
#include "hw.h"
#include "lib.h"
#include "mmu.h"
#include "proc.h"
#include "vfs.h"
#include "sysnr.h"

uint32_t vm_user_pages(void);

static long sys_clock_gettime(uint32_t clk, uint32_t ts, int t64)
{
	uint64_t us = now64();
	if (clk == 0 || clk == 8 || clk == 5) us += realtime_offset_us();	/* REALTIME, REALTIME_ALARM, REALTIME_COARSE */
	if (clk == 2 || clk == 3) us = current->cpu_us + (now64() - current->ran_at);	/* the CPU time (one process) */
	if (t64) {
		uint32_t v[4] = { (uint32_t)(us / 1000000u), (uint32_t)((us / 1000000u) >> 32), (uint32_t)(us % 1000000u) * 1000u, 0 };
		return copy_to_user(ts, v, 16) ? -EFAULT : 0;
	}
	uint32_t v[2] = { (uint32_t)(us / 1000000u), (uint32_t)(us % 1000000u) * 1000u };
	return copy_to_user(ts, v, 8) ? -EFAULT : 0;
}

static long sys_nanosleep(uint32_t clk, int flags, uint32_t req, int t64)
{
	uint64_t us, deadline;
	int r = get_timespec(req, t64, &us);
	if (r) return r;
	if (flags & 1) {					/* TIMER_ABSTIME */
		if (clk == 0) us = us > realtime_offset_us() ? us - realtime_offset_us() : 0;
		deadline = us ? us : 1;
	} else {
		deadline = now64() + us;
	}
	while (now64() < deadline)
		if (sleep_on(&deadline, deadline, 1) == WAKE_SIGNAL) return -EINTR;
	return 0;
}

static long sys_uname(uint32_t u)
{
	char b[390];
	memset(b, 0, sizeof(b));
	memcpy(b, "Linux", 5);
	memcpy(b + 65, "ipod", 4);
	memcpy(b + 130, "6.6.0-nanokern", 14);
	memcpy(b + 195, "#1", 2);
	memcpy(b + 260, "armv7l", 6);
	return copy_to_user(u, b, sizeof(b)) ? -EFAULT : 0;
}

static long sys_sysinfo(uint32_t u)
{
	uint32_t s[16];
	memset(s, 0, sizeof(s));
	s[0] = (uint32_t)(now64() / 1000000u);
	s[4] = 64u << 20;				/* totalram */
	s[5] = pages_free_count() * PAGE_SIZE;		/* freeram */
	s[10] = 1;					/* procs */
	s[13] = 1;					/* mem_unit */
	return copy_to_user(u, s, 64) ? -EFAULT : 0;
}

static long sys_prlimit(uint32_t res, uint32_t newp, uint32_t oldp, int r64)
{
	if (!oldp) return 0;
	uint64_t cur = ~0ull, max = ~0ull;
	if (res == 3) cur = 8u << 20;			/* RLIMIT_STACK */
	if (res == 7) cur = max = 256;			/* RLIMIT_NOFILE */
	if (r64) {
		uint32_t v[4] = { (uint32_t)cur, (uint32_t)(cur >> 32), (uint32_t)max, (uint32_t)(max >> 32) };
		return copy_to_user(oldp, v, 16) ? -EFAULT : 0;
	}
	uint32_t v[2] = { cur > 0xffffffffull ? ~0u : (uint32_t)cur, max > 0xffffffffull ? ~0u : (uint32_t)max };
	return copy_to_user(oldp, v, 8) ? -EFAULT : 0;
}

static long sys_getrandom(uint32_t buf, uint32_t n)
{
	static uint32_t x = 0x2545f491;
	x ^= now_us();
	for (uint32_t i = 0; i < n; i++) {
		x ^= x << 13; x ^= x >> 17; x ^= x << 5;
		uint8_t b = (uint8_t)x;
		if (copy_to_user(buf + i, &b, 1)) return -EFAULT;
	}
	return n;
}

static long sys_cacheflush(uint32_t s, uint32_t e)
{
	for (uint32_t va = s & ~0xfffu; va < e; va += PAGE_SIZE) {
		uint32_t pte = user_pte(va);
		if (!(pte & 2)) continue;
		uint32_t a = va < s ? s : va, b = va + PAGE_SIZE > e ? e : va + PAGE_SIZE;
		icache_sync_range((pte & ~0xfffu) + (a & 0xfff), b - a);
	}
	return 0;
}

long do_syscall(struct frame *f)
{
	uint32_t n = f->r[7], *a = f->r;
	long r = vfs_syscall(n, a);
	if (r != NOT_MINE) return r;
	switch (n) {
	case NR_exit: return sys_exit_thread((int)a[0]);
	case NR_exit_group: process_exit((int)a[0]);
	case NR_clone: return sys_clone(f);
	case NR_brk: return sys_brk(a[0]);
	case NR_mmap2: return sys_mmap2(a[0], a[1], a[2], a[3], a[4], a[5]);
	case NR_munmap: return sys_munmap(a[0], a[1]);
	case NR_mprotect: return sys_mprotect(a[0], a[1], a[2]);
	case NR_madvise: return sys_madvise(a[0], a[1], a[2]);
	case NR_mremap: return sys_mremap(a[0], a[1], a[2], a[3], a[4]);
	case NR_mlock: case NR_munlock: case NR_mlockall: case NR_munlockall: return 0;
	case NR_futex: return sys_futex(a[0], (int)a[1], a[2], a[3], a[4], a[5], 0);
	case NR_futex_time64: return sys_futex(a[0], (int)a[1], a[2], a[3], a[4], a[5], 1);
	case NR_set_tid_address: current->clear_tid = a[0]; return current->tid;
	case NR_gettid: return current->tid;
	case NR_getpid: case NR_getpgrp: case NR_getsid: return 1;
	case NR_getppid: return 0;
	case NR_getuid32: case NR_geteuid32: case NR_getgid32: case NR_getegid32:
	case NR_getuid: case NR_geteuid: case NR_getgid: case NR_getegid: return 0;
	case NR_setsid: case NR_setpgid: case NR_umask: return 0;
	case NR_rt_sigaction: return sys_rt_sigaction((int)a[0], a[1], a[2]);
	case NR_rt_sigprocmask: return sys_rt_sigprocmask((int)a[0], a[1], a[2]);
	case NR_sigaltstack: return sys_sigaltstack(a[0], a[1], f->sp_usr);
	case NR_rt_sigsuspend: return sys_rt_sigsuspend(a[0]);
	case NR_rt_sigreturn: case NR_sigreturn: return sys_rt_sigreturn(f);	/* one frame layout for both */
	case NR_tkill: return sys_tkill((int)a[0], (int)a[1]);
	case NR_tgkill: return sys_tkill((int)a[1], (int)a[2]);
	case NR_kill: return sys_kill((int)a[0], (int)a[1]);
	case NR_sched_yield: need_resched = 1; return 0;
	case NR_sched_getaffinity:
		if (a[1] < 4) return -EINVAL;
		return put_user32(a[2], 1) ? -EFAULT : 4;
	case NR_sched_setaffinity: case NR_setpriority: case NR_sched_setscheduler: case NR_sched_setparam: return 0;
	case NR_sched_getscheduler: case NR_getpriority: return 0;
	case NR_clock_gettime32: return sys_clock_gettime(a[0], a[1], 0);
	case NR_clock_gettime64: return sys_clock_gettime(a[0], a[1], 1);
	case NR_clock_getres_time32: case NR_clock_getres_time64:
		if (a[1]) {
			uint32_t v[4] = { 0, 0, 1000, 0 };
			return copy_to_user(a[1], v, n == NR_clock_getres_time32 ? 8 : 16) ? -EFAULT : 0;
		}
		return 0;
	case NR_gettimeofday_time32: {
		uint64_t us = now64() + realtime_offset_us();
		uint32_t v[2] = { (uint32_t)(us / 1000000u), (uint32_t)(us % 1000000u) };
		return a[0] && copy_to_user(a[0], v, 8) ? -EFAULT : 0;
	}
	case NR_nanosleep: return sys_nanosleep(1, 0, a[0], 0);
	case NR_clock_nanosleep_time32: return sys_nanosleep(a[0], (int)a[1], a[2], 0);
	case NR_clock_nanosleep_time64: return sys_nanosleep(a[0], (int)a[1], a[2], 1);
	case NR_uname: return sys_uname(a[0]);
	case NR_sysinfo: return sys_sysinfo(a[0]);
	case NR_prlimit64: return sys_prlimit(a[1], a[2], a[3], 1);
	case NR_ugetrlimit: return sys_prlimit(a[0], 0, a[1], 0);
	case NR_setrlimit: return 0;
	case NR_getrandom: return sys_getrandom(a[0], a[1]);
	case NR_prctl: return a[0] == 15 || a[0] == 16 ? 0 : -EINVAL;	/* PR_SET_NAME, PR_GET_NAME */
	case NR_getrusage: {
		uint32_t v[18];
		memset(v, 0, sizeof(v));
		uint64_t cu = current->cpu_us + (now64() - current->ran_at);
		v[0] = (uint32_t)(cu / 1000000u); v[1] = (uint32_t)(cu % 1000000u);
		return copy_to_user(a[1], v, sizeof(v)) ? -EFAULT : 0;
	}
	case NR_ARM_set_tls:
		current->tls = a[0];
		__asm__ volatile("mcr p15, 0, %0, c13, c0, 3" :: "r"(a[0]));	/* TPIDRURO */
		return 0;
	case NR_ARM_cacheflush: return sys_cacheflush(a[0], a[1]);
	default: {
		static uint32_t seen[64]; static int nseen;
		int k; for (k = 0; k < nseen && seen[k] != n; k++) ;
		if (k == nseen && nseen < 64) { seen[nseen++] = n; kprintf("syscall %u: not here (%x %x %x)\n", n, a[0], a[1], a[2]); }
		return -ENOSYS;
	}
	}
}
