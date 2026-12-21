/* SPDX-License-Identifier: GPL-2.0-or-later */
/*
 * A sampling profiler inside QEMU on the iPod, for finding where its time
 * goes: with NANO_PROF=1 in the environment, SIGPROF comes to each thread
 * every 1 ms of that thread's own CPU time (a timer per thread, started in
 * QEMU's thread trampoline, util/qemu-thread-posix.c, and for the main
 * thread here) and the interrupted program counter is counted,
 * in 32-byte buckets over QEMU's own code, or as "jit" when it is in
 * neither (the code TCG translated from the guest, mostly). Each minute the
 * kernel log gets the share in translated code and the 40 busiest buckets
 * ("nanoprof: 0xADDR N"), which llvm-symbolizer turns into function names
 * against the unstripped binary. Without NANO_PROF nothing here runs.
 * The samples in translated code also go (each second) to the target's
 * nano_gprof_resolve(), for the guest's code that ran ("gprof:" lines, the
 * Mac's kernel and apps, from QEMU-ppc's excp_helper.c), when it has one.
 */
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <ucontext.h>
#include <time.h>
#include <sys/syscall.h>
#include <fcntl.h>
#include <unistd.h>

extern char __ehdr_start[];
extern char etext[];

#define SHIFT 6
#define TOP 150

static unsigned *hist;
static int prof_on;
static uintptr_t lo, hi;
static volatile unsigned total, jit;
/* samples in translated code, for the guest's side (one writer: the thread
 * the signal interrupted, which runs the translated code) */
#define RING 8192
static uintptr_t ring[RING];
static volatile unsigned ring_w;
static unsigned ring_r;
extern void nano_gprof_resolve(const uintptr_t *pcs, int n) __attribute__((weak));
extern void nano_gprof_dump(void (*out)(const char *)) __attribute__((weak));

static void on_prof(int sig, siginfo_t *si, void *ucv)
{
    ucontext_t *uc = ucv;
    uintptr_t pc = uc->uc_mcontext.arm_pc;

    (void)sig;
    (void)si;
    total++;
    if (pc >= lo && pc < hi) {
        hist[(pc - lo) >> SHIFT]++;
    } else {
        jit++;
        ring[ring_w % RING] = pc;
        ring_w++;
    }
}

static void klog(const char *s)
{
    int fd = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);

    if (fd >= 0) {
        if (write(fd, s, strlen(s)) < 0) {
            /* nothing to do */
        }
        close(fd);
    }
}

static void dump(void)
{
    unsigned n = ((hi - lo) >> SHIFT) + 1, best[TOP], at[TOP];
    char b[128];

    memset(best, 0, sizeof(best));
    memset(at, 0, sizeof(at));
    for (unsigned i = 0; i < n; i++) {
        unsigned c = hist[i];
        if (c <= best[TOP - 1]) {
            continue;
        }
        int k = TOP - 1;
        while (k > 0 && best[k - 1] < c) {
            best[k] = best[k - 1];
            at[k] = at[k - 1];
            k--;
        }
        best[k] = c;
        at[k] = i;
    }
    snprintf(b, sizeof(b), "nanoprof: samples %u, in translated code %u (%.1f%%)\n",
             total, jit, total ? 100.0 * jit / total : 0.0);
    klog(b);
    for (int k = 0; k < TOP && best[k]; k++) {
        snprintf(b, sizeof(b), "nanoprof: 0x%08lx %u\n",
                 (unsigned long)(lo + ((uintptr_t)at[k] << SHIFT)), best[k]);
        klog(b);
    }
}

static void klog_line(const char *s)
{
    klog(s);
}

static void *dumper(void *arg)
{
    (void)arg;
    for (int n = 1; ; n++) {
        sleep(1);
        /* nanokern (no per-thread CPU timers): its own profiler's samples
         * in translated code ("nanokern prof" in run.txt) */
        if (nano_gprof_resolve) {
            int fd = open("/proc/nanokern/jitpcs", O_RDONLY | O_CLOEXEC);

            if (fd >= 0) {
                static uint32_t k32[1024];
                static uintptr_t kpc[1024];
                ssize_t got;

                while ((got = read(fd, k32, sizeof(k32))) > 0) {
                    int m = (int)(got / 4);

                    for (int i = 0; i < m; i++) {
                        kpc[i] = k32[i];
                    }
                    nano_gprof_resolve(kpc, m);
                }
                close(fd);
            }
        }
        if (nano_gprof_resolve) {
            unsigned w = ring_w;

            if (w - ring_r > RING) {
                ring_r = w - RING;
            }
            while (ring_r != w) {
                unsigned i = ring_r % RING, k = w - ring_r;

                if (k > RING - i) {
                    k = RING - i;
                }
                nano_gprof_resolve(ring + i, (int)k);
                ring_r += k;
            }
        }
        if (n % 60 == 0) {
            dump();
            if (nano_gprof_dump) {
                nano_gprof_dump(klog_line);
            }
        }
    }
    return NULL;
}

/* a CPU-time timer for the calling thread, its SIGPROF to that thread */
void nano_prof_thread(void)
{
    struct sigevent sev;
    struct itimerspec its;
    timer_t t;

    sigset_t set;

    if (!prof_on) {
        return;
    }
    /* QEMU starts its threads with every signal blocked: this one takes
     * SIGPROF */
    sigemptyset(&set);
    sigaddset(&set, SIGPROF);
    pthread_sigmask(SIG_UNBLOCK, &set, NULL);
    memset(&sev, 0, sizeof(sev));
    sev.sigev_notify = SIGEV_THREAD_ID;
    sev.sigev_signo = SIGPROF;
    sev.sigev_notify_thread_id = syscall(SYS_gettid);
    if (timer_create(CLOCK_THREAD_CPUTIME_ID, &sev, &t) == 0) {
        its.it_interval.tv_sec = 0;
        its.it_interval.tv_nsec = 1000000;
        its.it_value = its.it_interval;
        timer_settime(t, 0, &its, NULL);
    }
}

__attribute__((constructor)) static void nano_prof_init(void)
{
    struct sigaction sa;
    pthread_t t;
    sigset_t set;

    if (!getenv("NANO_PROF")) {
        return;
    }
    lo = (uintptr_t)__ehdr_start;
    hi = (uintptr_t)etext;
    hist = calloc(((hi - lo) >> SHIFT) + 1, sizeof(*hist));
    if (!hist) {
        return;
    }
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = on_prof;
    sa.sa_flags = SA_SIGINFO | SA_RESTART;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGPROF, &sa, NULL);
    /* the dumper thread never takes SIGPROF */
    sigemptyset(&set);
    sigaddset(&set, SIGPROF);
    pthread_sigmask(SIG_BLOCK, &set, NULL);
    pthread_create(&t, NULL, dumper, NULL);
    pthread_sigmask(SIG_UNBLOCK, &set, NULL);
    prof_on = 1;
    nano_prof_thread();     /* the main thread's */
    klog("nanoprof: on\n");
}
