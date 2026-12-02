/* Btrfs: superblock -> bootstrap chunks -> chunk tree -> root tree -> every
 * subvolume's FS tree. Names come from DIR_INDEX items, so hard links and
 * nested subvolumes/snapshots show up naturally. Single-device, SINGLE/DUP/
 * RAID1* profiles only (striped RAID0/10/5/6 return -1). Checksums not verified. */
#include "fsl.h"

typedef struct { uint64_t log, len, phys; int ok; } chunk_t;
typedef struct { chunk_t *a; size_t n, cap; } chunks_t;
typedef struct { uint64_t id, bytenr, rootdir; } sroot_t;
typedef struct { uint64_t id; uint32_t node; } qitem_t;
typedef struct { uint64_t ino; uint32_t node; } imap_t;
typedef struct { uint64_t ino; int64_t mt; } dmt_t;

typedef struct { blk_t *b; uint32_t nodesize; uint64_t devid; chunks_t ch; int unreadable; } bt_t;

typedef void (*leaf_cb)(void *ctx, uint64_t obj, unsigned type, uint64_t off, const uint8_t *d, uint32_t dsz);

static void ch_add(chunks_t *c, uint64_t devid, uint64_t logical, const uint8_t *ci, size_t avail) {
    if (avail < 0x30) return;
    unsigned ns = le16(ci + 0x2C);
    if (!ns || avail < 0x30 + 32 * (size_t)ns) return;
    uint64_t type = le64(ci + 0x18);
    chunk_t k = { logical, le64(ci), 0, 0 };
    if (!(type & (0x8 | 0x40 | 0x80 | 0x100)))             /* not RAID0/10/5/6 */
        for (unsigned i = 0; i < ns; i++) {
            const uint8_t *st = ci + 0x30 + 32 * i;
            if (le64(st) == devid) { k.phys = le64(st + 8); k.ok = 1; break; }
        }
    if (c->n == c->cap) { c->cap = c->cap ? c->cap * 2 : 64; c->a = xrealloc(c->a, c->cap * sizeof *c->a); }
    c->a[c->n++] = k;
}

static int ch_cmp(const void *a, const void *b) {
    const chunk_t *x = a, *y = b;
    if (x->log != y->log) return x->log < y->log ? -1 : 1;
    return y->ok - x->ok;
}
static void ch_sort(chunks_t *c) {
    qsort(c->a, c->n, sizeof *c->a, ch_cmp);
    size_t w = 0;
    for (size_t i = 0; i < c->n; i++)
        if (!w || c->a[w - 1].log != c->a[i].log) c->a[w++] = c->a[i];
    c->n = w;
}

static const chunk_t *ch_find(const chunks_t *c, uint64_t addr) {
    size_t lo = 0, hi = c->n;
    while (lo < hi) { size_t m = (lo + hi) / 2; if (c->a[m].log <= addr) lo = m + 1; else hi = m; }
    if (!lo) return NULL;
    const chunk_t *k = &c->a[lo - 1];
    return (addr - k->log < k->len && k->ok) ? k : NULL;
}

static int bt_read(bt_t *bt, uint64_t addr, uint8_t *dst, size_t n) {
    while (n) {
        const chunk_t *k = ch_find(&bt->ch, addr);
        if (!k) return -1;
        uint64_t avail = k->len - (addr - k->log);
        size_t take = n < avail ? n : (size_t)avail;
        if (blk_read(bt->b, k->phys + (addr - k->log), dst, take)) return -1;
        addr += take; dst += take; n -= take;
    }
    return 0;
}

static void bt_walk(bt_t *bt, uint64_t addr, leaf_cb cb, void *ctx, int depth) {
    if (depth > 10) return;
    uint32_t ns = bt->nodesize;
    uint8_t *nb = xmalloc(ns);
    if (bt_read(bt, addr, nb, ns) || le64(nb + 0x30) != addr) { bt->unreadable++; free(nb); return; }
    uint32_t n = le32(nb + 0x60);
    if (nb[0x64] == 0) {
        for (uint32_t i = 0; i < n; i++) {
            size_t ip = 101 + 25 * (size_t)i;
            if (ip + 25 > ns) break;
            uint32_t doff = le32(nb + ip + 17), dsz = le32(nb + ip + 21);
            if ((uint64_t)101 + doff + dsz > ns) continue;
            cb(ctx, le64(nb + ip), nb[ip + 8], le64(nb + ip + 9), nb + 101 + doff, dsz);
        }
    } else {
        for (uint32_t i = 0; i < n; i++) {
            size_t kp = 101 + 33 * (size_t)i;
            if (kp + 33 > ns) break;
            bt_walk(bt, le64(nb + kp + 17), cb, ctx, depth + 1);
        }
    }
    free(nb);
}

/* ---- chunk tree / root tree ---- */
typedef struct { bt_t *bt; chunks_t *out; } chctx_t;
static void cb_chunk(void *c, uint64_t obj, unsigned type, uint64_t off, const uint8_t *d, uint32_t dsz) {
    chctx_t *x = c;
    if (type == 228) ch_add(x->out, x->bt->devid, off, d, dsz);
}

typedef struct { sroot_t *a; size_t n, cap; } sroots_t;
static void cb_root(void *c, uint64_t obj, unsigned type, uint64_t off, const uint8_t *d, uint32_t dsz) {
    sroots_t *r = c;
    if (type != 132 || dsz < 0xB8 || !(obj == 5 || obj >= 256)) return;
    if (r->n == r->cap) { r->cap = r->cap ? r->cap * 2 : 32; r->a = xrealloc(r->a, r->cap * sizeof *r->a); }
    r->a[r->n++] = (sroot_t){ obj, le64(d + 0xB0), le64(d + 0xA8) };
}
static int sroot_cmp(const void *a, const void *b) {
    const sroot_t *x = a, *y = b;
    return x->id < y->id ? -1 : x->id > y->id;
}

/* ---- FS tree ---- */
typedef struct { qitem_t *a; size_t n, cap; } queue_t;
typedef struct {
    scan_t *s; size_t base;
    uint64_t *cino; size_t ccap;
    dmt_t *dm; size_t ndm, dmcap;
    queue_t *q;
} fsw_t;

static void cb_fs(void *c, uint64_t obj, unsigned type, uint64_t off, const uint8_t *d, uint32_t dsz) {
    fsw_t *w = c;
    if (obj > 0xFFFFFFFFull) return;
    if (type == 1 && dsz >= 160) {                          /* INODE_ITEM */
        if ((le32(d + 52) & 0xF000) != 0x4000) return;
        if (w->ndm == w->dmcap) { w->dmcap = w->dmcap ? w->dmcap * 2 : 256; w->dm = xrealloc(w->dm, w->dmcap * sizeof *w->dm); }
        w->dm[w->ndm++] = (dmt_t){ obj, (int64_t)le64(d + 136) };
    } else if (type == 96 && dsz >= 30) {                   /* DIR_INDEX */
        uint64_t lo = le64(d); unsigned lt = d[8], nl = le16(d + 27), ft = d[29];
        if (30 + (size_t)nl > dsz || !nl) return;
        int sub = (lt == 132);
        if (!sub && lo > 0xFFFFFFFFull) return;
        uint32_t id = scan_add_n(w->s, (const char *)d + 30, nl, (uint32_t)obj, N_USED | ((sub || ft == 2) ? N_DIR : 0), 0);
        size_t k = id - w->base;
        if (k >= w->ccap) { size_t nc = w->ccap ? w->ccap * 2 : 1024; while (nc <= k) nc *= 2; w->cino = xrealloc(w->cino, nc * sizeof *w->cino); w->ccap = nc; }
        w->cino[k] = sub ? 0 : lo;
        if (sub) {
            queue_t *q = w->q;
            if (q->n == q->cap) { q->cap = q->cap ? q->cap * 2 : 64; q->a = xrealloc(q->a, q->cap * sizeof *q->a); }
            q->a[q->n++] = (qitem_t){ lo, id };
        }
    }
}

static int imap_cmp(const void *a, const void *b) {
    const imap_t *x = a, *y = b;
    return x->ino < y->ino ? -1 : x->ino > y->ino;
}
static int dmt_cmp(const void *a, const void *b) {
    const dmt_t *x = a, *y = b;
    return x->ino < y->ino ? -1 : x->ino > y->ino;
}

static void walk_subvol(bt_t *bt, scan_t *s, const sroot_t *sr, uint32_t anode, queue_t *q) {
    fsw_t w; memset(&w, 0, sizeof w);
    w.s = s; w.base = s->cnt; w.q = q;
    bt_walk(bt, sr->bytenr, cb_fs, &w, 0);
    size_t base = w.base, cnt = s->cnt;

    imap_t *im = xmalloc((cnt - base + 1) * sizeof *im);
    size_t nim = 0;
    im[nim++] = (imap_t){ sr->rootdir, anode };
    for (size_t i = base; i < cnt; i++)
        if ((s->n[i].flags & N_DIR) && w.cino[i - base]) im[nim++] = (imap_t){ w.cino[i - base], (uint32_t)i };
    qsort(im, nim, sizeof *im, imap_cmp);
    qsort(w.dm, w.ndm, sizeof *w.dm, dmt_cmp);

    for (size_t i = base; i < cnt; i++) {
        imap_t key = { s->n[i].parent, 0 };
        const imap_t *h = bsearch(&key, im, nim, sizeof *im, imap_cmp);
        s->n[i].parent = h ? h->node : 0xFFFFFFFFu;
        if ((s->n[i].flags & N_DIR) && w.cino[i - base]) {
            dmt_t dk = { w.cino[i - base], 0 };
            const dmt_t *m = bsearch(&dk, w.dm, w.ndm, sizeof *w.dm, dmt_cmp);
            if (m) s->n[i].mtime = m->mt;
        }
    }
    dmt_t rk = { sr->rootdir, 0 };
    const dmt_t *m = bsearch(&rk, w.dm, w.ndm, sizeof *w.dm, dmt_cmp);
    if (m) s->n[anode].mtime = m->mt;
    free(im); free(w.cino); free(w.dm);
}

int btrfs_scan(blk_t *b, scan_t *s) {
    uint8_t sb[4096];
    if (blk_read(b, 0x10000, sb, sizeof sb)) return 1;
    if (memcmp(sb + 0x40, "_BHRfS_M", 8)) return 1;

    bt_t bt; memset(&bt, 0, sizeof bt);
    bt.b = b;
    bt.nodesize = le32(sb + 0x94);
    bt.devid = le64(sb + 0xC9);
    if (bt.nodesize < 4096 || bt.nodesize > 65536 || (bt.nodesize & (bt.nodesize - 1))) return -1;
    uint32_t sca = le32(sb + 0xA0);
    if (sca > 2048) return -1;
    blk_set_chunk(b, 64 * 1024);

    const uint8_t *p = sb + 0x32B, *end = p + sca;
    while (p + 17 + 0x30 <= end) {
        size_t avail = (size_t)(end - p) - 17;
        unsigned ns = le16(p + 17 + 0x2C);
        ch_add(&bt.ch, bt.devid, le64(p + 9), p + 17, avail);
        p += 17 + 0x30 + 32 * (size_t)ns;
    }
    ch_sort(&bt.ch);

    chunks_t more = {0};
    chctx_t cc = { &bt, &more };
    bt_walk(&bt, le64(sb + 0x58), cb_chunk, &cc, 0);
    for (size_t i = 0; i < more.n; i++) {
        if (bt.ch.n == bt.ch.cap) { bt.ch.cap = bt.ch.cap ? bt.ch.cap * 2 : 64; bt.ch.a = xrealloc(bt.ch.a, bt.ch.cap * sizeof *bt.ch.a); }
        bt.ch.a[bt.ch.n++] = more.a[i];
    }
    free(more.a);
    ch_sort(&bt.ch);
    VLOG("  btrfs: nodesize %u, %zu chunks, %u device(s)\n", bt.nodesize, bt.ch.n, le32(sb + 0x88));

    sroots_t roots = {0};
    bt_walk(&bt, le64(sb + 0x50), cb_root, &roots, 0);
    qsort(roots.a, roots.n, sizeof *roots.a, sroot_cmp);
    int rc = 0;
    if (!roots.n) { fsl_warn("btrfs: root tree unreadable (striped RAID profile?)"); rc = -1; }

    if (!rc) {
        s->root = scan_add(s, "", 0, N_USED | N_DIR, 0);
        queue_t q = {0};
        q.a = xmalloc(16 * sizeof *q.a); q.cap = 16;
        q.a[q.n++] = (qitem_t){ 5, s->root };
        for (size_t qi = 0; qi < q.n && qi < 100000; qi++) {
            sroot_t key = { q.a[qi].id, 0, 0 };
            const sroot_t *sr = bsearch(&key, roots.a, roots.n, sizeof *roots.a, sroot_cmp);
            if (sr) walk_subvol(&bt, s, sr, q.a[qi].node, &q);
        }
        free(q.a);
        if (bt.unreadable) fsl_warn("btrfs: %d unreadable tree blocks (multi-device or damaged); result may be incomplete", bt.unreadable);
    }
    free(roots.a); free(bt.ch.a);
    return rc;
}
