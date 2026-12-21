/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef FS_H
#define FS_H
#include <stdint.h>
struct fext { uint32_t idx, clus, n; };	/* clusters idx.. of the file: clus.. on the volume */
struct vfile { uint32_t first, size, nclus; int isdir; struct fext *ext; uint32_t next; };
int fat_mount(void);
int fat_open(const char *path, struct vfile *out);
int fat_read(struct vfile *f, uint64_t off, void *buf, uint32_t len);
int fat_list(const char *path, void (*cb)(const char *name, uint32_t size, int isdir));
void vfile_close(struct vfile *f);
int fat_dirent(struct vfile *d, uint32_t n, char *name, uint32_t *size, int *isdir);
#endif
