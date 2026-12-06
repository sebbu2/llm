/* ZFS (OpenZFS / ZoL / ZEVO pools, little-endian): vdev labels -> best uberblock -> MOS -> dataset tree ->
 * ZPL directories (micro and fat ZAPs). Vdev types: single disk/file, mirror (first readable copy) and
 * RAIDZ1-3 without reconstruction (every member device must be given). Compression: off, lzjb, zle, lz4.
 * Checksums are not verified. Not supported: big-endian pools, encrypted datasets, gzip/zstd-compressed
 * metadata, gang blocks, snapshots (only the live datasets are listed). */
#include "fsl.h"

#define LABEL_START 0x400000ull          /* 4 MiB of labels and boot area before the first data block */

static uint32_t x32(const uint8_t *p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }
static uint64_t x64(const uint8_t *p) { return ((uint64_t)x32(p) << 32) | x32(p + 4); }

/* ------------------------------------------------------------ nvlist (XDR) */
typedef struct zv {
    int type;                            /* 0 leaf (disk/file), 1 mirror, 2 raidz, 3 root */
    uint64_t id, guid, nparity, ashift;
    int nch; struct zv *ch;
    blk_t *b;
} zv_t;

typedef void (*nv_cb)(void *ctx, const char *name, uint32_t type, uint32_t nelem, const uint8_t *val, const uint8_t *end);

/* walks the pairs of an nvlist body (after version+flags); returns the pointer after its terminator */
static const uint8_t *nv_pairs(const uint8_t *p, const uint8_t *end, nv_cb cb, void *ctx) {
    while (p + 8 <= end) {
        uint32_t esz = x32(p);
        if (esz == 0) return p + 8;
        if (esz < 20 || p + esz > end) return NULL;
        uint32_t nl = x32(p + 8);
        const uint8_t *q = p + 12;
        if (q + ((nl + 3) & ~3u) + 8 > p + esz) return NULL;
        char name[64]; snprintf(name, sizeof name, "%.*s", (int)(nl < 63 ? nl : 63), (const char *)q);
        q += (nl + 3) & ~3u;
        cb(ctx, name, x32(q), x32(q + 4), q + 8, p + esz);
        p += esz;
    }
    return NULL;
}

typedef struct { char name[128]; uint64_t txg, guid, pool_guid; const uint8_t *vt, *vt_end; } label_t;

static void cb_label(void *c, const char *nm, uint32_t type, uint32_t n, const uint8_t *v, const uint8_t *end) {
    label_t *l = c;
    if (type == 8 && !strcmp(nm, "txg")) l->txg = x64(v);
    else if (type == 8 && !strcmp(nm, "guid")) l->guid = x64(v);
    else if (type == 8 && !strcmp(nm, "pool_guid")) l->pool_guid = x64(v);
    else if (type == 9 && !strcmp(nm, "name")) snprintf(l->name, sizeof l->name, "%.*s", (int)x32(v), (const char *)v + 4);
    else if (type == 19 && !strcmp(nm, "vdev_tree")) { l->vt = v; l->vt_end = end; }
}

typedef struct { zv_t *v; } vctx_t;
static void parse_vdev(const uint8_t *body, const uint8_t *end, zv_t *v);

static void cb_vdev(void *c, const char *nm, uint32_t type, uint32_t n, const uint8_t *val, const uint8_t *end) {
    zv_t *v = ((vctx_t *)c)->v;
    if (type == 9 && !strcmp(nm, "type")) {
        uint32_t L = x32(val); const char *s = (const char *)val + 4;
        v->type = (L == 4 && !strncmp(s, "root", 4)) ? 3 : (L >= 6 && !strncmp(s, "mirror", 6)) ? 1 : (L >= 5 && !strncmp(s, "raidz", 5)) ? 2 : 0;
    } else if (type == 8) {
        uint64_t x = x64(val);
        if (!strcmp(nm, "id")) v->id = x; else if (!strcmp(nm, "guid")) v->guid = x;
        else if (!strcmp(nm, "nparity")) v->nparity = x; else if (!strcmp(nm, "ashift")) v->ashift = x;
    } else if (type == 20 && !strcmp(nm, "children") && n && n < 256) {
        v->ch = xcalloc(n, sizeof *v->ch); v->nch = (int)n;
        const uint8_t *p = val;
        for (uint32_t i = 0; i < n && p + 8 < end; i++) {
            parse_vdev(p + 8, end, &v->ch[i]);              /* skip the nested list's version + flags */
            /* advance past this nested list: walk it once more to find its end */
            const uint8_t *q = p + 8;
            while (q + 8 <= end && x32(q) != 0) q += x32(q);
            p = q + 8;
        }
    }
}
static void parse_vdev(const uint8_t *body, const uint8_t *end, zv_t *v) {
    vctx_t c = { v };
    nv_pairs(body, end, cb_vdev, &c);
}

static void zv_free(zv_t *v) { for (int i = 0; i < v->nch; i++) zv_free(&v->ch[i]); free(v->ch); }

/* label 0 of a device: returns 0 and fills l (pointers into buf) */
static int read_label(blk_t *b, uint8_t *buf /* 112 KiB */, label_t *l) {
    if (blk_read(b, 16384, buf, 114688)) return -1;
    if (buf[0] != 1 || x32(buf + 4) != 0) return -1;         /* XDR-encoded nvlist, version 0 */
    memset(l, 0, sizeof *l);
    if (!nv_pairs(buf + 12, buf + 114688, cb_label, l) || !l->vt) return -1;
    return 0;
}

/* ------------------------------------------------------- reading blocks */
typedef struct { zv_t root; zv_t **top; int ntop; } zpool_t;

static int zv_read(zv_t *t, uint64_t off, size_t size, uint8_t *dst) {
    if (t->type == 0) return t->b ? blk_read(t->b, LABEL_START + off, dst, size) : -1;
    if (t->type == 1) {
        for (int i = 0; i < t->nch; i++) if (t->ch[i].b && !blk_read(t->ch[i].b, LABEL_START + off, dst, size)) return 0;
        return -1;
    }
    if (t->type != 2 || t->nch < 2) return -1;
    unsigned dcols = (unsigned)t->nch, np = (unsigned)t->nparity, ashift = (unsigned)t->ashift;
    if (np < 1 || np >= dcols || ashift < 9 || ashift > 16) return -1;
    uint64_t b = off >> ashift, s = size >> ashift;
    unsigned f = (unsigned)(b % dcols);
    uint64_t o = (b / dcols) << ashift;
    uint64_t q = s / (dcols - np), r = s - q * (dcols - np);
    unsigned bc = r ? (unsigned)(r + np) : 0;
    unsigned acols = q == 0 ? bc : dcols;
    unsigned dev[16]; uint64_t coff[16], csz[16];
    if (acols > 16 || acols <= np) return -1;
    for (unsigned c = 0; c < acols; c++) {
        unsigned col = f + c; uint64_t co = o;
        if (col >= dcols) { col -= dcols; co += 1ull << ashift; }
        dev[c] = col; coff[c] = co; csz[c] = (q + (c < bc)) << ashift;
    }
    if (np == 1 && (off & (1ull << 20))) {                    /* RAIDZ1 parity rotation quirk */
        unsigned d = dev[0]; uint64_t co = coff[0];
        dev[0] = dev[1]; coff[0] = coff[1]; dev[1] = d; coff[1] = co;
    }
    size_t pos = 0;
    for (unsigned c = np; c < acols; c++) {                   /* data columns, in order */
        if (!t->ch[dev[c]].b || pos + csz[c] > size) return -1;
        if (blk_read(t->ch[dev[c]].b, LABEL_START + coff[c], dst + pos, (size_t)csz[c])) return -1;
        pos += (size_t)csz[c];
    }
    return pos == size ? 0 : -1;
}

static int lzjb(const uint8_t *s, size_t sl, uint8_t *d, size_t dl) {
    const uint8_t *se = s + sl; uint8_t *d0 = d, *de = d + dl;
    unsigned copymask = 1 << 7, copy = 0;
    while (d < de) {
        if ((copymask <<= 1) == (1 << 8)) { if (s >= se) return -1; copymask = 1; copy = *s++; }
        if (copy & copymask) {
            if (s + 2 > se) return -1;
            int mlen = (s[0] >> 2) + 3;
            unsigned offset = ((s[0] << 8) | s[1]) & 0x3FF;
            s += 2;
            if (offset == 0 || offset > (size_t)(d - d0)) return -1;
            const uint8_t *cpy = d - offset;
            while (--mlen >= 0 && d < de) *d++ = *cpy++;
        } else { if (s >= se) return -1; *d++ = *s++; }
    }
    return 0;
}

static int zle(const uint8_t *s, size_t sl, uint8_t *d, size_t dl) {
    const uint8_t *se = s + sl; uint8_t *de = d + dl;
    while (s < se && d < de) {
        int len = *s++;
        if (len <= 63) { while (len-- >= 0 && d < de && s < se) *d++ = *s++; }
        else { len -= 63; while (len-- > 0 && d < de) *d++ = 0; }
    }
    return 0;
}

static int lz4_block(const uint8_t *s, size_t sl, uint8_t *d, size_t dl) {
    const uint8_t *se = s + sl; uint8_t *d0 = d, *de = d + dl;
    while (s < se) {
        unsigned tok = *s++;
        size_t lit = tok >> 4;
        if (lit == 15) { unsigned c; do { if (s >= se) return -1; c = *s++; lit += c; } while (c == 255); }
        if (lit > (size_t)(se - s) || lit > (size_t)(de - d)) return -1;
        memcpy(d, s, lit); d += lit; s += lit;
        if (s >= se) break;
        if (s + 2 > se) return -1;
        size_t off = s[0] | (s[1] << 8); s += 2;
        size_t ml = tok & 15;
        if (ml == 15) { unsigned c; do { if (s >= se) return -1; c = *s++; ml += c; } while (c == 255); }
        ml += 4;
        if (off == 0 || off > (size_t)(d - d0) || ml > (size_t)(de - d)) return -1;
        for (size_t i = 0; i < ml; i++, d++) *d = *(d - off);
    }
    return d == de ? 0 : -1;
}

static int zdecomp(unsigned comp, const uint8_t *src, size_t sl, uint8_t *dst, size_t dl) {
    switch (comp) {
    case 2: memcpy(dst, src, sl < dl ? sl : dl); if (sl < dl) memset(dst + sl, 0, dl - sl); return 0;   /* off */
    case 4: memset(dst, 0, dl); return 0;                                                               /* empty */
    case 3: return lzjb(src, sl, dst, dl);
    case 14: return zle(src, sl, dst, dl);
    case 15: {                                                         /* lz4: 4-byte big-endian length, then the block */
        if (sl < 4) return -1;
        size_t n = x32(src);
        if (n > sl - 4) return -1;
        return lz4_block(src + 4, n, dst, dl);
    }
    }
    return -1;                                                          /* gzip, zstd, ... */
}

static size_t bp_lsize(const uint8_t *bp) {
    uint64_t prop = le64(bp + 48);
    return ((prop >> 39) & 1) ? (size_t)((prop & 0x1FFFFFF) + 1) : (size_t)(((prop & 0xFFFF) + 1) << 9);
}
static int bp_is_hole(const uint8_t *bp) { return !le64(bp) && !le64(bp + 8) && !le64(bp + 16) && !le64(bp + 24); }

/* dst must hold bp_lsize(bp) bytes */
static int zread_bp(zpool_t *zp, const uint8_t *bp, uint8_t *dst) {
    uint64_t prop = le64(bp + 48);
    size_t lsize = bp_lsize(bp);
    unsigned comp = (unsigned)((prop >> 32) & 0x7F);
    if (!(prop >> 63)) return -1;                                       /* big-endian block */
    if ((prop >> 39) & 1) {                                             /* embedded: payload lives in the pointer itself */
        size_t psize = (size_t)(((prop >> 25) & 0x7F) + 1);
        uint8_t pay[112]; size_t n = 0;
        for (int w = 0; w < 16 && n < 112; w++) { if (w == 6 || w == 10) continue; memcpy(pay + n, bp + 8 * w, 8); n += 8; }
        if (comp == 2) { memcpy(dst, pay, lsize < psize ? lsize : psize); return 0; }
        return zdecomp(comp, pay, psize, dst, lsize);
    }
    if (bp_is_hole(bp)) { memset(dst, 0, lsize); return 0; }
    size_t psize = (size_t)(((prop >> 16) & 0xFFFF) + 1) << 9;
    uint8_t *tmp = xmalloc(psize);
    int rc = -1;
    for (int i = 0; i < 3 && rc; i++) {
        uint64_t w0 = le64(bp + 16 * i), w1 = le64(bp + 16 * i + 8);
        if (!w0 && !w1) continue;
        if (w1 >> 63) continue;                                         /* gang block: not supported */
        unsigned vd = (unsigned)(w0 >> 32);
        if (vd >= (unsigned)zp->ntop) continue;
        if (zv_read(zp->top[vd], (w1 & 0x7FFFFFFFFFFFFFFFull) << 9, psize, tmp)) continue;
        rc = (comp == 2 || psize == lsize) ? zdecomp(2, tmp, psize, dst, lsize) : zdecomp(comp, tmp, psize, dst, lsize);   /* equal sizes: stored raw */
    }
    free(tmp);
    return rc;
}

/* -------------------------------------------------------- objsets, dnodes */
typedef struct { zpool_t *zp; uint8_t phys[1024]; uint8_t *md; uint64_t mdblk; int mdvalid; } zos_t;

static int dn_block(zpool_t *zp, const uint8_t *dn, uint64_t blkid, uint8_t *dst) {
    unsigned nl = dn[2], nbp = dn[3], ibs = 1u << dn[1];
    if (!nl || !nbp || ibs < 512 || ibs > (1u << 20)) return -1;
    unsigned epbs = dn[1] - 7;                                          /* log2(entries per indirect block) */
    unsigned level = nl - 1;
    uint64_t top = blkid >> (epbs * level);
    if (top >= nbp) return -1;
    const uint8_t *bp = dn + 64 + 128 * top;
    uint8_t *ind = NULL;
    size_t dbs = (size_t)le16(dn + 8) << 9;
    while (level > 0) {
        if (bp_is_hole(bp)) { free(ind); memset(dst, 0, dbs); return 0; }
        size_t ls = bp_lsize(bp);
        uint8_t *nb = xmalloc(ls);
        if (zread_bp(zp, bp, nb)) { free(nb); free(ind); return -1; }
        free(ind); ind = nb;
        unsigned idx = (unsigned)((blkid >> (epbs * (level - 1))) & ((1u << epbs) - 1));
        if ((size_t)(idx + 1) * 128 > ls) { free(ind); return -1; }
        bp = ind + 128 * (size_t)idx;
        level--;
    }
    int rc;
    if (bp_is_hole(bp)) { memset(dst, 0, dbs); rc = 0; }
    else rc = zread_bp(zp, bp, dst);
    free(ind);
    return rc;
}

/* the whole object content (small objects: directories, ZAPs) */
static int dn_read_all(zpool_t *zp, const uint8_t *dn, uint8_t **out, size_t *len) {
    size_t dbs = (size_t)le16(dn + 8) << 9;
    uint64_t nblk = le64(dn + 16) + 1;
    if (!dbs || nblk * dbs > (512u << 20)) return -1;
    uint8_t *buf = xmalloc((size_t)(nblk * dbs));
    for (uint64_t i = 0; i < nblk; i++) if (dn_block(zp, dn, i, buf + i * dbs)) { free(buf); return -1; }
    *out = buf; *len = (size_t)(nblk * dbs);
    return 0;
}

static int os_open(zpool_t *zp, const uint8_t *bp, zos_t *os) {
    memset(os, 0, sizeof *os);
    os->zp = zp;
    size_t ls = bp_lsize(bp);
    uint8_t *buf = xmalloc(ls < 1024 ? 1024 : ls);
    if (zread_bp(zp, bp, buf)) { free(buf); return -1; }
    memcpy(os->phys, buf, 1024);
    free(buf);
    return 0;
}

static int os_dnode(zos_t *os, uint64_t obj, uint8_t out[512]) {
    const uint8_t *md = os->phys;                                       /* the metadnode is the first 512 bytes */
    size_t dbs = (size_t)le16(md + 8) << 9;
    if (!dbs) return -1;
    uint64_t per = dbs / 512, blk = obj / per;
    if (!os->mdvalid || os->mdblk != blk) {
        if (!os->md) os->md = xmalloc(dbs);
        if (dn_block(os->zp, md, blk, os->md)) return -1;
        os->mdblk = blk; os->mdvalid = 1;
    }
    memcpy(out, os->md + (obj % per) * 512, 512);
    return 0;
}
static void os_close(zos_t *os) { free(os->md); }

/* ------------------------------------------------------------------ ZAP */
typedef void (*zap_cb)(void *ctx, const char *name, uint64_t value);

static void zap_walk(const uint8_t *buf, size_t len, size_t bs, zap_cb cb, void *ctx) {
    if (len < bs || bs < 512) return;
    uint64_t bt = le64(buf);
    if (bt == 0x8000000000000003ull) {                                  /* micro ZAP */
        for (size_t o = 64; o + 64 <= bs; o += 64) {
            if (!buf[o + 14]) continue;
            char nm[51]; memcpy(nm, buf + o + 14, 50); nm[50] = 0;
            cb(ctx, nm, le64(buf + o));
        }
        return;
    }
    for (size_t blk = 0; (blk + 1) * bs <= len; blk++) {                /* fat ZAP: every leaf block */
        const uint8_t *l = buf + blk * bs;
        if (le64(l) != 0x8000000000000000ull || le32(l + 24) != 0x2AB1EAFu) continue;
        size_t nh = bs / 32, chunks0 = 48 + 2 * nh;
        size_t nch = (bs - chunks0) / 24;
        for (size_t c = 0; c < nch; c++) {
            const uint8_t *e = l + chunks0 + 24 * c;
            if (e[0] != 252) continue;
            unsigned nlen = le16(e + 6), vint = e[1], vnum = le16(e + 10);
            unsigned nc = le16(e + 4), vc = le16(e + 8);
            char name[256]; size_t k = 0;
            for (unsigned g = 0; nc < nch && k < nlen && g < nch; g++) {
                const uint8_t *a = l + chunks0 + 24 * (size_t)nc;
                if (a[0] != 251) break;
                for (int i = 0; i < 21 && k < nlen && k < sizeof name - 1; i++) name[k++] = (char)a[1 + i];
                nc = le16(a + 22);
            }
            while (k && name[k - 1] == 0) k--;
            name[k] = 0;
            uint64_t v = 0; size_t vb = (size_t)vint * vnum, got = 0;
            for (unsigned g = 0; vc < nch && got < vb && g < nch; g++) {
                const uint8_t *a = l + chunks0 + 24 * (size_t)vc;
                if (a[0] != 251) break;
                for (int i = 0; i < 21 && got < vb; i++, got++) if (got < 8) v = (v << 8) | a[1 + i];   /* big-endian integers */
                vc = le16(a + 22);
            }
            if (k) cb(ctx, name, vint >= 8 ? v : (got ? v >> (8 * (8 - (got < 8 ? got : 8))) : 0));
        }
    }
}

typedef struct { const char *want; uint64_t val; int found; } zfind_t;
static void cb_find(void *c, const char *nm, uint64_t v) { zfind_t *f = c; if (!strcmp(nm, f->want)) { f->val = v; f->found = 1; } }

static int zap_lookup(zpool_t *zp, const uint8_t *dn, const char *name, uint64_t *val) {
    uint8_t *buf; size_t len;
    if (dn_read_all(zp, dn, &buf, &len)) return -1;
    zfind_t f = { name, 0, 0 };
    zap_walk(buf, len, (size_t)le16(dn + 8) << 9, cb_find, &f);
    free(buf);
    if (!f.found) return -1;
    *val = f.val;
    return 0;
}

/* ------------------------------------------------------------------ ZPL */
typedef struct { uint64_t obj; uint32_t node; } zst_t;
typedef struct { scan_t *s; uint32_t node; zst_t **stk; size_t *sp, *cap; } zdir_t;

static void cb_dirent(void *c, const char *nm, uint64_t v) {
    zdir_t *d = c;
    unsigned type = (unsigned)(v >> 60) & 0xF;
    uint64_t obj = v & 0xFFFFFFFFFFFFull;
    int isdir = type == 4;
    uint32_t id = scan_add(d->s, nm, d->node, N_USED | (isdir ? N_DIR : 0), 0);
    if (isdir) {
        if (*d->sp == *d->cap) { *d->cap *= 2; *d->stk = xrealloc(*d->stk, *d->cap * sizeof **d->stk); }
        (*d->stk)[(*d->sp)++] = (zst_t){ obj, id };
    }
}

static int scan_zpl(zpool_t *zp, const uint8_t *ds_bp, scan_t *s, uint32_t attach) {
    zos_t os;
    if (os_open(zp, ds_bp, &os)) { VLOG("    objset unreadable (comp=%u lsize=%zu)\n", (unsigned)((le64(ds_bp + 48) >> 32) & 0x7F), bp_lsize(ds_bp)); return -1; }
    if (le64(os.phys + 704) != 2) { os_close(&os); return 1; }          /* not a ZPL filesystem (zvol, ...) */
    uint8_t dn[512]; uint64_t root;
    if (os_dnode(&os, 1, dn) || zap_lookup(zp, dn, "ROOT", &root)) { VLOG("    master node/ROOT lookup failed\n"); os_close(&os); return -1; }
    size_t cap = 256, sp = 0;
    zst_t *stk = xmalloc(cap * sizeof *stk);
    stk[sp++] = (zst_t){ root & 0xFFFFFFFFFFFFull, attach };
    while (sp && s->cnt < 0x7FFFFFFFu) {
        zst_t cur = stk[--sp];
        if (os_dnode(&os, cur.obj, dn)) continue;
        uint8_t *buf; size_t len;
        if (dn_read_all(zp, dn, &buf, &len)) continue;
        zdir_t d = { s, cur.node, &stk, &sp, &cap };
        zap_walk(buf, len, (size_t)le16(dn + 8) << 9, cb_dirent, &d);
        free(buf);
    }
    free(stk);
    os_close(&os);
    return 0;
}

/* ------------------------------------------------------------------ DSL */
typedef struct { zpool_t *zp; zos_t *mos; scan_t *s; int rc, nds; } dsl_t;
typedef struct { uint64_t kids[64]; char names[64][64]; int n; } kids_t;
static void cb_kids(void *c, const char *nm, uint64_t v) {
    kids_t *k = c;
    if (k->n < 64 && nm[0] != '$' && nm[0] != '%') { snprintf(k->names[k->n], 64, "%s", nm); k->kids[k->n++] = v; }
}

static void scan_dsldir(dsl_t *d, uint64_t dir_obj, uint32_t attach, int depth) {
    if (depth > 8) return;
    uint8_t dn[512];
    if (os_dnode(d->mos, dir_obj, dn) || dn[4] != 12) return;                       /* DMU_OT_DSL_DIR */
    const uint8_t *bonus = dn + 64 + 128 * dn[3];
    uint64_t head = le64(bonus + 8), kidzap = le64(bonus + 32);
    uint8_t hd[512];
    size_t from = d->s->cnt;                                  /* nodes added by this dataset start here */
    if (head && !os_dnode(d->mos, head, hd) && hd[4] == 16) {                       /* DMU_OT_DSL_DATASET */
        const uint8_t *dsb = hd + 64 + 128 * hd[3];
        int r = scan_zpl(d->zp, dsb + 128, d->s, attach);
        VLOG("  ZFS dataset (dsl_dir %llu, head %llu): scan_zpl -> %d\n", (unsigned long long)dir_obj, (unsigned long long)head, r);
        if (r == 0) d->nds++;
    }
    if (kidzap && !os_dnode(d->mos, kidzap, dn)) {
        uint8_t *buf; size_t len;
        if (!dn_read_all(d->zp, dn, &buf, &len)) {
            kids_t k; k.n = 0;
            zap_walk(buf, len, (size_t)le16(dn + 8) << 9, cb_kids, &k);
            free(buf);
            for (int i = 0; i < k.n; i++) {
                /* a child dataset mounts over the (empty) directory of the same name in its parent */
                uint32_t n = 0xFFFFFFFFu;
                for (size_t j = from; j < d->s->cnt; j++)
                    if (d->s->n[j].parent == attach && (d->s->n[j].flags & N_DIR) && d->s->n[j].name && !strcmp(d->s->n[j].name, k.names[i])) { n = (uint32_t)j; break; }
                if (n == 0xFFFFFFFFu) n = scan_add(d->s, k.names[i], attach, N_USED | N_DIR, 0);
                scan_dsldir(d, k.kids[i], n, depth + 1);
            }
        }
    }
}

int zfs_scan_devs(blk_t **devs, size_t nd, scan_t *s) {
    uint8_t *lb = xmalloc(114688);
    label_t lab0; int have = 0;
    zpool_t zp; memset(&zp, 0, sizeof zp);
    for (size_t i = 0; i < nd && !have; i++) {
        if (read_label(devs[i], lb, &lab0) == 0) { have = 1; }
    }
    if (!have) { free(lb); return 1; }
    /* every device label describes its own top-level vdev: take the union (stripes have several) */
    char poolname[128]; snprintf(poolname, sizeof poolname, "%s", lab0.name);
    uint64_t best_txg = 0; uint8_t ub[1024]; int have_ub = 0;
    int missing = 0;
    zv_t *root = &zp.root;
    root->type = 3;
    for (size_t i = 0; i < nd; i++) {
        label_t l;
        if (read_label(devs[i], lb, &l) || l.pool_guid != lab0.pool_guid) continue;
        zv_t tmpv; memset(&tmpv, 0, sizeof tmpv);
        parse_vdev(l.vt + 8, l.vt_end, &tmpv);
        int dup = 0;
        for (int t = 0; t < root->nch; t++) dup |= root->ch[t].id == tmpv.id;
        if (dup) { zv_free(&tmpv); continue; }
        root->ch = xrealloc(root->ch, (size_t)(root->nch + 1) * sizeof *root->ch);
        root->ch[root->nch++] = tmpv;
    }
    zp.ntop = root->nch; zp.top = xcalloc((size_t)zp.ntop, sizeof *zp.top);
    for (int i = 0; i < root->nch; i++) zp.top[root->ch[i].id < (uint64_t)zp.ntop ? root->ch[i].id : (uint64_t)i] = &root->ch[i];
    /* attach every given device to its leaf by guid, and read its uberblocks */
    for (size_t i = 0; i < nd; i++) {
        label_t l;
        if (read_label(devs[i], lb, &l)) continue;
        if (l.pool_guid != lab0.pool_guid) continue;
        for (int t = 0; t < root->nch; t++) {
            zv_t *top = &root->ch[t];
            if (top->type == 0 && top->guid == l.guid) top->b = devs[i];
            for (int c = 0; c < top->nch; c++) if (top->ch[c].guid == l.guid) top->ch[c].b = devs[i];
        }
        unsigned ash = 9;
        { for (int t = 0; t < root->nch; t++) if (root->ch[t].ashift) { ash = (unsigned)root->ch[t].ashift; break; } }
        size_t ubsz = 1u << (ash > 10 ? ash : 10);
        uint8_t *ring = xmalloc(131072);
        if (!blk_read(devs[i], 131072, ring, 131072)) {
            for (size_t o = 0; o + ubsz <= 131072; o += ubsz) {
                uint64_t magic = le64(ring + o), txg = le64(ring + o + 16);
                if (magic == 0x00bab10cull && txg >= best_txg && !bp_is_hole(ring + o + 40)) { best_txg = txg; memcpy(ub, ring + o, 1024 < ubsz ? 1024 : ubsz); have_ub = 1; }
                else if (magic == 0x0cb1ba0000000000ull) { fsl_warn("zfs: big-endian pool, not supported"); free(ring); free(lb); zv_free(&zp.root); free(zp.top); return -1; }
            }
        }
        free(ring);
    }
    for (int t = 0; t < root->nch; t++) {
        zv_t *top = &root->ch[t];
        if (top->type == 0 && !top->b) missing++;
        for (int c = 0; c < top->nch; c++) if (!top->ch[c].b && top->type == 2) missing++;
        if (top->type == 1) { int any = 0; for (int c = 0; c < top->nch; c++) any |= top->ch[c].b != NULL; if (!any) missing++; }
    }
    int rc = 0;
    if (!have_ub) { fsl_warn("zfs: no valid uberblock"); rc = -1; }
    else if (missing) { fsl_warn("zfs: pool '%s' needs all of its member devices (give them as -d dev1,dev2,...:MOUNT)", poolname); rc = -1; }
    else {
        VLOG("  ZFS: pool '%s', txg %llu, %d top-level vdev(s)\n", poolname, (unsigned long long)best_txg, root->nch);
        zos_t mos;
        if (os_open(&zp, ub + 40, &mos)) { fsl_warn("zfs: cannot read the MOS (unsupported compression/checksum layout?)"); rc = -1; }
        else {
            uint8_t dn[512]; uint64_t rootds;
            if (os_dnode(&mos, 1, dn) || zap_lookup(&zp, dn, "root_dataset", &rootds)) { fsl_warn("zfs: root dataset not found"); rc = -1; }
            else {
                s->root = scan_add(s, "", 0, N_USED | N_DIR, 0);
                dsl_t d = { &zp, &mos, s, 0, 0 };
                scan_dsldir(&d, rootds, s->root, 0);
                if (!d.nds) { fsl_warn("zfs: no readable filesystem dataset (encrypted or unsupported compression?)"); rc = -1; }
            }
            os_close(&mos);
        }
    }
    zv_free(&zp.root); free(zp.top); free(lb);
    return rc;
}

int zfs_scan(blk_t *b, scan_t *s) { return zfs_scan_devs(&b, 1, s); }
