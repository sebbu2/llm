/* ReFS 1.x and 3.x (checked on 1.2 and 3.2 images). Reverse-engineered format, following the public
 * libfsrefs documentation: volume header -> superblock (block 30) -> newest checkpoint -> object table ->
 * directory object trees (ministore B+-trees of 16 KiB pages). Directory entries are records whose key is
 * { u16 0x30, u16 kind (1 file, 2 directory), UTF-16LE name }.
 *
 * v3 pages are addressed through virtual cluster numbers; the container table (checkpoint reference 7) maps
 * them to physical clusters. How a virtual container number selects a table row is not documented, so the
 * candidate mappings are tried and the one whose page header carries the requested block number wins.
 * Not covered: ReFS 3.4+ layouts that differ from 3.2, damaged/unreadable volumes, file data. */
#include "fsl.h"

typedef struct { uint64_t id, start, size; } rcont_t;
typedef struct { uint64_t id; uint8_t ref[32]; } robj_t;

typedef struct {
    blk_t *b;
    int v3;
    uint64_t cl;                       /* cluster size in bytes */
    unsigned hdr;                      /* metadata page header size: 48 (v1) / 80 (v3) */
    rcont_t *cont; size_t ncont; unsigned cshift;
    robj_t *obj; size_t nobj, cobj;
    int bad;
} refs_t;

#define PAGE 16384

static int page_ok(const refs_t *r, const uint8_t *pg, uint64_t virt) {
    if (r->v3) return !memcmp(pg, "MSB+", 4) && le64(pg + 32) == virt;
    return le64(pg) == virt;
}

/* candidate physical first-cluster numbers for a virtual cluster number */
static size_t candidates(const refs_t *r, uint64_t virt, uint64_t out[8]) {
    size_t n = 0;
    out[n++] = virt;                                   /* container 0 / v1: identity */
    if (!r->v3 || !r->ncont) return n;
    uint64_t vc = virt >> r->cshift, mask = ((uint64_t)1 << r->cshift) - 1;
    uint64_t ids[3] = { vc, vc >= 2 ? vc - 2 : vc, vc >> 1 };
    for (int i = 0; i < 3; i++)
        for (size_t k = 0; k < r->ncont; k++)
            if (r->cont[k].id == ids[i] && n < 8) { out[n++] = r->cont[k].start + (virt & mask); break; }
    return n;
}

static int read_page(refs_t *r, const uint8_t *ref, uint8_t *pg) {
    if (!r->v3) {
        uint64_t b0 = le64(ref);
        if (blk_read(r->b, b0 * PAGE, pg, PAGE)) return -1;
        return page_ok(r, pg, b0) ? 0 : -1;
    }
    uint64_t bl[4]; int nz = 0, contiguous = 1;
    for (int i = 0; i < 4; i++) { bl[i] = le64(ref + 8 * i); if (bl[i]) nz++; }
    if (!bl[0]) return -1;
    for (int i = 1; i < 4; i++) if (bl[i] && bl[i] != bl[0] + (uint64_t)i) contiguous = 0;
    uint64_t cand[8];
    size_t nc = candidates(r, bl[0], cand);
    for (size_t c = 0; c < nc; c++) {
        int rc = 0;
        if (r->cl >= PAGE || nz == 1 || contiguous) rc = blk_read(r->b, cand[c] * r->cl, pg, PAGE);
        else for (int i = 0; i < 4 && !rc; i++) {
            if (!bl[i]) { rc = -1; break; }
            rc = blk_read(r->b, (cand[c] + (bl[i] - bl[0])) * r->cl, pg + (size_t)i * r->cl, (size_t)r->cl);
        }
        if (!rc && page_ok(r, pg, bl[0])) return 0;
    }
    return -1;
}

typedef int (*leaf_fn)(void *ctx, const uint8_t *key, unsigned ks, const uint8_t *val, unsigned vs);

static void tree_walk(refs_t *r, const uint8_t *ref, leaf_fn fn, void *ctx, int depth) {
    if (depth > 12) return;
    uint8_t *pg = xmalloc(PAGE);
    if (read_page(r, ref, pg)) { r->bad++; free(pg); return; }
    unsigned h = r->hdr;
    size_t nho = (size_t)h + le32(pg + h);
    if (nho + 32 > PAGE) { r->bad++; free(pg); return; }
    unsigned flags = pg[nho + 13];
    uint32_t roff = le32(pg + nho + 16), nrec = le32(pg + nho + 20);
    if (nrec > PAGE / 8) { r->bad++; free(pg); return; }
    for (uint32_t i = 0; i < nrec; i++) {
        size_t po = nho + roff + 4 * (size_t)i;
        if (po + 4 > PAGE) break;
        size_t rec = nho + (le32(pg + po) & 0xFFFF);
        if (rec + 12 > PAGE) continue;
        unsigned ko = le16(pg + rec + 4), ks = le16(pg + rec + 6), vo = le16(pg + rec + 10), vs = le16(pg + rec + 12);
        if (rec + ko + ks > PAGE || rec + vo + vs > PAGE) continue;
        if (flags & 1) tree_walk(r, pg + rec + vo, fn, ctx, depth + 1);     /* branch: the value is a block reference */
        else if (fn(ctx, pg + rec + ko, ks, pg + rec + vo, vs)) break;
    }
    free(pg);
}

/* ---- container table (v3) ---- */
static int cb_cont(void *c, const uint8_t *k, unsigned ks, const uint8_t *v, unsigned vs) {
    refs_t *r = c;
    if (ks < 8 || vs < 160) return 0;
    r->cont = xrealloc(r->cont, (r->ncont + 1) * sizeof *r->cont);
    r->cont[r->ncont++] = (rcont_t){ le64(k), le64(v + 144), le64(v + 152) };
    return 0;
}

/* ---- object table ---- */
static int cb_obj(void *c, const uint8_t *k, unsigned ks, const uint8_t *v, unsigned vs) {
    refs_t *r = c;
    unsigned off = r->v3 ? 32 : 0, need = r->v3 ? 64 : 8;
    if (ks < 16 || vs < off + need) return 0;
    if (r->nobj == r->cobj) { r->cobj = r->cobj ? r->cobj * 2 : 256; r->obj = xrealloc(r->obj, r->cobj * sizeof *r->obj); }
    robj_t *o = &r->obj[r->nobj++];
    o->id = le64(k + 8);
    memset(o->ref, 0, sizeof o->ref);
    memcpy(o->ref, v + off, need);
    return 0;
}
static int obj_cmp(const void *a, const void *b) {
    const robj_t *x = a, *y = b;
    return x->id < y->id ? -1 : x->id > y->id;
}

/* ---- directories ---- */
typedef struct { uint64_t id; uint32_t node; } rst_t;
typedef struct { scan_t *s; uint32_t node; rst_t **stk; size_t *sp, *cap; int v3; } rdir_t;

static int64_t ft2unix(uint64_t ft) {
    if (!ft) return 0;
    int64_t s = (int64_t)(ft / 10000000ull) - 11644473600ll;
    return s > 0 ? s : 0;
}

static int cb_dir(void *c, const uint8_t *k, unsigned ks, const uint8_t *v, unsigned vs) {
    rdir_t *d = c;
    if (ks < 6 || le16(k) != 0x30) return 0;
    unsigned kind = le16(k + 2);
    if (kind != 1 && kind != 2) return 0;
    size_t nch = (ks - 4) / 2;
    char *name = xmalloc(nch * 3 + 1);
    utf16le_to_utf8(k + 4, nch, name);
    int isdir = kind == 2;
    int64_t mt = (isdir && vs >= 32) ? ft2unix(le64(v + 24)) : 0;
    uint32_t id = scan_add(d->s, name, d->node, N_USED | (isdir ? N_DIR : 0), mt);
    free(name);
    if (isdir && vs >= 16) {
        if (*d->sp == *d->cap) { *d->cap *= 2; *d->stk = xrealloc(*d->stk, *d->cap * sizeof **d->stk); }
        (*d->stk)[(*d->sp)++] = (rst_t){ le64(v + (d->v3 ? 8 : 0)), id };   /* v1 stores the directory object id first */
    }
    return 0;
}

int refs_scan(blk_t *b, scan_t *s) {
    uint8_t h[512];
    if (blk_read(b, 0, h, sizeof h) || memcmp(h + 3, "ReFS", 4) || memcmp(h + 16, "FSRS", 4)) return 1;
    refs_t r; memset(&r, 0, sizeof r);
    r.b = b;
    unsigned major = h[40], minor = h[41];
    uint64_t bps = le32(h + 32), spc = le32(h + 36);
    if ((major != 1 && major != 3) || !bps || !spc) { fsl_warn("refs: unsupported version %u.%u", major, minor); return -1; }
    r.v3 = major == 3; r.cl = bps * spc; r.hdr = r.v3 ? 80 : 48;
    blk_set_chunk(b, 64 * 1024);

    /* superblock: block 30 (cluster units on v3, 16 KiB page units on v1) */
    uint8_t *sb = xmalloc(PAGE), *cp = xmalloc(PAGE), *best = xmalloc(PAGE);
    uint64_t sboff = 30 * (r.v3 ? r.cl : (uint64_t)PAGE);
    if (blk_read(b, sboff, sb, PAGE) || (r.v3 && memcmp(sb, "SUPB", 4))) {
        fsl_warn("refs: no superblock at block 30 (damaged volume or an unsupported layout)");
        free(sb); free(cp); free(best); return -1;
    }
    uint32_t cpo = le32(sb + r.hdr + 32), ncp = le32(sb + r.hdr + 36);
    uint64_t best_seq = 0; int have = 0;
    for (uint32_t i = 0; i < ncp && i < 4 && cpo + 8 * (size_t)(i + 1) <= PAGE; i++) {
        uint64_t blkno = le64(sb + cpo + 8 * i);
        if (blk_read(b, blkno * (r.v3 ? r.cl : (uint64_t)PAGE), cp, PAGE)) continue;
        if (r.v3 && memcmp(cp, "CHKP", 4)) continue;
        uint64_t seq = le64(cp + r.hdr + 16);
        if (!have || seq > best_seq) { best_seq = seq; memcpy(best, cp, PAGE); have = 1; }
    }
    free(sb); free(cp);
    int rc = 0;
    if (!have) { fsl_warn("refs: no valid checkpoint"); free(best); return -1; }
    unsigned noff_at = r.hdr + (r.v3 ? 64 : 40), offs_at = noff_at + 4, refsz = r.v3 ? 104 : 24;
    uint32_t nrefs = le32(best + noff_at);
    if (nrefs < 1 || nrefs > 32 || offs_at + 4 * (size_t)nrefs > PAGE) { fsl_warn("refs: unexpected checkpoint layout"); free(best); return -1; }
    uint32_t refoff[32];
    for (uint32_t i = 0; i < nrefs; i++) refoff[i] = le32(best + offs_at + 4 * i);
    VLOG("  ReFS %u.%u: cluster %llu B, checkpoint seq %llu, %u tree references\n", major, minor,
         (unsigned long long)r.cl, (unsigned long long)best_seq, nrefs);

    if (r.v3 && nrefs > 7 && refoff[7] + refsz <= PAGE) {                /* container table: virtual -> physical */
        tree_walk(&r, best + refoff[7], cb_cont, &r, 0);
        if (r.ncont && r.cont[0].size) { unsigned sh = 0; while (((uint64_t)1 << sh) < r.cont[0].size) sh++; r.cshift = sh; } else r.cshift = 14;
        VLOG("  ReFS: %zu containers of 2^%u clusters\n", r.ncont, r.cshift);
    }
    if (refoff[0] + refsz > PAGE) { free(best); return -1; }
    tree_walk(&r, best + refoff[0], cb_obj, &r, 0);                      /* object table */
    qsort(r.obj, r.nobj, sizeof *r.obj, obj_cmp);
    free(best);
    VLOG("  ReFS: %zu objects\n", r.nobj);

    robj_t key = { 0x600, {0} };                                         /* root directory object */
    if (!bsearch(&key, r.obj, r.nobj, sizeof *r.obj, obj_cmp)) {
        fsl_warn("refs: root directory object not found (%d unreadable pages)", r.bad);
        rc = -1;
    } else {
        s->root = scan_add(s, "", 0, N_USED | N_DIR, 0);
        size_t cap = 256, sp = 0;
        rst_t *stk = xmalloc(cap * sizeof *stk);
        stk[sp++] = (rst_t){ 0x600, s->root };
        while (sp && s->cnt < 0x7FFFFFFFu) {
            rst_t cur = stk[--sp];
            robj_t k2 = { cur.id, {0} };
            const robj_t *o = bsearch(&k2, r.obj, r.nobj, sizeof *r.obj, obj_cmp);
            if (!o) continue;
            rdir_t d = { s, cur.node, &stk, &sp, &cap, r.v3 };
            tree_walk(&r, o->ref, cb_dir, &d, 0);
        }
        free(stk);
        if (r.bad) fsl_warn("refs: %d unreadable metadata pages; result may be incomplete", r.bad);
    }
    free(r.cont); free(r.obj);
    return rc;
}
