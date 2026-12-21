/* nanokern's save and resume (ckpt.c): the program sets up what QEMU has
 * when it is saved (threads asleep in a futex, in nanosleep and in ppoll, a
 * thread computing with VFP registers, a file on the volume open at an
 * offset and mapped with changed pages, a file in /tmp, a pipe with bytes
 * in it, an eventfd with a count, a signal handler, 40 MB of its own pages
 * so that some are compressed), asks to be saved, and checks all of it
 * after the write returns: in the run that saved it and in the resumed one.
 * Prints CKPT_OK and how it was started, or what was lost.
 *   ckpttest FILE (a file of 64 KB or more on the volume) */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include <linux/futex.h>
#include <sys/syscall.h>

static int bad;
#define CHECK(c, ...) do { if (!(c)) { printf("ckpttest: lost: " __VA_ARGS__); printf("\n"); bad = 1; } } while (0)

static long long us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000LL + t.tv_nsec / 1000; }

static volatile uint32_t fword;
static volatile int woke, sleeps, polled, handled, saved, vfp_rounds;
static int pfd[2], efd;

static void *futex_waiter(void *a)
{
	while (fword == 0) syscall(SYS_futex, &fword, FUTEX_WAIT, 0, NULL, NULL, 0);
	woke = 1;
	return NULL;
}

static void *sleeper(void *a)
{
	while (!saved) { struct timespec d = { 0, 20000000 }; nanosleep(&d, NULL); sleeps++; }
	return NULL;
}

static void *poller(void *a)
{
	struct pollfd p = { efd, POLLIN, 0 };
	while (!saved) poll(&p, 1, 50);
	polled = 1;
	return NULL;
}

static void *vfp_worker(void *a)
{
	uint64_t want[16], got[16];
	while (!saved || vfp_rounds < 50) {
		for (int i = 0; i < 16; i++) want[i] = 0x4010000000000000ull + (uint64_t)vfp_rounds * 16 + i;
		__asm__ volatile("vldmia %0, {d0-d15}" :: "r"(want) : "memory", "d0", "d1", "d2", "d3", "d4", "d5", "d6", "d7",
			"d8", "d9", "d10", "d11", "d12", "d13", "d14", "d15");
		volatile uint32_t x = 1;
		for (int i = 0; i < 20000; i++) x = x * 1103515245u + 12345u;
		__asm__ volatile("vstmia %0, {d0-d15}" :: "r"(got) : "memory");
		if (memcmp(want, got, sizeof(want))) { printf("ckpttest: lost: the VFP registers (round %d)\n", vfp_rounds); bad = 1; break; }
		vfp_rounds++;
	}
	return NULL;
}

static void on_usr1(int s) { handled++; }

int main(int argc, char **argv)
{
	const char *path = argc > 1 ? argv[1] : "/nanokern/ckpttest";
	signal(SIGUSR1, on_usr1);
	/* a file on the volume: open at an offset, and mapped privately with a page changed */
	int vf = open(path, O_RDONLY);
	CHECK(vf >= 0, "open %s", path);
	off_t vsize = lseek(vf, 0, SEEK_END);
	lseek(vf, 4096 + 17, SEEK_SET);
	uint8_t *vm = mmap(NULL, (size_t)vsize, PROT_READ | PROT_WRITE, MAP_PRIVATE, vf, 0);
	uint8_t orig0 = vm[0], orig2 = vm[8192 + 5];
	vm[8192 + 5] ^= 0x5a;
	/* /tmp */
	int tf = open("/tmp/ck.txt", O_RDWR | O_CREAT, 0600);
	char line[64];
	for (int i = 0; i < 300; i++) { int n = snprintf(line, sizeof(line), "line %d\n", i); write(tf, line, n); }
	int gone = open("/tmp/gone.txt", O_RDWR | O_CREAT, 0600);
	write(gone, "unlinked but open", 17);
	unlink("/tmp/gone.txt");
	/* a pipe with bytes in it, an eventfd with a count */
	pipe(pfd);
	write(pfd[1], "in the pipe", 11);
	efd = eventfd(0, 0);
	uint64_t three = 3;
	write(efd, &three, 8);
	/* 40 MB of our own pages, each its own pattern; 4 MB of zeros */
	size_t big = 40u << 20;
	uint32_t *m = mmap(NULL, big, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	for (size_t i = 0; i < big / 4; i += 1024) for (int k = 0; k < 1024; k += 64) m[i + k] = (uint32_t)(i * 2654435761u + k);
	uint8_t *z = mmap(NULL, 4u << 20, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	for (size_t i = 0; i < (4u << 20); i += 4096) z[i] = 0;
	/* the threads */
	pthread_t a, b, c, d;
	pthread_create(&a, NULL, futex_waiter, NULL);
	pthread_create(&b, NULL, sleeper, NULL);
	pthread_create(&c, NULL, poller, NULL);
	pthread_create(&d, NULL, vfp_worker, NULL);
	struct timespec half = { 0, 300000000 };
	nanosleep(&half, NULL);

	long long t_before = us();
	int ck = open("/proc/nanokern/checkpoint", O_WRONLY);
	long w = ck >= 0 ? write(ck, "1\n", 2) : -1;
	int err = errno;
	long long t_after = us();
	saved = 1;
	printf("ckpttest: checkpoint write %ld (%s), %lld ms\n", w, w == 2 ? "saved" : strerror(err), (t_after - t_before) / 1000);
	CHECK(w == 2 || err == EPERM, "the checkpoint write: %ld %d", w, err);

	/* everything as it was */
	CHECK(t_after >= t_before, "the clock went back (%lld -> %lld)", t_before, t_after);
	CHECK(lseek(vf, 0, SEEK_CUR) == 4096 + 17, "the volume file's offset");
	CHECK(vm[0] == orig0 && vm[8192 + 5] == (uint8_t)(orig2 ^ 0x5a), "the mapped file's pages");
	char rb[32];
	lseek(tf, 0, SEEK_SET);
	int got = (int)read(tf, rb, 7);
	CHECK(got == 7 && !memcmp(rb, "line 0\n", 7), "/tmp/ck.txt's start");
	CHECK(lseek(tf, 0, SEEK_END) > 2000, "/tmp/ck.txt's size");
	lseek(gone, 0, SEEK_SET);
	CHECK(read(gone, rb, 17) == 17 && !memcmp(rb, "unlinked but open", 17), "the unlinked /tmp file");
	CHECK(read(pfd[0], rb, 11) == 11 && !memcmp(rb, "in the pipe", 11), "the pipe's bytes");
	uint64_t cnt = 0;
	CHECK(read(efd, &cnt, 8) == 8 && cnt == 3, "the eventfd's count (%llu)", (unsigned long long)cnt);
	for (size_t i = 0; i < big / 4; i += 1024) {
		int okp = 1;
		for (int k = 0; k < 1024; k += 64) if (m[i + k] != (uint32_t)(i * 2654435761u + k)) okp = 0;
		if (!okp) { CHECK(0, "the big mapping at %zu KB", i * 4 / 1024); break; }
	}
	for (size_t i = 0; i < (4u << 20); i++) if (z[i]) { CHECK(0, "the zero mapping at %zu", i); break; }
	munmap(m, big);
	raise(SIGUSR1);
	CHECK(handled == 1, "the signal handler");
	fword = 1;
	syscall(SYS_futex, &fword, FUTEX_WAKE, 1, NULL, NULL, 0);
	pthread_join(a, NULL);
	pthread_join(b, NULL);
	pthread_join(c, NULL);
	pthread_join(d, NULL);
	CHECK(woke && polled, "the waiting threads");
	printf("ckpttest: %d sleeps, %d VFP rounds\n", sleeps, vfp_rounds);
	printf(bad ? "CKPT_BAD\n" : "CKPT_OK\n");
	return 0;
}
