/* nanokern keeps each thread's VFP registers: three threads hold their own
 * values in d0-d15 (d0-d31 built with NEON, -mfpu=neon-vfpv4, as QEMU is
 * when the iPod's QEMU had NEON) and their own rounding mode in FPSCR while the 1 kHz
 * tick switches between them, and a signal handler that scribbles over
 * all of them must leave the interrupted code's values as they were.
 * Prints VFP_OK, or what was lost. */
#define _GNU_SOURCE
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static volatile int stop, bad, signals;

static long ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000 + t.tv_nsec / 1000000; }

#ifdef __ARM_NEON__
#define NREG 32
static void put(const uint64_t *v, uint32_t fpscr)
{
	__asm__ volatile("vldmia %0, {d0-d15}\n\tvldmia %1, {d16-d31}\n\tvmsr fpscr, %2" :: "r"(v), "r"(v + 16), "r"(fpscr) : "memory",
		"d0", "d1", "d2", "d3", "d4", "d5", "d6", "d7", "d8", "d9", "d10", "d11", "d12", "d13", "d14", "d15",
		"d16", "d17", "d18", "d19", "d20", "d21", "d22", "d23", "d24", "d25", "d26", "d27", "d28", "d29", "d30", "d31");
}

static uint32_t get(uint64_t *v)
{
	uint32_t s;
	__asm__ volatile("vstmia %1, {d0-d15}\n\tvstmia %2, {d16-d31}\n\tvmrs %0, fpscr" : "=r"(s) : "r"(v), "r"(v + 16) : "memory");
	return s;
}
#else
#define NREG 16
static void put(const uint64_t *v, uint32_t fpscr)
{
	__asm__ volatile("vldmia %0, {d0-d15}\n\tvmsr fpscr, %1" :: "r"(v), "r"(fpscr) : "memory",
		"d0", "d1", "d2", "d3", "d4", "d5", "d6", "d7", "d8", "d9", "d10", "d11", "d12", "d13", "d14", "d15");
}

static uint32_t get(uint64_t *v)
{
	uint32_t s;
	__asm__ volatile("vstmia %1, {d0-d15}\n\tvmrs %0, fpscr" : "=r"(s) : "r"(v) : "memory");
	return s;
}
#endif

/* about 2 ms of integer work: no VFP instruction in between */
static void spin(void)
{
	volatile uint32_t x = 1;
	for (int i = 0; i < 20000; i++) x = x * 1103515245u + 12345u;
}

static void *holder(void *arg)
{
	uint32_t id = (uint32_t)(uintptr_t)arg, rounds = 0;
	uint64_t want[NREG], got[NREG];
	uint32_t mode = (id % 4) << 22;		/* RN, RP, RM, RZ */
	long end = ms() + 4000;
	while (ms() < end && !bad) {
		for (int i = 0; i < NREG; i++) want[i] = 0x4000000000000000ull | (uint64_t)id << 40 | (uint64_t)rounds << 8 | (unsigned)i;
		put(want, mode);
		spin();
		uint32_t s = get(got);
		if (memcmp(want, got, sizeof(want)) || (s & (3u << 22)) != mode) {
			for (int i = 0; i < NREG; i++)
				if (want[i] != got[i]) { printf("vfptest: thread %u lost d%d: %016llx, not %016llx\n", id, i, (unsigned long long)got[i], (unsigned long long)want[i]); break; }
			if ((s & (3u << 22)) != mode) printf("vfptest: thread %u lost its rounding mode (%x)\n", id, s);
			bad = 1;
		}
		rounds++;
	}
	printf("vfptest: thread %u, %u rounds\n", id, rounds);
	return NULL;
}

static void scribble(int sig)
{
	uint64_t junk[NREG];
	for (int i = 0; i < NREG; i++) junk[i] = 0xdeadbeef00000000ull | (unsigned)i;
	put(junk, 3u << 22);
	signals++;
}

static void *kicker(void *arg)
{
	pthread_t t = *(pthread_t *)arg;
	while (!stop) {
		pthread_kill(t, SIGUSR1);
		struct timespec d = { 0, 3000000 };
		nanosleep(&d, NULL);
	}
	return NULL;
}

int main(void)
{
	signal(SIGUSR1, scribble);
	pthread_t a, b, k, self = pthread_self();
	pthread_create(&a, NULL, holder, (void *)1);
	pthread_create(&b, NULL, holder, (void *)2);
	pthread_create(&k, NULL, kicker, &self);
	holder((void *)3);
	stop = 1;
	pthread_join(a, NULL);
	pthread_join(b, NULL);
	pthread_join(k, NULL);
	printf("vfptest: %d signals, d0-d%d\n", signals, NREG - 1);
	printf(bad || !signals ? "VFP_BAD\n" : "VFP_OK\n");
	return 0;
}
