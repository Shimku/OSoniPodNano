/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * nanokern: the iPod's volume when it is FAT32 (an iPod set up on
 * Windows), read-only. Long names are read; names match without regard to
 * case. A file's clusters are listed once when it is opened, so reads at
 * any offset (a disk image) go straight to the flash blocks.
 */
#include "hw.h"
#include "lib.h"
#include "fs.h"

int nand_read_4k(uint32_t blk, void *buf);

static uint32_t bps, spc, rsv, nfats, fatsz, root_clus, data_lba, clus_bytes;

/* 512-byte sectors through a one-block cache */
static uint8_t blkbuf[4096];
static uint32_t blk_cached = ~0u;

/* bytes of the volume at a byte offset, within one 4 KB block */
static int read_bytes(uint64_t off, void *out, uint32_t n)
{
	uint32_t blk = (uint32_t)(off / 4096);
	if (blk != blk_cached) {
		if (nand_read_4k(blk, blkbuf)) { blk_cached = ~0u; return -EIO; }
		blk_cached = blk;
	}
	memcpy(out, blkbuf + off % 4096, n);
	return 0;
}

/* one sector (bps bytes, 512 to 4096) */
static int read_sector(uint32_t lba, void *out)
{
	return read_bytes((uint64_t)lba * bps, out, bps);
}

static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static uint32_t le16(const uint8_t *p) { return p[0] | p[1] << 8; }

int fat_mount(void)
{
	uint8_t s[512];
	if (read_bytes(0, s, 512)) return -EIO;
	if (s[510] != 0x55 || s[511] != 0xaa) return -EINVAL;
	bps = le16(s + 11); spc = s[13]; rsv = le16(s + 14); nfats = s[16];
	fatsz = le32(s + 36); root_clus = le32(s + 44);
	if ((bps != 512 && bps != 1024 && bps != 2048 && bps != 4096) || !spc || !fatsz) {
		kprintf("fat: not FAT32 (sector %u, cluster %u sectors, FAT %u)\n", bps, spc, fatsz);
		return -EINVAL;
	}
	data_lba = rsv + nfats * fatsz;
	clus_bytes = spc * bps;
	kprintf("fat: %u KB clusters, root cluster %u\n", clus_bytes / 1024, root_clus);
	return 0;
}

static uint32_t fat_next(uint32_t c)
{
	uint8_t v[4];
	if (read_bytes((uint64_t)rsv * bps + c * 4, v, 4)) return 0x0ffffff7;
	return le32(v) & 0x0fffffff;
}

static uint32_t clus_lba(uint32_t c) { return data_lba + (c - 2) * spc; }

/* a directory's entries, one at a time, with long names put together */
struct dirwalk { uint32_t clus, pos; uint8_t ent[32]; char lfn[256]; };

static int dir_next(struct dirwalk *w, char *name, uint32_t *first, uint32_t *size, int *isdir)
{
	for (;;) {
		if (w->pos == clus_bytes) {
			w->pos = 0;
			w->clus = fat_next(w->clus);
			if (w->clus >= 0x0ffffff8 || w->clus < 2) return 0;
		}
		if (read_bytes((uint64_t)clus_lba(w->clus) * bps + w->pos, w->ent, 32)) return -EIO;
		w->pos += 32;
		const uint8_t *e = w->ent;
		if (e[0] == 0) return 0;
		if (e[0] == 0xe5) { w->lfn[0] = 0; continue; }
		if (e[11] == 0x0f) {			/* a long-name piece */
			int ord = (e[0] & 0x3f) - 1;
			static const int at[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };
			if (e[0] & 0x40) memset(w->lfn, 0, sizeof(w->lfn));
			for (int k = 0; k < 13 && ord * 13 + k < 255; k++) {
				uint32_t ch = le16(e + at[k]);
				if (ch == 0 || ch == 0xffff) break;
				w->lfn[ord * 13 + k] = ch < 128 ? (char)ch : '?';
			}
			continue;
		}
		if (e[11] & 0x08) { w->lfn[0] = 0; continue; }	/* volume label */
		if (w->lfn[0]) {
			strncpy0(name, w->lfn, 256);
		} else {
			int k = 0;
			for (int i = 0; i < 8 && e[i] != ' '; i++) name[k++] = e[i];
			if (e[8] != ' ') { name[k++] = '.'; for (int i = 8; i < 11 && e[i] != ' '; i++) name[k++] = e[i]; }
			name[k] = 0;
		}
		w->lfn[0] = 0;
		*first = le16(e + 20) << 16 | le16(e + 26);
		*size = le32(e + 28);
		*isdir = !!(e[11] & 0x10);
		return 1;
	}
}

int fat_list(const char *path, void (*cb)(const char *name, uint32_t size, int isdir))
{
	struct vfile d;
	if (fat_open(path, &d) || !d.isdir) return -ENOENT;
	struct dirwalk *w = kzalloc(sizeof(*w));
	w->clus = d.first;
	char name[256]; uint32_t f, s; int isdir, r;
	while ((r = dir_next(w, name, &f, &s, &isdir)) > 0)
		if (strcmp(name, ".") && strcmp(name, "..")) cb(name, s, isdir);
	kfree(w);
	vfile_close(&d);
	return r;
}

int fat_open(const char *path, struct vfile *out)
{
	uint32_t clus = root_clus, size = 0;
	int isdir = 1;
	char comp[256], name[256];
	while (*path == '/') path++;
	while (*path) {
		int k = 0;
		while (*path && *path != '/' && k < 255) comp[k++] = *path++;
		comp[k] = 0;
		while (*path == '/') path++;
		if (!isdir) return -ENOENT;
		struct dirwalk *w = kzalloc(sizeof(*w));
		w->clus = clus;
		uint32_t f, s; int d, r, found = 0;
		while ((r = dir_next(w, name, &f, &s, &d)) > 0)
			if (!strcasecmp_(name, comp)) { clus = f; size = s; isdir = d; found = 1; break; }
		kfree(w);
		if (!found) return -ENOENT;
	}
	memset(out, 0, sizeof(*out));
	out->first = clus;
	out->size = size;
	out->isdir = isdir;
	if (!isdir) {
		/* the file's runs of clusters, for reads anywhere in it (a file
		 * copied onto the iPod is mostly one run) */
		uint32_t n = (size + clus_bytes - 1) / clus_bytes, c = clus, cap = 8;
		out->ext = kmalloc(cap * sizeof(struct fext));
		if (!out->ext) return -ENOMEM;
		for (uint32_t i = 0; i < n; i++) {
			if (c < 2 || c >= 0x0ffffff8) { vfile_close(out); return -EIO; }
			struct fext *l = out->next ? &out->ext[out->next - 1] : NULL;
			if (l && l->clus + l->n == c) {
				l->n++;
			} else {
				if (out->next == cap) {
					struct fext *e = kmalloc(cap * 2 * sizeof(struct fext));
					if (!e) { vfile_close(out); return -ENOMEM; }
					memcpy(e, out->ext, cap * sizeof(struct fext));
					kfree(out->ext);
					out->ext = e;
					cap *= 2;
				}
				out->ext[out->next++] = (struct fext){ i, c, 1 };
			}
			c = fat_next(c);
		}
		out->nclus = n;
	}
	return 0;
}

int nand_read_4k(uint32_t blk, void *buf);

/* the volume's cluster for the file's cluster ci */
static uint32_t clus_of(const struct vfile *f, uint32_t ci)
{
	uint32_t lo = 0, hi = f->next;
	while (hi - lo > 1) {
		uint32_t mid = (lo + hi) / 2;
		if (f->ext[mid].idx <= ci) lo = mid; else hi = mid;
	}
	return f->ext[lo].clus + (ci - f->ext[lo].idx);
}

int fat_read(struct vfile *f, uint64_t off, void *buf, uint32_t len)
{
	uint8_t *o = buf;
	uint32_t done = 0;
	if (off >= f->size) return 0;
	if (off + len > f->size) len = (uint32_t)(f->size - off);
	while (done < len) {
		uint32_t ci = (uint32_t)(off / clus_bytes), in = (uint32_t)(off % clus_bytes);
		uint64_t voff = (uint64_t)clus_lba(clus_of(f, ci)) * bps + in;
		uint32_t n = 4096 - (uint32_t)(voff % 4096);
		if (n > clus_bytes - in) n = clus_bytes - in;
		if (n > len - done) n = len - done;
		if (n == 4096 && !(voff % 4096) && !((uintptr_t)(o + done) & 3)) {
			if (nand_read_4k((uint32_t)(voff / 4096), o + done)) return -EIO;	/* whole blocks straight in */
		} else if (read_bytes(voff, o + done, n)) {
			return -EIO;
		}
		done += n; off += n;
	}
	return (int)done;
}

void vfile_close(struct vfile *f) { kfree(f->ext); f->ext = NULL; f->next = 0; }

/* the n-th entry of a directory (for getdents); 1 = one, 0 = no more */
int fat_dirent(struct vfile *d, uint32_t n, char *name, uint32_t *size, int *isdir)
{
	struct dirwalk *w = kzalloc(sizeof(*w));
	if (!w) return -ENOMEM;
	w->clus = d->first;
	uint32_t f, s, k = 0; int r, dd;
	while ((r = dir_next(w, name, &f, &s, &dd)) > 0) {
		if (!strcmp(name, ".") || !strcmp(name, "..")) continue;
		if (k++ == n) { *size = s; *isdir = dd; break; }
	}
	kfree(w);
	return r;
}
