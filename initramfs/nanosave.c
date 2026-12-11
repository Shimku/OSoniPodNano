// SPDX-License-Identifier: MIT
/*
 * nanosave: hands one file of the iPod's disk to /dev/nandsave, the save
 * driver (kernel/arch/arm/mach-nano7/nand_save.c), so that what is written
 * to /dev/nandsave is written to that file on the iPod's flash.
 *
 *   nanosave FILE        e.g. nanosave /mnt/ipod/Android/save-4.4.img
 *   nanosave -n FILE     only check and print, register nothing
 *
 * It asks the FAT driver (the disk is mounted read-only at /mnt/ipod) where
 * each 4 KB block of the file is on the volume (FIBMAP), and refuses the
 * file unless every 4 KB block of it is one whole 4 KB block of the volume
 * that belongs to the file alone: then the save driver can only ever change
 * this file. Prints NANOSAVE_OK at the end, or NANOSAVE_FAIL and why.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <linux/fs.h>

struct nandsave_blocks {
	uint32_t count;
	uint32_t flags;
	uint64_t blocks;
};
#define NANDSAVE_SET_BLOCKS	_IOW('N', 0x53, struct nandsave_blocks)

static int fail(const char *why, const char *what)
{
	fprintf(stderr, "nanosave: %s%s%s\n", why, what ? ": " : "", what ? what : "");
	printf("NANOSAVE_FAIL\n");
	return 1;
}

int main(int argc, char **argv)
{
	int dry = argc > 2 && !strcmp(argv[1], "-n");
	const char *path = argv[argc - 1];
	struct nandsave_blocks nb;
	struct stat st;
	uint32_t *blocks, n, i, k;
	int fd, dev, bsz, per;

	if (argc < 2 || argc > 3 || (argc == 3 && !dry))
		return fail("usage: nanosave [-n] FILE", NULL);
	fd = open(path, O_RDONLY);
	if (fd < 0 || fstat(fd, &st))
		return fail(strerror(errno), path);
	if (!S_ISREG(st.st_mode) || st.st_size < 4096 || st.st_size % 4096)
		return fail("not a regular file whose size is a multiple of 4 KB", path);
	if (ioctl(fd, FIGETBSZ, &bsz) || bsz < 512 || bsz > 4096 || 4096 % bsz)
		return fail("cannot read the file system's block size", path);
	per = 4096 / bsz;
	n = st.st_size / 4096;
	blocks = calloc(n, sizeof(*blocks));
	if (!blocks)
		return fail("no memory", NULL);
	for (i = 0; i < n; i++) {
		int b0 = i * per, first = -1;

		for (k = 0; k < (uint32_t)per; k++) {
			int b = b0 + k;

			if (ioctl(fd, FIBMAP, &b))
				return fail(strerror(errno), "FIBMAP");
			if (b <= 0)
				return fail("the file has a hole (a block not on the disk)", path);
			if (!k)
				first = b;
			else if (b != first + (int)k)
				return fail("a 4 KB block of the file is in pieces on the disk", path);
		}
		if (first % per)
			return fail("a 4 KB block of the file is not 4 KB aligned on the disk", path);
		blocks[i] = (uint32_t)(first / per);
	}
	printf("nanosave: %s: %u blocks of 4 KB, volume blocks %u..., block size %d\n",
	       path, n, blocks[0], bsz);
	close(fd);
	if (dry) {
		printf("NANOSAVE_OK (checked only)\n");
		return 0;
	}
	dev = open("/dev/nandsave", O_RDWR);
	if (dev < 0)
		return fail("no /dev/nandsave (saving is off, or no write pool was granted)", NULL);
	memset(&nb, 0, sizeof(nb));
	nb.count = n;
	nb.blocks = (uintptr_t)blocks;
	if (ioctl(dev, NANDSAVE_SET_BLOCKS, &nb))
		return fail(strerror(errno), "/dev/nandsave");
	close(dev);
	printf("NANOSAVE_OK\n");
	return 0;
}
