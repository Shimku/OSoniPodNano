/* nanokern's memory under pressure: 100 MB of the program's own pages on a
 * 64 MB iPod (compressed when not in use), and a 7 MB file mapping that
 * must read back the same after its pages were dropped */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <sys/mman.h>
#include <sys/stat.h>

static long ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000 + t.tv_nsec / 1000000; }

static uint32_t file_sum(const uint8_t *m, size_t n)
{
	uint32_t s = 0;
	for (size_t i = 0; i < n; i += 64) s = s * 31 + m[i];
	return s;
}

int main(int argc, char **argv)
{
	const char *path = argc > 1 ? argv[1] : "/macosx/qemu-system-ppc";
	int fd = open(path, O_RDONLY);
	struct stat st;
	fstat(fd, &st);
	uint8_t *fm = mmap(NULL, st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
	long t0 = ms();
	uint32_t s1 = file_sum(fm, st.st_size);
	printf("swaptest: %s (%ld bytes) sum %08x in %ld ms\n", path, (long)st.st_size, s1, ms() - t0);

	size_t n = 100u << 20, pages = n / 4096;
	uint32_t *a = mmap(NULL, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	t0 = ms();
	for (size_t p = 0; p < pages; p++) {
		uint32_t *w = a + p * 1024;
		if (p % 7 == 3) continue;			/* some pages stay zero */
		for (int i = 0; i < 1024; i++) w[i] = (i < 64) ? (uint32_t)(p * 2654435761u + i * 40503u) : (uint32_t)(p ^ (i >> 4));
	}
	printf("swaptest: 100 MB written in %ld ms\n", ms() - t0);
	t0 = ms();
	size_t bad = 0;
	for (int pass = 0; pass < 2; pass++)
		for (size_t p = 0; p < pages; p++) {
			uint32_t *w = a + p * 1024;
			for (int i = 0; i < 1024; i += 37) {
				uint32_t want = p % 7 == 3 ? 0 : (i < 64) ? (uint32_t)(p * 2654435761u + i * 40503u) : (uint32_t)(p ^ (i >> 4));
				if (w[i] != want) { if (bad < 5) printf("swaptest: page %zu word %d: %08x, not %08x\n", p, i, w[i], want); bad++; }
			}
		}
	printf("swaptest: read back twice in %ld ms, %zu wrong\n", ms() - t0, bad);
	t0 = ms();
	uint32_t s2 = file_sum(fm, st.st_size);
	printf("swaptest: the file again: %08x (%s) in %ld ms\n", s2, s1 == s2 ? "the same" : "DIFFERENT", ms() - t0);
	munmap(a, n);
	return bad || s1 != s2;
}
