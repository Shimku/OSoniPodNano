/* SPDX-License-Identifier: GPL-2.0-only */
/* nanokern: open files */
#ifndef VFS_H
#define VFS_H
#include <stdint.h>

#define S_IFMT	0170000
#define S_IFDIR	0040000
#define S_IFCHR	0020000
#define S_IFREG	0100000
#define S_IFIFO	0010000

#define O_ACCMODE	3
#define O_WRONLY	1
#define O_RDWR		2
#define O_CREAT		0100
#define O_EXCL		0200
#define O_TRUNC		01000
#define O_APPEND	02000
#define O_NONBLOCK	04000
#define O_DIRECTORY	040000
#define O_CLOEXEC	02000000

#define POLLIN	0x001
#define POLLPRI	0x002
#define POLLOUT	0x004
#define POLLERR	0x008
#define POLLHUP	0x010
#define POLLNVAL 0x020

struct file;
struct fops {
	long (*read)(struct file *, void *buf, uint32_t n, uint64_t off);
	long (*write)(struct file *, const void *buf, uint32_t n, uint64_t off);
	long (*ioctl)(struct file *, uint32_t cmd, uint32_t arg);
	int (*poll)(struct file *);
	uint32_t (*phys)(struct file *, uint64_t off);	/* device memory (the framebuffer) */
	uint64_t (*size)(struct file *);
	int (*truncate)(struct file *, uint64_t);
	void (*release)(struct file *);
	int (*dirent)(struct file *, uint32_t n, char *name, int *isdir);
	int stream;					/* no offsets: pipes, devices */
};
struct file {
	const struct fops *op;
	int ref, flags;
	uint64_t pos;
	uint32_t mode, ino;
	void *priv;
	char path[96];
};

void vfs_init(void);
struct file *file_get(int fd);
void file_put(struct file *f);
int vfs_open(const char *path, int flags, struct file **out);
long vfs_read_kernel(struct file *f, void *buf, uint32_t n, uint64_t off);
uint64_t file_size(struct file *f);
void poll_notify(void);
extern int poll_wq;

/* the kernel's status line on the screen until the program draws (kmain.c) */
void status_set(const char *s);

/* input devices: events from the drivers */
void input_event(int dev, uint16_t type, uint16_t code, int32_t value);
#define INPUT_TOUCH 0
#define INPUT_BUTTONS 1

/* the file system calls; NOT_MINE when nr is not one */
#define NOT_MINE (-100000)
long vfs_syscall(uint32_t nr, uint32_t *a);
#endif
