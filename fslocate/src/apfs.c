/* APFS, written from Apple's "Apple File System Reference": container superblock (newest valid
 * checkpoint copy) -> container object map -> volume superblocks -> volume object map -> file-system
 * B-tree. Directory records give (parent inode, name, child inode). Current state only (snapshots are
 * ignored). Encrypted volumes cannot be read without their key and are skipped with a warning.
 * Multi-volume containers get one top-level directory per volume; a single volume is attached to the root. */
#include "fsl.h"

typedef struct { uint64_t oid, xid, paddr; } omrec_t;
typedef struct { omrec_t *a; size_t n, cap; } omap_t;
typedef struct { blk_t *b; uint32_t bs; int bad; } apfs_t;

typedef void (*kv_cb)(void *ctx, const uint8_t *key, unsigned klen, const uint8_t *val, unsigned vlen);

static int fletcher_ok(const uint8_t *b, size_t n) {
    uint64_t s1 = 0, s2 = 0;
    for (size_t i = 8; i + 4 <= n; i += 4) { s1 = (s1 + le32(b + i)) % 0xFFFFFFFFull; s2 = (s2 + s1) % 0xFFFFFFFFull; }
    uint64_t c1 = 0xFFFFFFFFull - ((s1 + s2) % 0xFFFFFFFFull);
    uint64_t c2 = 0xFFFFFFFFull - ((s1 + c1) % 0xFFFFFFFFull);
    return le64(b) == ((c2 << 32) | c1);
}

static int read_block(apfs_t *a, uint64_t paddr, uint8_t *buf) {
    return blk_read(a->b, paddr * a->bs, buf, a->bs);
}

static const omrec_t *omap_find(const omap_t *m, uint64_t oid, uint64_t xid) {
    size_t lo = 0, hi = m->n;                               /* last record with (oid, xid') and xid' <= xid */
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        if (m->a[mid].oid < oid || (m->a[mid].oid == oid && m->a[mid].xid <= xid)) lo = mid + 1; else hi = mid;
    }
    if (!lo) return NULL;
    return m->a[lo - 1].oid == oid ? &m->a[lo - 1] : NULL;
}

/* Walk every leaf record of a B-tree. `om` resolves virtual child oids (NULL: children are physical). */
static void tree_walk(apfs_t *a, uint64_t addr, const omap_t *om, uint64_t xid, unsigned ksz, unsigned vsz,
                      kv_cb cb, void *ctx, int depth) {
    if (depth > 16) return;
    uint32_t bs = a->bs;
    uint8_t *buf = xmalloc(bs);
    if (read_block(a, addr, buf)) { a->bad++; free(buf); return; }
    unsigned flags = le16(buf + 32), nkeys = le32(buf + 36);
    unsigned toff = le16(buf + 40), tlen = le16(buf + 42);
    int fixed = (flags & 4) != 0, leaf = (flags & 2) != 0, root = (flags & 1) != 0;
    if (root && depth == 0 && fixed) { ksz = le32(buf + bs - 40 + 8); vsz = le32(buf + bs - 40 + 12); }
    size_t key_area = 56 + (size_t)toff + tlen;
    size_t val_end = bs - (root ? 40 : 0);
    if (key_area > bs || nkeys > bs / 4) { a->bad++; free(buf); return; }
    for (unsigned i = 0; i < nkeys; i++) {
        unsigned ko, vo, klen, vlen;
        if (fixed) {
            size_t e = 56 + (size_t)toff + 4 * (size_t)i;
            if (e + 4 > bs) break;
            ko = le16(buf + e); vo = le16(buf + e + 2); klen = ksz; vlen = leaf ? vsz : 8;
        } else {
            size_t e = 56 + (size_t)toff + 8 * (size_t)i;
            if (e + 8 > bs) break;
            ko = le16(buf + e); klen = le16(buf + e + 2); vo = le16(buf + e + 4); vlen = le16(buf + e + 6);
        }
        if (vo == 0xFFFF) continue;                          /* ghost value */
        size_t kpos = key_area + ko;
        if (kpos + klen > bs || vo > val_end || val_end - vo + vlen > bs) continue;
        const uint8_t *val = buf + val_end - vo;
        if (leaf) { cb(ctx, buf + kpos, klen, val, vlen); continue; }
        uint64_t child = le64(val);
        if (om) { const omrec_t *r = omap_find(om, child, xid); if (!r) continue; child = r->paddr; }
        tree_walk(a, child, om, xid, ksz, vsz, cb, ctx, depth + 1);
    }
    free(buf);
}

static void cb_omap(void *c, const uint8_t *k, unsigned klen, const uint8_t *v, unsigned vlen) {
    omap_t *m = c;
    if (klen < 16 || vlen < 16 || (le32(v) & 1)) return;     /* OMAP_VAL_DELETED */
    if (m->n == m->cap) { m->cap = m->cap ? m->cap * 2 : 256; m->a = xrealloc(m->a, m->cap * sizeof *m->a); }
    m->a[m->n++] = (omrec_t){ le64(k), le64(k + 8), le64(v + 8) };
}
static int omrec_cmp(const void *a, const void *b) {
    const omrec_t *x = a, *y = b;
    if (x->oid != y->oid) return x->oid < y->oid ? -1 : 1;
    return x->xid < y->xid ? -1 : x->xid > y->xid;
}

static int load_omap(apfs_t *a, uint64_t omap_paddr, omap_t *m) {
    uint8_t *buf = xmalloc(a->bs);
    int rc = read_block(a, omap_paddr, buf);
    uint64_t tree = rc ? 0 : le64(buf + 48);
    free(buf);
    if (rc || !tree) return -1;
    memset(m, 0, sizeof *m);
    tree_walk(a, tree, NULL, 0, 16, 16, cb_omap, m, 0);
    qsort(m->a, m->n, sizeof *m->a, omrec_cmp);
    return m->n ? 0 : -1;
}

/* ---- file-system tree ---- */
typedef struct { uint64_t ino; uint32_t node; } imap_t;
typedef struct { uint64_t ino; int64_t mt; } dmt_t;
typedef struct {
    scan_t *s; size_t base;
    uint64_t *cino; size_t ccap;
    dmt_t *dm; size_t ndm, dmcap;
} fsw_t;

static void cb_fs(void *c, const uint8_t *k, unsigned klen, const uint8_t *v, unsigned vlen) {
    fsw_t *w = c;
    if (klen < 8) return;
    uint64_t hdr = le64(k), obj = hdr & 0x0FFFFFFFFFFFFFFFull;
    unsigned type = (unsigned)(hdr >> 60);
    if (obj > 0xFFFFFFFFull) return;
    if (type == 3 && vlen >= 84) {                           /* INODE: remember the mtime of directories */
        if ((le16(v + 80) & 0xF000) != 0x4000) return;
        if (w->ndm == w->dmcap) { w->dmcap = w->dmcap ? w->dmcap * 2 : 256; w->dm = xrealloc(w->dm, w->dmcap * sizeof *w->dm); }
        w->dm[w->ndm++] = (dmt_t){ obj, (int64_t)(le64(v + 24) / 1000000000ull) };
    } else if (type == 9 && vlen >= 18) {                    /* DIR_REC */
        const uint8_t *name; unsigned nl;
        unsigned hl = klen >= 12 ? (le32(k + 8) & 0x3FF) : 0;
        unsigned pl = klen >= 10 ? le16(k + 8) : 0;
        if (klen >= 12 && 12 + hl == klen) { name = k + 12; nl = hl; }          /* hashed key (case/normalization-insensitive volumes) */
        else if (klen >= 10 && 10 + pl == klen) { name = k + 10; nl = pl; }     /* plain key */
        else return;
        while (nl && name[nl - 1] == 0) nl--;                                    /* length includes the NUL */
        uint64_t child = le64(v);
        if (!nl || child > 0xFFFFFFFFull) return;
        int isdir = (le16(v + 16) & 0xF) == 4;
        if (obj == 1) return;                                /* volume-level entries "root" and "private-dir" (children of the fake inode 1) */
        if (isdir && obj == 2 && nl == 11 && !memcmp(name, "private-dir", 11)) return;     /* hard-link store, not a user directory */
        uint32_t id = scan_add_n(w->s, (const char *)name, nl, (uint32_t)obj, N_USED | (isdir ? N_DIR : 0), 0);
        size_t kx = id - w->base;
        if (kx >= w->ccap) { size_t nc = w->ccap ? w->ccap * 2 : 1024; while (nc <= kx) nc *= 2; w->cino = xrealloc(w->cino, nc * sizeof *w->cino); w->ccap = nc; }
        w->cino[kx] = child;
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

int apfs_scan(blk_t *b, scan_t *s) {
    uint8_t sb0[4096];
    if (blk_read(b, 0, sb0, sizeof sb0)) return 1;
    if (le32(sb0 + 32) != 0x4253584E) return 1;              /* 'NXSB' */
    apfs_t a; memset(&a, 0, sizeof a);
    a.b = b; a.bs = le32(sb0 + 36);
    if (a.bs < 4096 || a.bs > 65536 || (a.bs & (a.bs - 1))) return -1;
    blk_set_chunk(b, 64 * 1024);

    /* the newest valid container superblock lives in the checkpoint descriptor area */
    uint8_t *sb = xmalloc(a.bs), *tmp = xmalloc(a.bs);
    if (blk_read(b, 0, sb, a.bs)) { free(sb); free(tmp); return -1; }
    uint64_t best_xid = fletcher_ok(sb, a.bs) ? le64(sb + 16) : 0;
    uint64_t dbase = le64(sb0 + 112);
    uint32_t dblocks = le32(sb0 + 104) & 0x7FFFFFFFu;
    if (!(dbase >> 63) && dblocks < (1u << 20)) {
        for (uint32_t i = 0; i < dblocks; i++) {
            if (read_block(&a, dbase + i, tmp)) break;
            if ((le32(tmp + 24) & 0xFFFF) != 1 || le32(tmp + 32) != 0x4253584E || !fletcher_ok(tmp, a.bs)) continue;
            if (le64(tmp + 16) >= best_xid) { best_xid = le64(tmp + 16); memcpy(sb, tmp, a.bs); }
        }
    }
    uint64_t nx_xid = best_xid;
    omap_t com;
    if (load_omap(&a, le64(sb + 160), &com)) { fsl_warn("apfs: container object map unreadable"); free(sb); free(tmp); return -1; }
    VLOG("  APFS: block %u B, %llu blocks, checkpoint xid %llu, %zu omap records\n", a.bs,
         (unsigned long long)le64(sb + 40), (unsigned long long)nx_xid, com.n);

    /* collect usable volumes */
    struct { uint8_t *sb; omap_t om; char name[257]; } vol[100];
    int nvol = 0;
    unsigned maxfs = le32(sb + 180);
    if (maxfs > 100) maxfs = 100;
    for (unsigned i = 0; i < maxfs; i++) {
        uint64_t oid = le64(sb + 184 + 8 * i);
        if (!oid) continue;
        const omrec_t *r = omap_find(&com, oid, nx_xid);
        if (!r) continue;
        uint8_t *vs = xmalloc(a.bs);
        if (read_block(&a, r->paddr, vs) || le32(vs + 32) != 0x42535041) { free(vs); continue; }   /* 'APSB' */
        char nm[257]; memcpy(nm, vs + 704, 256); nm[256] = 0;
        if (!(le64(vs + 264) & 1)) { fsl_warn("apfs: volume '%s' is encrypted, skipped (the key is needed to read its metadata)", nm); free(vs); continue; }
        if (load_omap(&a, le64(vs + 128), &vol[nvol].om)) { free(vs); continue; }
        vol[nvol].sb = vs; strcpy(vol[nvol].name, nm);
        nvol++;
    }
    int rc = 0;
    if (!nvol) { fsl_warn("apfs: no readable (unencrypted) volume"); rc = -1; }
    else {
        s->root = scan_add(s, "", 0, N_USED | N_DIR, 0);
        for (int v = 0; v < nvol; v++) {
            uint32_t anode = s->root;
            if (nvol > 1) {
                char nm[300];
                snprintf(nm, sizeof nm, "%s", vol[v].name[0] ? vol[v].name : "volume");
                for (int u = 0; u < v; u++) if (!strcmp(nm, vol[u].name)) snprintf(nm, sizeof nm, "%s (%d)", vol[v].name, v + 1);
                anode = scan_add(s, nm, s->root, N_USED | N_DIR, 0);
            }
            uint64_t vxid = le64(vol[v].sb + 16);
            const omrec_t *rt = omap_find(&vol[v].om, le64(vol[v].sb + 136), vxid);
            if (!rt) continue;
            fsw_t w; memset(&w, 0, sizeof w);
            w.s = s; w.base = s->cnt;
            tree_walk(&a, rt->paddr, &vol[v].om, vxid, 0, 0, cb_fs, &w, 0);
            size_t base = w.base, cnt = s->cnt;
            imap_t *im = xmalloc((cnt - base + 1) * sizeof *im);
            size_t nim = 0;
            im[nim++] = (imap_t){ 2, anode };                /* root directory inode */
            for (size_t i = base; i < cnt; i++)
                if ((s->n[i].flags & N_DIR) && w.cino[i - base]) im[nim++] = (imap_t){ w.cino[i - base], (uint32_t)i };
            qsort(im, nim, sizeof *im, imap_cmp);
            qsort(w.dm, w.ndm, sizeof *w.dm, dmt_cmp);
            for (size_t i = base; i < cnt; i++) {
                imap_t key = { s->n[i].parent, 0 };
                const imap_t *h = bsearch(&key, im, nim, sizeof *im, imap_cmp);
                s->n[i].parent = h ? h->node : 0xFFFFFFFFu;
                if (s->n[i].flags & N_DIR) {
                    dmt_t dk = { w.cino[i - base], 0 };
                    const dmt_t *m = bsearch(&dk, w.dm, w.ndm, sizeof *w.dm, dmt_cmp);
                    if (m) s->n[i].mtime = m->mt;
                }
            }
            dmt_t rk = { 2, 0 };
            const dmt_t *m = bsearch(&rk, w.dm, w.ndm, sizeof *w.dm, dmt_cmp);
            if (m) s->n[anode].mtime = m->mt;
            free(im); free(w.cino); free(w.dm);
        }
        if (a.bad) fsl_warn("apfs: %d unreadable tree blocks; result may be incomplete", a.bad);
    }
    for (int v = 0; v < nvol; v++) { free(vol[v].sb); free(vol[v].om.a); }
    free(com.a); free(sb); free(tmp);
    return rc;
}
