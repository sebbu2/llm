/* ext2/ext3/ext4: superblock + group descriptors + inode table + directory
 * blocks (extent trees or classic block maps), read straight from the device.
 * Not supported (returns -1 so --auto can fall back): meta_bg, compression. */
#include "fsl.h"

#define INC_COMPRESSION 0x0001u
#define INC_RECOVER     0x0004u
#define INC_JOURNALDEV  0x0008u
#define INC_META_BG     0x0010u
#define INC_FILETYPE    0x0002u
#define INC_64BIT       0x0080u
#define INC_INLINE      0x8000u

#define F_ENCRYPT 0x00000800u
#define F_EXTENTS 0x00080000u
#define F_INLINE  0x10000000u

typedef struct {
    blk_t *b;
    uint32_t bs, ipg, isize, incompat, ngroups, inodes;
    uint64_t *itab;
    uint8_t *seen;
} ext_t;

static int read_inode(ext_t *e, uint32_t ino, uint8_t *out /* 128 bytes */) {
    if (ino == 0 || ino > e->inodes) return -1;
    uint32_t g = (ino - 1) / e->ipg, idx = (ino - 1) % e->ipg;
    if (g >= e->ngroups || !e->itab[g]) return -1;
    return blk_read(e->b, e->itab[g] * e->bs + (uint64_t)idx * e->isize, out, 128);
}

static void add_block(ext_t *e, uint64_t blk, buf_t *out) {
    buf_reserve(out, e->bs);
    if (blk_read(e->b, blk * e->bs, out->p + out->len, e->bs)) return;
    out->len += e->bs;
}

static void walk_ind(ext_t *e, uint32_t blk, int depth, buf_t *out, uint64_t limit) {
    if (!blk) return;
    uint8_t *t = xmalloc(e->bs);
    if (!blk_read(e->b, (uint64_t)blk * e->bs, t, e->bs))
        for (uint32_t i = 0; i < e->bs / 4 && out->len < limit; i++) {
            uint32_t v = le32(t + 4 * i);
            if (!v) continue;
            if (depth == 1) add_block(e, v, out);
            else walk_ind(e, v, depth - 1, out, limit);
        }
    free(t);
}

static void walk_extents(ext_t *e, const uint8_t *node, size_t len, buf_t *out, uint64_t limit, int depth) {
    if (len < 12 || le16(node) != 0xF30A || depth > 5) return;
    unsigned n = le16(node + 2), d = le16(node + 6);
    if (n > (len - 12) / 12) n = (unsigned)((len - 12) / 12);
    for (unsigned i = 0; i < n && out->len < limit; i++) {
        const uint8_t *x = node + 12 + 12 * i;
        if (d == 0) {
            unsigned l = le16(x + 4);
            if (l > 32768) continue;                      /* unwritten extent */
            uint64_t st = le32(x + 8) | ((uint64_t)le16(x + 6) << 32);
            for (unsigned k = 0; k < l && out->len < limit; k++) add_block(e, st + k, out);
        } else {
            uint64_t leaf = le32(x + 4) | ((uint64_t)le16(x + 8) << 32);
            uint8_t *t = xmalloc(e->bs);
            if (!blk_read(e->b, leaf * e->bs, t, e->bs)) walk_extents(e, t, e->bs, out, limit, depth + 1);
            free(t);
        }
    }
}

/* returns 1 if the directory data may be incomplete (inline_data spilled into xattrs) */
static int read_dir_data(ext_t *e, const uint8_t *ino, buf_t *out) {
    uint32_t fl = le32(ino + 0x20);
    uint64_t size = le32(ino + 4) | ((uint64_t)le32(ino + 0x6C) << 32);
    uint64_t limit = size < (256u << 20) ? size : (256u << 20);
    out->len = 0;
    if (fl & F_INLINE) {
        buf_put(out, ino + 0x28 + 4, 56);                 /* i_block minus the parent inode */
        return size > 60;
    }
    if (fl & F_EXTENTS) walk_extents(e, ino + 0x28, 60, out, limit, 0);
    else {
        for (int i = 0; i < 12 && out->len < limit; i++) {
            uint32_t v = le32(ino + 0x28 + 4 * i);
            if (v) add_block(e, v, out);
        }
        for (int l = 1; l <= 3; l++) walk_ind(e, le32(ino + 0x28 + 4 * (11 + l)), l, out, limit);
    }
    if (out->len > size) out->len = (size_t)size;
    return 0;
}

/* does group g hold a superblock backup? (sparse_super: groups 0, 1 and powers of 3, 5, 7) */
static int ext_has_super(uint32_t g, int sparse) {
    if (g <= 1 || !sparse) return 1;
    if (!(g & 1)) return 0;
    for (uint32_t b = 3; b <= 7; b += 2) { uint64_t p = b; while (p < g) p *= b; if (p == g) return 1; }
    return 0;
}

typedef struct { uint32_t node, ino; } est_t;

int ext_scan(blk_t *b, scan_t *s) {
    uint8_t sb[1024];
    if (blk_read(b, 1024, sb, sizeof sb)) return 1;
    if (le16(sb + 0x38) != 0xEF53) return 1;
    uint32_t incompat = le32(sb + 0x60);
    if (incompat & INC_JOURNALDEV) return 1;
    if (incompat & INC_COMPRESSION) { fsl_warn("ext: compression is not supported"); return -1; }

    ext_t e; memset(&e, 0, sizeof e);
    e.b = b; e.incompat = incompat;
    unsigned lg = le32(sb + 0x18);
    if (lg > 6) return -1;
    e.bs = 1024u << lg;
    e.inodes = le32(sb + 0x00);
    e.ipg = le32(sb + 0x28);
    uint32_t bpg = le32(sb + 0x20), first = le32(sb + 0x14);
    e.isize = le32(sb + 0x4C) >= 1 ? le16(sb + 0x58) : 128;
    uint64_t blocks = le32(sb + 0x04);
    unsigned gds = 32;
    if (incompat & INC_64BIT) { blocks |= (uint64_t)le32(sb + 0x150) << 32; gds = le16(sb + 0xFE); if (gds < 64) gds = 64; }
    if (!e.ipg || !bpg || e.isize < 128 || e.isize > e.bs || !e.inodes) return -1;
    e.ngroups = (uint32_t)((blocks - first + bpg - 1) / bpg);
    if (!e.ngroups || e.ngroups > 4u * 1024 * 1024) return -1;
    if (incompat & INC_RECOVER) fsl_warn("ext: journal needs recovery, on-disk metadata may be stale (unmount cleanly first)");
    if (incompat & INC_INLINE) fsl_warn("ext: inline_data in use, large inline directories may be incomplete");

    blk_set_chunk(b, 64 * 1024);
    uint8_t *gd = xmalloc((size_t)e.ngroups * gds);
    uint32_t first_meta_bg = le32(sb + 0x104), dpb = e.bs / gds;
    int sparse = (le32(sb + 0x64) & 1) != 0;
    int meta_bg = (incompat & INC_META_BG) != 0;
    uint32_t plain = meta_bg ? (first_meta_bg < e.ngroups ? first_meta_bg : e.ngroups) : e.ngroups;
    /* groups before first_meta_bg: descriptor table right after the superblock */
    if (plain && blk_read(b, (uint64_t)(first + 1) * e.bs, gd, (size_t)plain * gds)) { free(gd); return -1; }
    /* meta_bg: each run of dpb groups keeps its descriptors in its first group (after the superblock copy, if any) */
    for (uint32_t g = plain; g < e.ngroups; g++) {
        uint32_t bg = (g / dpb) * dpb;
        uint64_t blkno = (uint64_t)first + (uint64_t)bg * bpg + (ext_has_super(bg, sparse) ? 1 : 0);
        if (blk_read(b, blkno * e.bs + (uint64_t)(g % dpb) * gds, gd + (size_t)g * gds, gds)) { free(gd); return -1; }
    }
    e.itab = xcalloc(e.ngroups, sizeof *e.itab);
    for (uint32_t g = 0; g < e.ngroups; g++) {
        const uint8_t *d = gd + (size_t)g * gds;
        e.itab[g] = le32(d + 8) | (gds >= 64 ? (uint64_t)le32(d + 0x28) << 32 : 0);
    }
    free(gd);
    VLOG("  ext: block %u B, %u groups, inode %u B, %s\n", e.bs, e.ngroups, e.isize,
         (incompat & 0x40) ? "extents" : "block maps");

    e.seen = xcalloc(e.inodes / 8 + 2, 1);
    uint8_t ino[128];
    if (read_inode(&e, 2, ino) || (le16(ino) & 0xF000) != 0x4000) { free(e.itab); free(e.seen); return -1; }
    s->root = scan_add(s, "", 0, N_USED | N_DIR, 0);

    size_t cap = 256, sp = 0;
    est_t *stk = xmalloc(cap * sizeof *stk);
    stk[sp++] = (est_t){ s->root, 2 };
    e.seen[0] |= 1u << 2;
    buf_t d = {0};
    while (sp) {
        est_t cur = stk[--sp];
        if (read_inode(&e, cur.ino, ino)) continue;
        s->n[cur.node].mtime = le32(ino + 0x10);
        if (le32(ino + 0x20) & F_ENCRYPT) continue;       /* names are ciphertext */
        read_dir_data(&e, ino, &d);
        for (size_t off = 0; off + 8 <= d.len;) {
            uint32_t ci = le32(d.p + off);
            unsigned rl = le16(d.p + off + 4), nl = d.p[off + 6], ft = d.p[off + 7];
            if (rl < 8 || (rl & 3) || off + rl > d.len || 8 + nl > rl) {   /* corrupt: next block */
                off = (off / e.bs + 1) * e.bs;
                continue;
            }
            const char *nm = (const char *)d.p + off + 8;
            off += rl;
            if (!ci || !nl || (nl == 1 && nm[0] == '.') || (nl == 2 && nm[0] == '.' && nm[1] == '.')) continue;
            int isdir;
            if ((e.incompat & INC_FILETYPE) && ft) isdir = (ft == 2);
            else { uint8_t ci_ino[128]; isdir = !read_inode(&e, ci, ci_ino) && (le16(ci_ino) & 0xF000) == 0x4000; }
            uint32_t id = scan_add_n(s, nm, nl, cur.node, N_USED | (isdir ? N_DIR : 0), 0);
            if (isdir && ci <= e.inodes && !(e.seen[ci >> 3] & (1u << (ci & 7)))) {
                e.seen[ci >> 3] |= (uint8_t)(1u << (ci & 7));
                if (sp == cap) { cap *= 2; stk = xrealloc(stk, cap * sizeof *stk); }
                stk[sp++] = (est_t){ id, ci };
            }
        }
    }
    free(d.p); free(stk); free(e.itab); free(e.seen);
    return 0;
}
