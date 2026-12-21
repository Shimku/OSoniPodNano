/* nanokern's second program: what QEMU leans on. Threads with futex
 * locks and condition variables, a coroutine started the way QEMU's
 * coroutine-sigaltstack.c does (SIGUSR2 on an alternate stack, sigsuspend,
 * then siglongjmp into it), a pipe and an eventfd through ppoll, a file
 * read, written and mapped, the clock. */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <signal.h>
#include <setjmp.h>
#include <unistd.h>
#include <fcntl.h>
#include <poll.h>
#include <time.h>
#include <sys/mman.h>
#include <sys/eventfd.h>
#include <sys/stat.h>

static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static long counter;
static int turn;

static void *worker(void *arg)
{
	long id = (long)arg;
	for (int i = 0; i < 20000; i++) {
		pthread_mutex_lock(&mu);
		counter++;
		pthread_mutex_unlock(&mu);
	}
	pthread_mutex_lock(&mu);
	while (turn != id) pthread_cond_wait(&cv, &mu);
	turn++;
	pthread_cond_broadcast(&cv);
	pthread_mutex_unlock(&mu);
	return (void *)(id * 10);
}

/* the coroutine trick */
static sigjmp_buf co_env, main_env;
static volatile int tr_called;
static int co_runs;
static void co_body(void)
{
	for (;;) {
		co_runs++;
		if (!sigsetjmp(co_env, 0)) siglongjmp(main_env, 1);
	}
}
static void trampoline(int sig)
{
	if (!sigsetjmp(co_env, 0)) { tr_called = 1; return; }
	co_body();
}
static void coroutine_test(void)
{
	size_t sz = 64 * 1024;
	void *stack = mmap(NULL, sz, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	sigset_t all, old, wait;
	sigfillset(&all);
	pthread_sigmask(SIG_SETMASK, &all, &old);
	struct sigaction sa = { 0 }, osa;
	sa.sa_handler = trampoline;
	sigfillset(&sa.sa_mask);
	sa.sa_flags = SA_ONSTACK;
	sigaction(SIGUSR2, &sa, &osa);
	stack_t ss = { .ss_sp = stack, .ss_size = sz, .ss_flags = 0 }, oss;
	sigaltstack(&ss, &oss);
	tr_called = 0;
	pthread_kill(pthread_self(), SIGUSR2);
	sigfillset(&wait);
	sigdelset(&wait, SIGUSR2);
	while (!tr_called) sigsuspend(&wait);
	sigaltstack(NULL, &ss);
	ss.ss_flags = SS_DISABLE;
	sigaltstack(&ss, NULL);
	sigaction(SIGUSR2, &osa, NULL);
	pthread_sigmask(SIG_SETMASK, &old, NULL);
	for (int i = 0; i < 3; i++)
		if (!sigsetjmp(main_env, 0)) siglongjmp(co_env, 1);
	printf("threads: coroutine ran %d times on its own stack\n", co_runs);
}

static int efd;
static void *poker(void *arg)
{
	struct timespec ts = { 0, 30 * 1000 * 1000 };
	nanosleep(&ts, NULL);
	uint64_t one = 1;
	write(efd, &one, 8);
	return NULL;
}

int main(void)
{
	struct timespec t0, t1;
	clock_gettime(CLOCK_MONOTONIC, &t0);
	pthread_t th[4];
	for (long i = 0; i < 4; i++) pthread_create(&th[i], NULL, worker, (void *)i);
	long sum = 0;
	for (int i = 0; i < 4; i++) { void *r; pthread_join(th[i], &r); sum += (long)r; }
	printf("threads: counter %ld (80000 expected), joined %ld (60 expected)\n", counter, sum);

	coroutine_test();

	int p[2];
	pipe(p);
	write(p[1], "through a pipe", 15);
	char b[32] = { 0 };
	read(p[0], b, sizeof(b));
	efd = eventfd(0, EFD_NONBLOCK);
	pthread_t pk;
	pthread_create(&pk, NULL, poker, NULL);
	struct pollfd pf = { .fd = efd, .events = POLLIN };
	struct timespec tmo = { 2, 0 };
	int n = ppoll(&pf, 1, &tmo, NULL);
	uint64_t v = 0;
	read(efd, &v, 8);
	pthread_join(pk, NULL);
	printf("threads: %s; ppoll woke with %d ready, eventfd %llu\n", b, n, (unsigned long long)v);

	int fd = open("/tmp/x", O_RDWR | O_CREAT, 0600);
	char big[10000];
	memset(big, 'q', sizeof(big));
	pwrite(fd, big, sizeof(big), 5000);
	struct stat st;
	fstat(fd, &st);
	char c = 0;
	pread(fd, &c, 1, 14999);
	close(fd);
	unlink("/tmp/x");
	int hf = open("/nanokern/hello.txt", O_RDONLY);
	struct stat hs;
	fstat(hf, &hs);
	char *m = mmap(NULL, hs.st_size, PROT_READ, MAP_PRIVATE, hf, 0);
	printf("threads: /tmp file %lld bytes, last '%c'; hello.txt mapped: %.20s\n", (long long)st.st_size, c, m);

	clock_gettime(CLOCK_MONOTONIC, &t1);
	printf("threads: all done in %ld ms\n", (long)((t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000));
	return 0;
}
