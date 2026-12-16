/* SPDX-License-Identifier: MIT */
/*
 * The few declarations of Android's C library (bionic, 32-bit ARM, softfp)
 * that sfgl (sailfish-real/gpu) uses, so it builds for Firefox OS without
 * the NDK, as android/gpu/n7gl.h does for n7gl. On the iPod the real
 * libraries are used; build.sh links against stand-ins with their names.
 */
#ifndef SF_BIONIC_H
#define SF_BIONIC_H

typedef unsigned int size_t;
typedef int ssize_t;
typedef long off_t;
typedef int ptrdiff_t;
typedef unsigned char uint8_t;
typedef unsigned short uint16_t;
typedef unsigned int uint32_t;
typedef unsigned long long uint64_t;
typedef signed char int8_t;
typedef short int16_t;
typedef int int32_t;
typedef long long int64_t;
typedef int intptr_t;
typedef unsigned int uintptr_t;
#define NULL ((void *)0)

typedef __builtin_va_list va_list;
#define va_start(ap, last) __builtin_va_start(ap, last)
#define va_end(ap) __builtin_va_end(ap)
#define va_arg(ap, type) __builtin_va_arg(ap, type)

/* stdlib.h, string.h, stdio.h */
void *malloc(size_t);
void *calloc(size_t, size_t);
void *realloc(void *, size_t);
void free(void *);
int atoi(const char *);
char *getenv(const char *);
void *memcpy(void *, const void *, size_t);
void *memmove(void *, const void *, size_t);
void *memset(void *, int, size_t);
int memcmp(const void *, const void *, size_t);
size_t strlen(const char *);
int strcmp(const char *, const char *);
int strncmp(const char *, const char *, size_t);
char *strstr(const char *, const char *);
char *strchr(const char *, int);
int snprintf(char *, size_t, const char *, ...) __attribute__((format(printf, 3, 4)));
int vsnprintf(char *, size_t, const char *, va_list);
typedef struct sf_bionic_file FILE;
FILE *fopen(const char *, const char *);
int fclose(FILE *);
size_t fwrite(const void *, size_t, size_t, FILE *);
int fprintf(FILE *, const char *, ...) __attribute__((format(printf, 2, 3)));
long ftell(FILE *);

/* unistd.h, fcntl.h, sys/mman.h, sys/ioctl.h */
int open(const char *, int, ...);
int close(int);
ssize_t read(int, void *, size_t);
ssize_t write(int, const void *, size_t);
int ioctl(int, int, ...);
void *mmap(void *, size_t, int, int, int, off_t);
int munmap(void *, size_t);
int getpid(void);
int gettid(void);
void _exit(int) __attribute__((noreturn));
#define O_RDONLY 0
#define O_WRONLY 1
#define O_RDWR 2
#define O_CLOEXEC 02000000
#define PROT_READ 1
#define PROT_WRITE 2
#define MAP_SHARED 1
#define MAP_FAILED ((void *)-1)

/* pthread.h: bionic's mutex is one int */
typedef struct { volatile int value; } pthread_mutex_t;
#define PTHREAD_MUTEX_INITIALIZER { 0 }
#define PTHREAD_RECURSIVE_MUTEX_INITIALIZER { 0x4000 }	/* bionic's MUTEX_TYPE_RECURSIVE */
int pthread_mutex_lock(pthread_mutex_t *);
int pthread_mutex_unlock(pthread_mutex_t *);

/* math.h: the VFP's own instructions, or a few lines here */
#define fabsf(x) __builtin_fabsf(x)
#define sqrtf(x) __builtin_sqrtf(x)
static inline float sf_floorf(float x)
{
	float t;

	if (!(x > -8388608.0f && x < 8388608.0f))	/* 2^23: already whole (or NaN) */
		return x;
	t = (float)(int)x;
	return t > x ? t - 1.0f : t;
}
static inline float sf_ceilf(float x)
{
	float t;

	if (!(x > -8388608.0f && x < 8388608.0f))
		return x;
	t = (float)(int)x;
	return t < x ? t + 1.0f : t;
}
/* 2^x: the whole part in the exponent, the rest a polynomial (to about 1e-5,
 * enough for Silica's glow, the only caller, which Firefox OS never draws) */
static inline float sf_exp2f(float x)
{
	union { float f; uint32_t u; } v;
	float f, p;
	int i;

	if (!(x > -126.0f))
		return 0.0f;
	if (x > 127.0f)
		x = 127.0f;
	i = (int)sf_floorf(x);
	f = x - (float)i;
	p = 1.0f + f * (0.6931472f + f * (0.2402265f + f * (0.0555041f + f * 0.0096181f)));
	v.u = (uint32_t)(i + 127) << 23;
	return v.f * p;
}
#define exp2f sf_exp2f
static inline float sf_fminf(float a, float b) { return a < b ? a : b; }
static inline float sf_fmaxf(float a, float b) { return a > b ? a : b; }
#define floorf sf_floorf
#define ceilf sf_ceilf
#define fminf sf_fminf
#define fmaxf sf_fmaxf

/* liblog */
int __android_log_print(int, const char *, const char *, ...);

#endif
