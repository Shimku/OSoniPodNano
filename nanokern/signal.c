/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * nanokern: signals, as much as QEMU uses: its coroutines start on an
 * alternate signal stack (coroutine-sigaltstack.c: sigaltstack, SIGUSR2 to
 * itself, sigsuspend), and musl's threads send them. Delivered when a thread
 * goes back to user mode, on a frame laid out as Linux's (struct
 * rt_sigframe: siginfo, then the ucontext), left with rt_sigreturn.
 */
#include "hw.h"
#include "lib.h"
#include "mmu.h"
#include "proc.h"

#define NSIG 65
#define SIGKILL 9
#define SIGSEGV 11
#define SIGSTOP 19
#define SA_SIGINFO	0x00000004
#define SA_ONSTACK	0x08000000
#define SA_RESTART	0x10000000
#define SA_NODEFER	0x40000000
#define SA_RESETHAND	0x80000000
#define SA_RESTORER	0x04000000
#define SS_ONSTACK 1
#define SS_DISABLE 2
#define SIG_DFL 0
#define SIG_IGN 1

struct ksigaction { uint32_t handler, flags, restorer; uint64_t mask; };
static struct ksigaction act[NSIG];
static const uint64_t unblockable = (1ull << (SIGKILL - 1)) | (1ull << (SIGSTOP - 1));

static uint64_t bit(int sig) { return 1ull << (sig - 1); }

int signal_pending(struct thread *t) { return (t->sigpending & ~t->sigmask) != 0; }

long sys_rt_sigaction(int sig, uint32_t a, uint32_t oa)
{
	if (sig < 1 || sig >= NSIG || sig == SIGKILL || sig == SIGSTOP) return -EINVAL;
	uint32_t k[5];
	if (oa) {
		k[0] = act[sig].handler; k[1] = act[sig].flags; k[2] = act[sig].restorer;
		k[3] = (uint32_t)act[sig].mask; k[4] = (uint32_t)(act[sig].mask >> 32);
		if (copy_to_user(oa, k, 20)) return -EFAULT;
	}
	if (a) {
		if (copy_from_user(k, a, 20)) return -EFAULT;
		act[sig].handler = k[0]; act[sig].flags = k[1]; act[sig].restorer = k[2];
		act[sig].mask = ((uint64_t)k[4] << 32 | k[3]) & ~unblockable;
	}
	return 0;
}

long sys_rt_sigprocmask(int how, uint32_t set, uint32_t oset)
{
	struct thread *t = current;
	uint32_t k[2];
	if (oset) {
		k[0] = (uint32_t)t->sigmask; k[1] = (uint32_t)(t->sigmask >> 32);
		if (copy_to_user(oset, k, 8)) return -EFAULT;
	}
	if (set) {
		if (copy_from_user(k, set, 8)) return -EFAULT;
		uint64_t m = (uint64_t)k[1] << 32 | k[0];
		if (how == 0) t->sigmask |= m;
		else if (how == 1) t->sigmask &= ~m;
		else if (how == 2) t->sigmask = m;
		else return -EINVAL;
		t->sigmask &= ~unblockable;
	}
	return 0;
}

static int on_altstack(struct thread *t, uint32_t sp)
{
	return t->ss_size && sp > t->ss_sp && sp <= t->ss_sp + t->ss_size;
}

long sys_sigaltstack(uint32_t ss, uint32_t oss, uint32_t sp)
{
	struct thread *t = current;
	uint32_t k[3];
	if (oss) {
		k[0] = t->ss_sp; k[2] = t->ss_size;
		k[1] = !t->ss_size ? SS_DISABLE : on_altstack(t, sp) ? SS_ONSTACK : 0;
		if (copy_to_user(oss, k, 12)) return -EFAULT;
	}
	if (ss) {
		if (copy_from_user(k, ss, 12)) return -EFAULT;
		if (on_altstack(t, sp)) return -EPERM;
		if (k[1] & SS_DISABLE) { t->ss_sp = t->ss_size = 0; }
		else { if (k[2] < 2048) return -ENOMEM; t->ss_sp = k[0]; t->ss_size = k[2]; }
	}
	return 0;
}

long sys_rt_sigsuspend(uint32_t mask)
{
	struct thread *t = current;
	uint32_t k[2];
	if (copy_from_user(k, mask, 8)) return -EFAULT;
	t->saved_mask = t->sigmask;
	t->restore_mask = 1;
	t->sigmask = ((uint64_t)k[1] << 32 | k[0]) & ~unblockable;
	while (sleep_on(&t->sigpending, 0, 1) != WAKE_SIGNAL)
		;
	return -EINTR;
}

void send_signal(struct thread *t, int sig)
{
	if (sig < 1 || sig >= NSIG) return;
	t->sigpending |= bit(sig);
	if (t->state == T_SLEEP && t->intr && !(t->sigmask & bit(sig)))
		wake_thread(t, WAKE_SIGNAL);
}

long sys_tkill(int tid, int sig)
{
	struct thread *t = thread_by_tid(tid);
	if (!t) return -ESRCH;
	if (sig) send_signal(t, sig);
	return 0;
}

long sys_kill(int pid, int sig)
{
	if (pid != 1 && pid != 0 && pid != -1) return -ESRCH;
	if (!sig) return 0;
	struct thread *t = current;
	if (t->sigmask & bit(sig)) {
		for (int tid = 1; tid < 4096; tid++) {
			struct thread *o = thread_by_tid(tid);
			if (o && !(o->sigmask & bit(sig))) { t = o; break; }
		}
	}
	send_signal(t, sig);
	return 0;
}

/* the frame: siginfo (128), then the ucontext: flags, link, stack (12),
 * mcontext (21 words), the mask (8, padded to 128), VFP space (512) */
#define F_INFO	0
#define F_UC	128
#define F_STACK	(F_UC + 8)
#define F_MC	(F_UC + 20)
#define F_MASK	(F_UC + 104)
#define F_VFP	(F_UC + 232)		/* uc_regspace: Linux's vfp_sigframe */
#define F_SIZE	(128 + 744 + 16)
#define VFP_MAGIC 0x56465001u
#define VFP_FRAME 0x120u		/* magic, size, 32 D registers, FPSCR, FPEXC and two more */

static void fatal_signal(struct frame *f, int sig)
{
	kprintf("nanokern: signal %d stops the program (thread %d, pc %x, lr %x, sp %x)\n",
		sig, current->tid, f->pc, f->lr_usr, f->sp_usr);
	process_exit(128 + sig);
}

void signal_deliver(struct frame *f)
{
	struct thread *t = current;
	uint64_t ready = t->sigpending & ~t->sigmask;
	if (!ready) {
		if (t->restore_mask) { t->sigmask = t->saved_mask; t->restore_mask = 0; }
		return;
	}
	int sig = __builtin_ctzll(ready) + 1;
	t->sigpending &= ~bit(sig);
	struct ksigaction *a = &act[sig];
	if (a->handler == SIG_IGN) return;
	if (a->handler == SIG_DFL) {
		if (sig == 17 || sig == 18 || sig == 23 || sig == 28) return;	/* CHLD, CONT, URG, WINCH */
		fatal_signal(f, sig);
	}
	uint32_t sp = f->sp_usr;
	if ((a->flags & SA_ONSTACK) && t->ss_size && !on_altstack(t, sp))
		sp = t->ss_sp + t->ss_size;
	sp = (sp - F_SIZE) & ~7u;
	uint8_t fr[F_SIZE];
	memset(fr, 0, sizeof(fr));
	uint32_t *w = (uint32_t *)fr;
	w[0] = (uint32_t)sig;					/* si_signo */
	w[2] = (uint32_t)-6;					/* si_code: SI_TKILL */
	uint32_t *st = (uint32_t *)(fr + F_STACK);
	st[0] = t->ss_sp; st[2] = t->ss_size;
	st[1] = !t->ss_size ? SS_DISABLE : on_altstack(t, f->sp_usr) ? SS_ONSTACK : 0;
	uint32_t *mc = (uint32_t *)(fr + F_MC);
	mc[2] = (uint32_t)t->sigmask;				/* oldmask */
	for (int i = 0; i < 13; i++) mc[3 + i] = f->r[i];
	mc[16] = f->sp_usr; mc[17] = f->lr_usr; mc[18] = f->pc; mc[19] = f->cpsr;
	uint64_t old = t->restore_mask ? t->saved_mask : t->sigmask;
	t->restore_mask = 0;
	uint32_t *m = (uint32_t *)(fr + F_MASK);
	m[0] = (uint32_t)old; m[1] = (uint32_t)(old >> 32);
	/* the interrupted code's VFP registers, back at rt_sigreturn: the
	 * handler may use them (Linux keeps them in the same place) */
	vfp_sync(t);
	uint32_t *v = (uint32_t *)(fr + F_VFP);
	v[0] = VFP_MAGIC; v[1] = VFP_FRAME;
	memcpy(v + 2, t->vfp, sizeof(t->vfp));		/* d0-d31 (d16-d31 0 on a CPU without them) */
	v[2 + 64] = t->fpscr;
	v[2 + 65] = 1u << 30;				/* FPEXC: enabled */
	if (copy_to_user(sp, fr, F_SIZE)) fatal_signal(f, SIGSEGV);
	t->sigmask = old | a->mask | ((a->flags & SA_NODEFER) ? 0 : bit(sig));
	t->sigmask &= ~unblockable;
	f->r[0] = (uint32_t)sig;
	f->r[1] = sp + F_INFO;
	f->r[2] = sp + F_UC;
	f->sp_usr = sp;
	f->lr_usr = a->restorer;
	f->pc = a->handler & ~1u;
	f->cpsr = (f->cpsr & ~0x20u) | ((a->handler & 1) ? 0x20 : 0);
	f->cpsr &= ~(1u << 9 | 0x0600fc00u);		/* little-endian, IT state cleared */
	if (a->flags & SA_RESETHAND) a->handler = SIG_DFL;
}

long sys_rt_sigreturn(struct frame *f)
{
	struct thread *t = current;
	uint8_t fr[F_SIZE];
	uint32_t sp = f->sp_usr;
	if (copy_from_user(fr, sp, F_MASK + 8)) fatal_signal(f, SIGSEGV);
	uint32_t *mc = (uint32_t *)(fr + F_MC), *m = (uint32_t *)(fr + F_MASK), *st = (uint32_t *)(fr + F_STACK);
	for (int i = 0; i < 13; i++) f->r[i] = mc[3 + i];
	f->sp_usr = mc[16]; f->lr_usr = mc[17]; f->pc = mc[18];
	f->cpsr = (mc[19] & 0xfe0ffc20u) | MODE_USR;	/* flags, GE, IT, T; user mode, interrupts on */
	t->sigmask = ((uint64_t)m[1] << 32 | m[0]) & ~unblockable;
	uint32_t v[2 + 64 + 1];
	if (!copy_from_user(v, sp + F_VFP, sizeof(v)) && v[0] == VFP_MAGIC && v[1] == VFP_FRAME) {
		vfp_sync(t);
		memcpy(t->vfp, v + 2, sizeof(t->vfp));
		t->fpscr = v[2 + 64];
		vfp_load(t);				/* t runs on: the CPU holds its registers */
	}
	if (!on_altstack(t, f->sp_usr)) {
		if (st[1] & SS_DISABLE) t->ss_sp = t->ss_size = 0;
		else if (st[2] >= 2048) { t->ss_sp = st[0]; t->ss_size = st[2]; }
	}
	return (long)f->r[0];
}

/* ---- saved and resumed (ckpt.c): the handlers ---- */
#include "ckpt.h"
void signal_ck_save(struct cbuf *b)
{
	cb_u32(b, NSIG);
	for (int i = 0; i < NSIG; i++) {
		cb_u32(b, act[i].handler); cb_u32(b, act[i].flags); cb_u32(b, act[i].restorer); cb_u64(b, act[i].mask);
	}
}

void signal_ck_load(struct crd *r)
{
	if (cr_u32(r) != NSIG) { r->err = 1; return; }
	for (int i = 0; i < NSIG; i++) {
		act[i].handler = cr_u32(r); act[i].flags = cr_u32(r); act[i].restorer = cr_u32(r); act[i].mask = cr_u64(r);
	}
}
