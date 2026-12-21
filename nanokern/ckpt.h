/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * nanokern: the program saved and resumed (ckpt.c). In NanoEmu, "nanokern
 * checkpoint HOSTPATH" in run.txt lets the program ask for it (a write to
 * /proc/nanokern/checkpoint): its threads, memory, open files, signal
 * handlers, the files in RAM and the screen go to HOSTPATH on the
 * emulator's computer. On the iPod, "nanokern resume PATH" starts the
 * program from that file instead of from the beginning: the Mac's warm-up
 * done once, here, not at every start.
 *
 * The file: a 4 KB header, the description (meta, built and read with
 * these helpers), then 4 KB pages ("slots"): the screen, the RAM files'
 * pages, then the program's pages that its own files do not hold.
 */
#ifndef CKPT_H
#define CKPT_H
#include <stdint.h>

struct cbuf { uint8_t *p; uint32_t n, cap; int err; };
void cb_put(struct cbuf *b, const void *d, uint32_t n);
void cb_u32(struct cbuf *b, uint32_t v);
void cb_u64(struct cbuf *b, uint64_t v);
void cb_str(struct cbuf *b, const char *s);

struct crd { const uint8_t *p; uint32_t n, at; int err; };
void cr_get(struct crd *r, void *d, uint32_t n);
uint32_t cr_u32(struct crd *r);
uint64_t cr_u64(struct crd *r);
void cr_str(struct crd *r, char *s, uint32_t cap);

/* slots: handed out in order while the description is made, written in the
 * same order afterwards */
uint32_t ck_slot(void);
int ck_write_page(const void *page);		/* the next slot's 4 KB */
int ck_read_slot(uint32_t slot, void *page);	/* resume: a slot's 4 KB */

/* each part's own, in this order (ckpt.c) */
struct file;
struct thread;
void vfs_ck_begin(void);
int vfs_ck_ref(struct file *f);			/* a file's number in the description */
void vm_ck_files(void);				/* the regions' files, numbered first */
void vfs_ck_save(struct cbuf *b);		/* RAM files, files, descriptors */
int vfs_ck_write(void);
int vfs_ck_load(struct crd *r);
struct file *vfs_ck_file(uint32_t id);
void vfs_ck_guards(struct cbuf *b);		/* the volume's files the resume needs as they were */
int vfs_ck_check(struct crd *r, char *why, uint32_t cap);	/* ...and checks them: 0 when they are */
void vm_ck_save(struct cbuf *b);		/* regions, which pages are saved */
int vm_ck_write(void);
int vm_ck_load(struct crd *r);
void vm_ck_preload(uint32_t *pages, uint32_t *ms);	/* the pages that were in RAM, read in one go */
void sched_ck_save(struct cbuf *b, struct thread *asker, uint32_t ret);
int sched_ck_load(struct crd *r);
void signal_ck_save(struct cbuf *b);
void signal_ck_load(struct crd *r);

extern const char *ckpt_out_path;		/* "nanokern checkpoint HOSTPATH" */
extern const char *ckpt_in_path;		/* "nanokern resume PATH" */
long ckpt_save(uint32_t n);			/* from the program's write of n bytes */
int ckpt_resume(const char *path);		/* 0: the program runs again */
#endif
