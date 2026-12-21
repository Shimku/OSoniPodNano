/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef LIB_H
#define LIB_H
#include <stddef.h>
#include <stdint.h>
void *memcpy(void *d, const void *s, size_t n);
void *memmove(void *d, const void *s, size_t n);
void *memset(void *d, int c, size_t n);
int memcmp(const void *a, const void *b, size_t n);
size_t strlen(const char *s);
int strcmp(const char *a, const char *b);
int strncmp(const char *a, const char *b, size_t n);
char *strncpy0(char *d, const char *s, size_t n);
int tolower_(int c);
int strcasecmp_(const char *a, const char *b);
uint32_t crc32_le(uint32_t crc, const void *p, size_t n);
void kheap_init(void *base, size_t size);
void *kmalloc(size_t n);
void *kzalloc(size_t n);
void kfree(void *p);
size_t kheap_free(size_t *biggest);
#define EPERM 1
#define ENOENT 2
#define ESRCH 3
#define EINTR 4
#define EIO 5
#define ENXIO 6
#define E2BIG 7
#define EBADF 9
#define EAGAIN 11
#define ENOMEM 12
#define EACCES 13
#define EFAULT 14
#define EBUSY 16
#define EEXIST 17
#define ENODEV 19
#define ENOTDIR 20
#define EISDIR 21
#define EINVAL 22
#define ENFILE 23
#define EMFILE 24
#define ENOTTY 25
#define EFBIG 27
#define ENOSPC 28
#define ESPIPE 29
#define EROFS 30
#define EPIPE 32
#define ERANGE 34
#define ENAMETOOLONG 36
#define ENOSYS 38
#define ENOTEMPTY 39
#define EBADMSG 74
#define EOPNOTSUPP 95
#define ETIMEDOUT 110
#endif
