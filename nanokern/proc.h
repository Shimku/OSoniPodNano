/* SPDX-License-Identifier: GPL-2.0-only */
/* nanokern: the program, its threads, their traps and signals */
#ifndef PROC_H
#define PROC_H
#include <stdint.h>
struct frame {			/* start.S's TRAP */
	uint32_t r[13];
	uint32_t sp_usr, lr_usr, lr_svc;
	uint32_t pc, cpsr;
};
#define MODE_USR 0x10
static inline int from_user(const struct frame *f) { return (f->cpsr & 0x1f) == MODE_USR; }

enum { T_RUN, T_SLEEP, T_DEAD };
enum { WAKE_NONE, WAKE_TIMEOUT, WAKE_EVENT, WAKE_SIGNAL };
#define KSTACK 16384
struct thread {
	uint32_t ctx[10];		/* r4-r11, sp, lr: switch_to's (first) */
	int tid, state;
	uint8_t *kstack;
	struct frame *uf;		/* its user frame, at the top of kstack */
	uint32_t tls, clear_tid;
	void *wchan;			/* what it sleeps on */
	uint64_t wake_at;		/* µs, 0 = no timeout */
	int wake_reason, intr;
	uint64_t sigmask, sigpending, saved_mask;
	int restore_mask;		/* sigsuspend/ppoll: saved_mask after the handler */
	uint32_t ss_sp, ss_size, ss_flags;
	struct thread *next, *rq_next;
	int on_rq;
	uint64_t cpu_us, ran_at;	/* time on the CPU */
	uint64_t vfp[32];		/* d0-d31 (d16-d31 where the CPU has them) and FPSCR while it is not on the CPU */
	uint32_t fpscr;
	int in_sys;			/* inside a system call (ckpt.c restarts it) */
	uint32_t sys_r0;		/* its first argument, as it came */
};
extern struct thread *current;
extern int need_resched;
extern uint32_t exe_hwcap;

struct frame *trap(struct frame *f, int kind);
void frame_enter(struct frame *f) __attribute__((noreturn));
void switch_to(uint32_t *prev, uint32_t *next);
void thread_start(void);
void idle_wait(void);
void vfp_save(struct thread *t);
void vfp_load(const struct thread *t);
void vfp_sync(struct thread *t);

/* sched.c */
uint64_t now64(void);
void sched_init(void);
struct thread *thread_new(void);
void schedule(void);
void idle_loop(void) __attribute__((noreturn));
int sleep_on(void *wchan, uint64_t deadline, int interruptible);
int wake_up(void *wchan, int n);
void wake_thread(struct thread *t, int reason);
void timer_tick(void);
struct thread *thread_by_tid(int tid);
void process_exit(int code) __attribute__((noreturn));
long sys_clone(struct frame *f);
long sys_exit_thread(int code);
long sys_futex(uint32_t uaddr, int op, uint32_t val, uint32_t ts, uint32_t uaddr2, uint32_t val3, int t64);
int get_timespec(uint32_t uptr, int t64, uint64_t *us);
uint64_t realtime_offset_us(void);

/* signal.c */
long sys_rt_sigaction(int sig, uint32_t act, uint32_t oact);
long sys_rt_sigprocmask(int how, uint32_t set, uint32_t oset);
long sys_sigaltstack(uint32_t ss, uint32_t oss, uint32_t sp);
long sys_rt_sigsuspend(uint32_t mask);
long sys_rt_sigreturn(struct frame *f);
long sys_tkill(int tid, int sig);
long sys_kill(int pid, int sig);
void send_signal(struct thread *t, int sig);
int signal_pending(struct thread *t);
void signal_deliver(struct frame *f);

/* proc.c */
int exec_program(const char *path, const char *const *argv, const char *const *envp);
long do_syscall(struct frame *f);

/* vm.c */
int vm_fault(uint32_t addr, int write, int exec);
void vm_init(void);
extern uint32_t user_brk, user_brk_start, mmap_top;
struct file;
int vm_map_file(uint32_t va, uint32_t len, int prot, struct file *f, uint64_t off, uint32_t file_bytes);
int vm_map_anon(uint32_t va, uint32_t len, int prot);
long sys_brk(uint32_t);
long sys_mmap2(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
long sys_munmap(uint32_t, uint32_t);
long sys_mprotect(uint32_t, uint32_t, uint32_t);
long sys_madvise(uint32_t, uint32_t, uint32_t);
long sys_mremap(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
int user_ptr(uint32_t va, int write, void **k);
void vm_pin(void *k, int on);
int copy_from_user(void *dst, uint32_t src, uint32_t n);
int copy_to_user(uint32_t dst, const void *src, uint32_t n);
int put_user32(uint32_t dst, uint32_t v);
int get_user32(uint32_t src, uint32_t *v);
int strncpy_from_user(char *dst, uint32_t src, uint32_t n);
#endif
