#!/usr/bin/env python3
"""Run the iOS app's Linux volume-map code on the computer.

Takes linux_volume_map() and translate_fexts_append() out of a NanoApps
checkout (apps/ios/ios.c, branch cursor/linux-nand-map; read at test time,
not copied into this repository), compiles them with stand-ins for the
iPod software's translation tables (from tests/nand_store.py's truth.txt)
and for flash reads (from its volume.img), and writes the map the app would
leave at 0x0be80000. It then checks that every block of the volume maps to
the same flash page as in the iPod software's tables.

With --pool it also runs build_wpool() (the write pool for the save
driver, nand_save.c) on made-up iPod software tables: free, used, in-stream,
bad-bank and low superblocks with different erase counts. The pool after the
runs must hold exactly the free ones, fewest erases first, with
RETAIL_RESERVE_SB kept back, every one to be erased first, the sequence
start 0x10000 above the iPod's, and a good CRC.

Usage: tests/app_volmap.py NANOAPPS_IOS_C STOREDIR OUT_MAP [--pool]
"""
import os, re, struct, subprocess, sys, tempfile, zlib

ios_c, d, out_map = sys.argv[1:4]
POOL = "--pool" in sys.argv
src = open(ios_c).read()

def grab(start):
    i = src.index(start)
    j = src.index("\n}\n", i) + 3
    return src[i:j]

def cstruct(name):
    i = src.index("struct %s {" % name)
    return src[i:src.index("};", i) + 2]

parts = [cstruct("n31_nand_extent"), cstruct("n31_nand_manifest_hdr"), cstruct("hfs_fext"),
         grab("static inline uint16_t rd_be16("), grab("static inline uint32_t rd_be32("),
         grab("static inline uint16_t rd_le16("), grab("static inline uint32_t rd_le32("),
         grab("static uint32_t crc32_update("),
         cstruct("n31_nand_free_sb"), cstruct("n31_nand_wpool_hdr"),
         grab("static int bm_is_all_good(").replace("static int", "static inline int"),
         grab("static uint32_t build_wpool(").replace("(const uint8_t *)(uintptr_t)sb_ptr", "F_SB_TABLE"),
         grab("static int translate_fexts_append("),
         grab("static int linux_volume_map(")]
parts.insert(parts.index(grab("static int linux_volume_map(")),
             "\n".join([cstruct("n31e_record"), grab("static void linux_map_fail("),
                        grab("static int linux_volume_map3(")]))
for name in ("N31W_MAGIC", "N31W_VER", "WPOOL_MAX_SB", "RETAIL_RESERVE_SB", "N31N_MAGIC", "N31N_VER", "LINUX_MAP_MAX_RUNS", "N31N_VER_LINUX3", "LINUX_MAP3_HDR",
             "LINUX_MAP3_MAX_RUNS", "N31E_MAGIC", "MANIFEST_MAX_BYTES"):
    m = re.search(r"#define %s[ \t]+([^\n]*?)[ \t]*(/\*.*)?$" % name, src, re.M)
    parts.insert(0, "#define %s %s" % (name, m.group(1)))

ftl_base, nblk, unmapped = map(int, open(os.path.join(d, "truth.txt")).readline().split())
truth = [tuple(map(int, l.split())) for l in open(os.path.join(d, "truth.txt")).read().split("\n")[1:] if l]

harness = r'''
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static uint8_t g_manifest[0x80000] __attribute__((aligned(16)));
static uint32_t s_disk_lba0;
static uint8_t g_sec[4096];
#define MANIFEST_PHYS ((uintptr_t)g_manifest)
#define TAKEOVER_SEC_BUF ((uintptr_t)g_sec)
/* the iPod software's FTL state build_wpool() reads (ios.c RETAIL_*) */
static uint16_t f_num_sublk; static uint32_t f_rep_lba; static uint64_t f_write_seq;
static uint32_t f_sb_ptr = 0x08100000u; static uint8_t f_streams[3 * 0x40]; static uint8_t f_sbt[1088 * 12];
#define RETAIL_NUM_SUBLK    ((uintptr_t)&f_num_sublk)
#define RETAIL_REP_LBA      ((uintptr_t)&f_rep_lba)
#define RETAIL_WRITE_SEQ    ((uintptr_t)&f_write_seq)
#define RETAIL_SB_TABLE_PTR ((uintptr_t)&f_sb_ptr)
#define RETAIL_STREAM_BASE  ((uintptr_t)f_streams)
#define F_SB_TABLE          ((const uint8_t *)f_sbt)
struct l2v_ctx { uint32_t unmap_lo, unmap_hi, vblk_pages, sects_per_page, die_blocks,
    num_ces, dies_per_ce, num_banks, bm_stride, page_bits, block_bits, row_addr_bytes, full_addr_bytes;
    const uint8_t *bitmap; };
static uint32_t (*T)[3]; static unsigned NT; static FILE *VOL; static uint32_t FTL0, NBLK;
static int l2v_lookup(const struct l2v_ctx *c, uint32_t lba, uint32_t *vpn, uint32_t *run)
{
    /* T is sorted by FTL block (truth.txt is written in volume order) */
    unsigned lo = 0, hi = NT;
    while (lo < hi) {
        unsigned m = (lo + hi) / 2;
        if (T[m][0] + T[m][1] <= lba) lo = m + 1; else hi = m;
    }
    if (lo < NT && lba >= T[lo][0]) {
        *vpn = T[lo][2] + (lba - T[lo][0]); *run = T[lo][0] + T[lo][1] - lba; return 0;
    }
    uint32_t next = lo < NT ? T[lo][0] : 0xffffffffu;
    *vpn = c->unmap_hi; *run = (next == 0xffffffffu) ? 0x100000u : next - lba; return 0;
}
static uint8_t *g_bm;
static int h_bad(uint32_t sb) { return g_bm[sb] != 0x0f; }
static int ftl_read_4k(const struct l2v_ctx *c, uint32_t lba, uint8_t *dst)
{
    (void)c;
    if (lba < FTL0 || lba >= FTL0 + NBLK) return -1;
    fseek(VOL, (long)(lba - FTL0) * 4096, SEEK_SET);
    return fread(dst, 1, 4096, VOL) == 4096 ? 0 : -1;
}
'''
main = r'''
int main(int argc, char **argv)
{
    FTL0 = strtoul(argv[1], 0, 0); NBLK = strtoul(argv[2], 0, 0);
    struct l2v_ctx c = { strtoul(argv[3], 0, 0), strtoul(argv[3], 0, 0), 1024u, 4u, 1088u, 2u, 2u, 4u, 1u, 8u, 11u, 4u, 8u };
    VOL = fopen(argv[4], "rb");
    FILE *tf = fopen(argv[5], "r"), *bf = fopen(argv[6], "rb");
    T = calloc(400000, sizeof *T);
    while (NT < 400000 && fscanf(tf, "%u %u %u", &T[NT][0], &T[NT][1], &T[NT][2]) == 3) NT++;
    /* as nanort_stage: the good-bank map first goes into the header */
    struct n31_nand_manifest_hdr *h = (struct n31_nand_manifest_hdr *)g_manifest;
    memset(h->good_bank_bm, 0, 1088);
    if (fread(h->good_bank_bm, 1, 1088, bf) != 1088) return 2;
    g_bm = h->good_bank_bm;
    c.bitmap = g_bm;
    int want_pool = argc > 8;
    if (want_pool) {    /* superblocks 0..299: a mix; the expected grant goes to argv[8] */
        f_num_sublk = 300; f_rep_lba = 0x00100000u; f_write_seq = 0x123456789aull;
        uint32_t st[6] = { 40, 41, 50, 51, 60, 61 };    /* the streams' current and next */
        for (int i = 0; i < 3; i++) {
            memcpy(f_streams + i * 0x40 + 0x14, &st[2 * i], 4);
            memcpy(f_streams + i * 0x40 + 0x18, &st[2 * i + 1], 4);
        }
        FILE *ef = fopen(argv[8], "w");
        for (uint32_t sb = 0; sb < 300; sb++) {
            uint8_t *e = f_sbt + sb * 12;
            uint8_t type = (uint8_t[]){1, 2, 9, 3, 1}[sb % 5];        /* type 3: in use */
            uint16_t live = (sb % 7 == 0) ? 5 : 0, erases = (uint16_t)((sb * 37) % 101);
            e[0] = type; memcpy(e + 2, &live, 2); memcpy(e + 4, &erases, 2);
            int bad = h_bad(sb), stream = 0;
            for (int i = 0; i < 6; i++) stream |= sb == st[i];
            if (sb >= 4 && type != 3 && !live && !stream && !bad)
                fprintf(ef, "%u %u\n", sb, erases);
        }
        fclose(ef);
    }
    int runs = linux_volume_map(&c, FTL0, want_pool);
    printf("linux_volume_map: %d runs, map v%u\n", runs, h->version);
    if (runs <= 0) return 1;
    FILE *o = fopen(argv[7], "wb");
    fwrite(g_manifest, 1, (h->version == 3 ? LINUX_MAP3_HDR + (size_t)runs * 8 : sizeof(*h) + (size_t)runs * 16) + 4096, o);
    fclose(o);
    return 0;
}
'''
with tempfile.TemporaryDirectory() as tmp:
    c_path = os.path.join(tmp, "volmap.c")
    open(c_path, "w").write(harness + "\n".join(parts) + main)
    exe = os.path.join(tmp, "volmap")
    subprocess.run(["cc", "-O1", "-Wall", "-Wno-unused-function", "-o", exe, c_path], check=True)
    tf = os.path.join(tmp, "t.txt")
    open(tf, "w").write("\n".join("%d %d %d" % t for t in truth) + "\n")
    want_f = os.path.join(tmp, "want.txt")
    r = subprocess.run([exe, str(ftl_base), str(nblk), str(unmapped),
                        os.path.join(d, "volume.img"), tf, os.path.join(d, "bm.bin"), out_map] + ([want_f] if POOL else []),
                       capture_output=True, text=True)
    sys.stdout.write(r.stdout)
    if r.returncode:
        sys.exit("app map code failed: " + r.stderr)
    want_pool = [tuple(map(int, l.split())) for l in open(want_f)] if POOL else []

m = open(out_map, "rb").read()
hdr = struct.unpack("<12I", m[:48])
magic, ver, secs, n = hdr[0], hdr[1], hdr[2], hdr[3]
if ver == 3:
    fb = struct.unpack("<I", m[1136:1140])[0]
    ext, b0 = [], 0
    for i in range(n):
        v, c = struct.unpack("<2I", m[1152 + 8 * i:1160 + 8 * i])
        ext.append((b0, c, v, fb + b0)); b0 += c
    ok = magic == 0x4E31334E and secs == nblk * 8 and fb == ftl_base
    ok &= zlib.crc32(m[48:1152 + 8 * n]) & 0xffffffff == hdr[8]
else:
    ext = [struct.unpack("<4I", m[1136 + 16 * i:1152 + 16 * i]) for i in range(n)]
    ok = magic == 0x4E31334E and ver == 1 and secs == nblk * 8
    ok &= zlib.crc32(m[48:1136] + m[1136:1136 + 16 * n]) & 0xffffffff == hdr[8]
want = {}
for f0, cnt, v0 in truth:
    for i in range(cnt):
        want[f0 - ftl_base + i] = v0 + i
got, covered = {}, 0
for b0, cnt, v0, f0 in ext:
    ok &= (f0 == ftl_base + b0)
    for i in range(cnt):
        covered += 1
        if v0 < unmapped:
            got[b0 + i] = v0 + i
ok &= covered == nblk and got == want
print("app map v%d: %d runs over %d blocks, magic/CRC/size %s, every block -> same flash page as the tables: %s"
      % (ver, n, covered, "ok" if magic == 0x4E31334E else "BAD", "yes" if got == want else "NO"))
end = (1152 + 8 * n) if ver == 3 else (1136 + 16 * n)
if POOL:
    wp = struct.unpack("<8I", m[end:end + 32])
    cnt = wp[5]
    ents = [struct.unpack("<HBB", m[end + 32 + 4 * i:end + 36 + 4 * i]) for i in range(cnt)]
    exp = sorted(want_pool, key=lambda t: (t[1], t[0]))[:max(0, len(want_pool) - 8)][:128]
    pool_ok = (wp[0] == 0x5731334E and wp[1] == 1 and (hdr[11] & 2) and
               (wp[3] << 32 | wp[2]) == 0x123456789a + 0x10000 and wp[4] == 0x00100000 and
               zlib.crc32(m[end + 8:end + 24] + m[end + 32:end + 32 + 4 * cnt]) & 0xffffffff == wp[6] and
               [e[0] for e in ents] == [t[0] for t in exp] and all(e[1] == 1 and e[2] == 0x0f for e in ents))
    print("write pool: %d superblocks granted of %d free (8 kept back), fewest erases first, all erase first, CRC: %s"
          % (cnt, len(want_pool), "ok" if pool_ok else "WRONG"))
    ok &= bool(pool_ok)
else:
    ok &= not (hdr[11] & 2)
    print("no write pool (flag bit 1 clear): %s" % ("yes" if not (hdr[11] & 2) else "NO"))
sys.exit(0 if ok else 1)
