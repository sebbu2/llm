/* XFS v4/v5: superblock, inode addressing by AG, directory formats
 * (shortform, single block, multi-block leaf/node, btree-mapped). Read-only.
 * The log is not replayed: unmount cleanly for a fully current result. */
#include "fsl.h"

static uint16_t x16(const uint8_t *p) { return (uint16_t)((p[0] << 8) | p[1]); }
static uint32_t x32(const uint8_t *p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }
static uint64_t x64(const uint8_t *p) { return ((uint64_t)x32(p) << 32) | x32(p + 4); }

typedef struct { uint64_t off, blk, cnt; } xext_t;
typedef struct { xext_t *a; size_t n, cap; } xexts_t;

typedef struct {
    blk_t *b;
    uint32_t bs, agblocks, agcount, inodesize, dirbs;
    unsigned agblklog, inopblog;
    int v5, ftype;
} xfs_t;

static uint64_t fsb_off(const xfs_t *x, uint64_t fsb) {
    uint64_t agno = fsb >> x->agblklog, agbno = fsb & ((1ull << x->agblklog) - 1);
    return (agno * x->agblocks + agbno) * x->bs;
}

static int read_inode(xfs_t *x, uint64_t ino, uint8_t *buf) {
    uint64_t agno = ino >> (x->agblklog + x->inopblog);
    uint64_t agbno = (ino >> x->inopblog) & ((1ull << x->agblklog) - 1);
    uint64_t idx = ino & ((1ull << x->inopblog) - 1);
    if (agno >= x->agcount || agbno >= x->agblocks) return -1;
    uint64_t off = (agno * x->agblocks + agbno) * x->bs + idx * x->inodesize;
    if (blk_read(x->b, off, buf, x->inodesize)) return -1;
    return x16(buf) == 0x494E ? 0 : -1;               /* "IN" */
}

static void ext_push(xexts_t *l, const uint8_t *r) {
    uint64_t l0 = x64(r), l1 = x64(r + 8);
    if (l0 >> 63) return;                              /* unwritten */
    if (l->n == l->cap) { l->cap = l->cap ? l->cap * 2 : 16; l->a = xrealloc(l->a, l->cap * sizeof *l->a); }
    l->a[l->n++] = (xext_t){ (l0 & 0x7FFFFFFFFFFFFFFFull) >> 9, ((l0 & 0x1FF) << 43) | (l1 >> 21), l1 & 0x1FFFFF };
}

static void bmbt_walk(xfs_t *x, uint64_t fsb, xexts_t *l, int depth) {
    if (depth > 8) return;
    uint8_t *blk = xmalloc(x->bs);
    if (!blk_read(x->b, fsb_off(x, fsb), blk, x->bs)) {
        uint32_t m = x32(blk);
        unsigned hdr = x->v5 ? 72 : 24;
        if (m == (x->v5 ? 0x424d4133u : 0x424d4150u)) {
            unsigned level = x16(blk + 4), n = x16(blk + 6);
            if (level == 0) {
                for (unsigned i = 0; i < n && hdr + 16 * (i + 1) <= x->bs; i++) ext_push(l, blk + hdr + 16 * i);
            } else {
                unsigned maxr = (x->bs - hdr) / 16;
                for (unsigned i = 0; i < n && i < maxr; i++) bmbt_walk(x, x64(blk + hdr + maxr * 8 + 8 * i), l, depth + 1);
            }
        }
    }
    free(blk);
}

static int ext_cmp(const void *a, const void *b) {
    const xext_t *p = a, *q = b;
    return p->off < q->off ? -1 : p->off > q->off;
}

typedef struct { uint32_t node; uint64_t ino; } xst_t;

typedef struct { xst_t **stk; size_t *sp, *cap; scan_t *s; xfs_t *x; uint32_t node; } dctx_t;

static void emit(dctx_t *c, const uint8_t *name, unsigned nl, uint64_t ino, int ftype) {
    if (!nl || !ino || (nl == 1 && name[0] == '.') || (nl == 2 && name[0] == '.' && name[1] == '.')) return;
    int isdir;
    if (ftype >= 0) isdir = (ftype == 2);
    else {
        uint8_t *ib = xmalloc(c->x->inodesize);
        isdir = !read_inode(c->x, ino, ib) && (x16(ib + 2) & 0xF000) == 0x4000;
        free(ib);
    }
    uint32_t id = scan_add_n(c->s, (const char *)name, nl, c->node, N_USED | (isdir ? N_DIR : 0), 0);
    if (isdir) {
        if (*c->sp == *c->cap) { *c->cap *= 2; *c->stk = xrealloc(*c->stk, *c->cap * sizeof **c->stk); }
        (*c->stk)[(*c->sp)++] = (xst_t){ id, ino };
    }
}

static void parse_data_block(dctx_t *c, const uint8_t *blk, uint32_t len) {
    xfs_t *x = c->x;
    uint32_t m = x32(blk);
    int isblock = (m == 0x58443242u || m == 0x58444233u);
    int isdata = (m == 0x58443244u || m == 0x58444433u);
    if (!isblock && !isdata) return;
    uint32_t off = x->v5 ? 64 : 16, end = len;
    if (isblock) {
        uint32_t cnt = x32(blk + len - 8);
        if ((uint64_t)8 + 8 * (uint64_t)cnt > len) return;
        end = len - 8 - 8 * cnt;
    }
    while (off + 8 <= end) {
        if (x16(blk + off) == 0xFFFF) {                    /* unused space */
            unsigned l = x16(blk + off + 2);
            if (l < 8 || (l & 7)) break;
            off += l;
            continue;
        }
        unsigned nl = blk[off + 8];
        unsigned sz = (8 + 1 + nl + (x->ftype ? 1 : 0) + 2 + 7) & ~7u;
        if (off + sz > end) break;
        int ft = x->ftype ? blk[off + 9 + nl] : -1;
        emit(c, blk + off + 9, nl, x64(blk + off), ft == 0 ? -1 : ft);
        off += sz;
    }
}

int xfs_scan(blk_t *b, scan_t *s) {
    uint8_t sb[512];
    if (blk_read(b, 0, sb, sizeof sb)) return 1;
    if (x32(sb) != 0x58465342u) return 1;

    xfs_t x; memset(&x, 0, sizeof x);
    x.b = b;
    x.bs = x32(sb + 4);
    x.agblocks = x32(sb + 84);
    x.agcount = x32(sb + 88);
    x.inodesize = x16(sb + 104);
    x.agblklog = sb[124];
    x.inopblog = sb[123];
    unsigned ver = x16(sb + 100) & 0xF;
    x.v5 = (ver == 5);
    x.ftype = x.v5 ? (x32(sb + 216) & 1) : ((x16(sb + 100) & 0x8000) && (x32(sb + 200) & 0x200));
    x.dirbs = x.bs << sb[192];
    uint64_t rootino = x64(sb + 56);
    if ((ver != 4 && ver != 5) || x.bs < 512 || x.bs > 65536 || !x.agblocks || !x.agcount ||
        x.inodesize < 256 || x.inodesize > 2048 || x.agblklog > 32 || x.inopblog > 16) return -1;
    if (x.v5 && (x32(sb + 216) & ~0x1FFu)) fsl_warn("xfs: unknown incompat features, result may be wrong");
    blk_set_chunk(b, 64 * 1024);
    VLOG("  xfs v%u: block %u B, %u AGs, inode %u B, dir block %u B%s\n", ver, x.bs, x.agcount, x.inodesize, x.dirbs,
         x.ftype ? ", ftype" : "");

    uint8_t *ib = xmalloc(x.inodesize);
    if (read_inode(&x, rootino, ib) || (x16(ib + 2) & 0xF000) != 0x4000) { free(ib); return -1; }
    s->root = scan_add(s, "", 0, N_USED | N_DIR, 0);

    size_t cap = 256, sp = 0;
    xst_t *stk = xmalloc(cap * sizeof *stk);
    stk[sp++] = (xst_t){ s->root, rootino };
    uint8_t *dblk = xmalloc(x.dirbs);
    while (sp && s->cnt < 0x7FFFFFFFu) {
        xst_t cur = stk[--sp];
        if (read_inode(&x, cur.ino, ib)) continue;
        unsigned ver_i = ib[4], fmt = ib[5];
        unsigned dstart = ver_i >= 3 ? 176 : 100;
        if (ver_i >= 3 && (x64(ib + 0x78) & 8)) s->n[cur.node].mtime = (int64_t)(x64(ib + 40) / 1000000000ull) - 2147483648ll;
        else s->n[cur.node].mtime = (int32_t)x32(ib + 40);
        if (dstart >= x.inodesize) continue;
        size_t fork = ib[82] ? (size_t)ib[82] * 8 : x.inodesize - dstart;
        if (fork > x.inodesize - dstart) fork = x.inodesize - dstart;
        const uint8_t *fp = ib + dstart;

        dctx_t c = { &stk, &sp, &cap, s, &x, cur.node };
        if (fmt == 1) {                                      /* shortform */
            if (fork < 6) continue;
            unsigned cnt = fp[0], i8 = fp[1];
            int big = i8 != 0;
            if (big) cnt = i8;
            size_t p = 2 + (big ? 8 : 4);
            for (unsigned i = 0; i < cnt; i++) {
                if (p + 3 > fork) break;
                unsigned nl = fp[p];
                size_t q = p + 3 + nl;
                int ft = -1;
                if (x.ftype) { if (q >= fork) break; ft = fp[q]; q++; if (ft == 0) ft = -1; }
                size_t isz = big ? 8 : 4;
                if (q + isz > fork) break;
                uint64_t ino = big ? x64(fp + q) : x32(fp + q);
                emit(&c, fp + p + 3, nl, ino, ft);
                p = q + isz;
            }
        } else if (fmt == 2 || fmt == 3) {                   /* extents / btree */
            xexts_t l = {0};
            if (fmt == 2) {
                /* NREXT64 inodes keep a 64-bit extent count at offset 24 (di_flags2 bit 4) */
                uint64_t n = (ver_i >= 3 && (x64(ib + 0x78) & 0x10)) ? x64(ib + 24) : x32(ib + 76);
                for (uint64_t i = 0; i < n && (size_t)(i + 1) * 16 <= fork; i++) ext_push(&l, fp + 16 * (size_t)i);
            } else if (fork >= 4) {
                unsigned nrecs = x16(fp + 2), maxr = (unsigned)((fork - 4) / 16);
                for (unsigned i = 0; i < nrecs && i < maxr; i++) bmbt_walk(&x, x64(fp + 4 + (size_t)maxr * 8 + 8 * i), &l, 0);
            }
            qsort(l.a, l.n, sizeof *l.a, ext_cmp);
            for (size_t e = 0; e < l.n; e++) {
                if (l.a[e].off * x.bs >= (1ull << 35)) break;   /* leaf/free index space, not entries */
                uint64_t total = l.a[e].cnt * x.bs;
                for (uint64_t o = 0; o + x.dirbs <= total; o += x.dirbs) {
                    if (blk_read(b, fsb_off(&x, l.a[e].blk) + o, dblk, x.dirbs)) break;
                    parse_data_block(&c, dblk, x.dirbs);
                }
            }
            free(l.a);
        }
    }
    free(dblk); free(stk); free(ib);
    return 0;
}
