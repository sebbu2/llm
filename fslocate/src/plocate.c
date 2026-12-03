/* Native plocate.db (header version 1 / max_version 2) reader and writer.
 *
 * Layout written, in this order (all integers little-endian):
 *   112-byte header | zstd-compressed filename blocks | u64 block offsets (+1 sentinel)
 *   | trigram hash table | posting lists | conf block (our list of covered mounts)
 * Files are grouped in blocks (default 32 paths, NUL-separated, one zstd frame per block).
 * A block's number is its "docid"; the posting list of a trigram holds the docids of
 * the blocks that contain it: first docid as a base value, then delta-1 values in
 * PFor blocks of 128 (interleaved for full blocks). The hash table is a Robin Hood
 * table keyed by a CRC32C-like hash of the trigram.
 *
 * Posting lists use only the plain FOR and CONSTANT block types of the format (no
 * exception coding): a little larger than plocate-build's output, always valid.
 * Needs libzstd; without it plocate_read/plocate_write return -3. */
#include "fsl.h"

#ifndef FSL_HAVE_ZSTD
int plocate_available(void) { return 0; }
void plocate_describe(char *buf, size_t n) { snprintf(buf, n, "not available (built without libzstd)"); }
int plocate_write(const char *file, db_t *db, int block_size) { (void)file; (void)db; (void)block_size; return -3; }
int plocate_read(const char *file, db_t *db) { (void)file; (void)db; return -3; }
#else
#include <zstd.h>

int plocate_available(void) { return 1; }
void plocate_describe(char *buf, size_t n) { snprintf(buf, n, "native read/write (libzstd %s)", ZSTD_versionString()); }

#define HDR_SIZE 112
#define NUM_OVERFLOW 16
#define CONF_VAR "fslocate_mounts"

static void put32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }
static void put64(uint8_t *p, uint64_t v) { put32(p, (uint32_t)v); put32(p + 4, (uint32_t)(v >> 32)); }

/* ------------------------------------------------------------- hashing */
static uint32_t hash_trigram(uint32_t trgm, uint32_t ht_size) {
    uint32_t crc = trgm;
    for (int i = 0; i < 32; i++) {
        int bit = (crc & 0x80000000u) != 0;
        crc <<= 1;
        if (bit) crc ^= 0x1edc6f41u;
    }
    return crc % ht_size;
}

static int is_prime(uint32_t x) {            /* same quirks as the reference, so tiny tables match */
    if ((x % 2) == 0 || (x % 3) == 0) return 0;
    for (uint64_t f = 5; f * f <= x; f++) if (x % f == 0) return 0;
    return 1;
}
static uint32_t next_prime(uint32_t x) {
    if ((x % 2) == 0) x++;
    while (!is_prime(x)) x += 2;
    return x;
}

/* ------------------------------------------------------- PFor encoding */
static unsigned num_bits(uint32_t x) { unsigned n = 0; while (x) { n++; x >>= 1; } return n; }

static size_t write_baseval(uint32_t in, uint8_t *out) {
    if (in < 128) { out[0] = (uint8_t)in; return 1; }
    if (in < 0x4000) { out[0] = (uint8_t)((in >> 8) | 0x80); out[1] = (uint8_t)in; return 2; }
    if (in < 0x200000) { out[0] = (uint8_t)((in >> 16) | 0xc0); out[1] = (uint8_t)in; out[2] = (uint8_t)(in >> 8); return 3; }
    out[0] = (uint8_t)((in >> 24) | 0xe0); out[1] = (uint8_t)(in >> 16); out[2] = (uint8_t)(in >> 8); out[3] = (uint8_t)in;
    return 4;                                                 /* docid < 2^28 is enforced by the caller */
}

/* One block of delta-1 values: CONSTANT (type 3) or FOR (type 0). */
static size_t enc_block(const uint32_t *in, unsigned num, int interleaved, uint8_t *out) {
    int constant = 1;
    unsigned maxb = 0;
    for (unsigned i = 0; i < num; i++) {
        if (in[i] != in[0]) constant = 0;
        unsigned b = num_bits(in[i]);
        if (b > maxb) maxb = b;
    }
    if (constant) {
        unsigned bw = num_bits(in[0]), nb = (bw + 7) / 8;
        out[0] = (uint8_t)((3u << 6) | bw);
        for (unsigned i = 0; i < nb; i++) out[1 + i] = (uint8_t)(in[0] >> (8 * i));
        return 1 + nb;
    }
    out[0] = (uint8_t)maxb;                                   /* type 0 = FOR */
    uint8_t *o = out + 1;
    uint32_t mask = maxb == 32 ? 0xFFFFFFFFu : ((1u << maxb) - 1);
    if (interleaved) {                                        /* 4 interleaved 32-bit streams (SSE layout) */
        for (unsigned s = 0; s < 4; s++) {
            uint64_t cur = 0; unsigned used = 0, w = 0;
            for (unsigned i = 0; i < num / 4; i++) {
                cur |= (uint64_t)(in[i * 4 + s] & mask) << used;
                used += maxb;
                if (used >= 32) { put32(o + s * 4 + w * 16, (uint32_t)cur); w++; cur >>= 32; used -= 32; }
            }
        }
        return 1 + (size_t)num * maxb / 8;
    }
    uint64_t cur = 0; unsigned used = 0;
    size_t n = 0;
    for (unsigned i = 0; i < num; i++) {
        cur |= (uint64_t)(in[i] & mask) << used;
        used += maxb;
        while (used >= 8) { o[n++] = (uint8_t)cur; cur >>= 8; used -= 8; }
    }
    if (used) o[n++] = (uint8_t)cur;
    return 1 + n;
}

/* --------------------------------------------------------- posting lists */
typedef struct { uint8_t *b; uint32_t len, cap, trgm, first, last, num; } pl_t;
typedef struct { uint32_t trgm, num; uint64_t off; uint32_t pl; } slot_t;

typedef struct {
    uint32_t *idx; pl_t *pl; size_t npl, cpl;
    buf_t blk; unsigned in_blk;
    FILE *f; uint64_t pos;
    uint64_t *offs; size_t noffs, coffs;
    int block_size, err;
    ZSTD_CCtx *cctx; buf_t cbuf;
} wctx_t;

static void pl_add(wctx_t *w, uint32_t trgm, uint32_t docid) {
    uint32_t k = w->idx[trgm];
    if (!k) {
        if (w->npl == w->cpl) { w->cpl = w->cpl ? w->cpl * 2 : 1024; w->pl = xrealloc(w->pl, w->cpl * sizeof *w->pl); }
        pl_t *p = &w->pl[w->npl++];
        memset(p, 0, sizeof *p);
        p->trgm = trgm; p->first = p->last = docid; p->num = 1;
        w->idx[trgm] = (uint32_t)w->npl;
        return;
    }
    pl_t *p = &w->pl[k - 1];
    if (p->last == docid) return;
    uint32_t d = docid - p->last - 1;                         /* stored as LEB128 until the final encode */
    if (p->len + 5 > p->cap) { p->cap = p->cap ? p->cap * 2 : 16; p->b = xrealloc(p->b, p->cap); }
    while (d >= 0x80) { p->b[p->len++] = (uint8_t)(d | 0x80); d >>= 7; }
    p->b[p->len++] = (uint8_t)d;
    p->last = docid; p->num++;
}

static void flush_block(wctx_t *w) {
    if (!w->blk.len) return;
    uint32_t docid = (uint32_t)w->noffs;
    if (docid >= 0x10000000u) die("too many entries for a plocate database");
    const uint8_t *p = w->blk.p, *end = p + w->blk.len;
    while (p <= end) {
        const uint8_t *e = memchr(p, 0, (size_t)(end - p));
        if (!e) e = end;
        size_t L = (size_t)(e - p);
        for (size_t i = 0; i + 3 <= L; i++)
            pl_add(w, (uint32_t)p[i] | ((uint32_t)p[i + 1] << 8) | ((uint32_t)p[i + 2] << 16), docid);
        p = e + 1;
    }
    size_t bound = ZSTD_compressBound(w->blk.len);
    w->cbuf.len = 0; buf_reserve(&w->cbuf, bound);
    size_t cs = ZSTD_compressCCtx(w->cctx, w->cbuf.p, bound, w->blk.p, w->blk.len, 6);
    if (ZSTD_isError(cs)) die("zstd: %s", ZSTD_getErrorName(cs));
    if (w->noffs == w->coffs) { w->coffs = w->coffs ? w->coffs * 2 : 1024; w->offs = xrealloc(w->offs, w->coffs * sizeof *w->offs); }
    w->offs[w->noffs++] = w->pos;
    if (fwrite(w->cbuf.p, 1, cs, w->f) != cs) w->err = 1;
    w->pos += cs;
    w->blk.len = 0; w->in_blk = 0;
}

static void add_file_cb(const char *path, void *ud) {
    wctx_t *w = ud;
    if (w->in_blk) buf_putc(&w->blk, 0);
    buf_put(&w->blk, path, strlen(path));
    if (++w->in_blk == (unsigned)w->block_size) flush_block(w);
}

static int pl_cmp(const void *a, const void *b) {
    const pl_t *x = a, *y = b;
    return x->trgm < y->trgm ? -1 : x->trgm > y->trgm;
}

/* replace the LEB128 delta stream by the PFor-encoded list */
static void pl_finish(pl_t *p) {
    uint32_t n = p->num;
    size_t bound = 8 + (size_t)((n + 127) / 128) * (1 + 4 * 128 + 8) + 16;
    uint8_t *out = xmalloc(bound);
    size_t o = write_baseval(p->first, out);
    uint32_t block[128];
    unsigned nb = 0;
    size_t rp = 0;
    for (uint32_t i = 1; i < n; i++) {
        uint32_t v = 0; unsigned sh = 0;
        for (;;) { uint8_t c = p->b[rp++]; v |= (uint32_t)(c & 0x7f) << sh; if (!(c & 0x80)) break; sh += 7; }
        block[nb++] = v;
        if (nb == 128) { o += enc_block(block, 128, 1, out + o); nb = 0; }
    }
    if (nb) o += enc_block(block, nb, 0, out + o);
    free(p->b);
    p->b = xrealloc(out, o ? o : 1);
    p->len = (uint32_t)o;
}

static slot_t *build_table(const pl_t *pl, size_t npl, uint32_t ht_size) {
    slot_t *ht = xcalloc((size_t)ht_size + NUM_OVERFLOW + 1, sizeof *ht);
    for (size_t i = 0; i < (size_t)ht_size + NUM_OVERFLOW + 1; i++) ht[i].trgm = 0xFFFFFFFFu;
    for (size_t i = 0; i < npl; i++) {
        slot_t ins = { pl[i].trgm, pl[i].num, 0, (uint32_t)i + 1 };
        uint32_t bucket = hash_trigram(ins.trgm, ht_size);
        unsigned distance = 0;
        while (ht[bucket].num != 0) {                         /* Robin Hood hashing */
            unsigned other = bucket - hash_trigram(ht[bucket].trgm, ht_size);
            if (distance > other) { slot_t t = ins; ins = ht[bucket]; ht[bucket] = t; distance = other; }
            ++bucket; ++distance;
            if (distance > NUM_OVERFLOW) { free(ht); return NULL; }
        }
        ht[bucket] = ins;
    }
    return ht;
}

int plocate_write(const char *file, db_t *db, int block_size) {
    if (block_size < 1) block_size = 32;
    char *tmp;
    FILE *f = fsl_open_tmp(file, &tmp);
    if (!f) { free(tmp); return -1; }
    setvbuf(f, NULL, _IOFBF, 1 << 20);

    wctx_t w; memset(&w, 0, sizeof w);
    w.idx = xcalloc(1u << 24, sizeof *w.idx);
    w.f = f; w.block_size = block_size; w.cctx = ZSTD_createCCtx();
    uint8_t hdr[HDR_SIZE]; memset(hdr, 0, sizeof hdr);
    fwrite(hdr, 1, sizeof hdr, f);
    w.pos = HDR_SIZE;

    db_foreach(db, add_file_cb, &w);
    flush_block(&w);
    free(w.idx); w.idx = NULL;
    uint32_t num_docids = (uint32_t)w.noffs;

    /* filename index with one sentinel */
    uint64_t index_off = w.pos;
    for (size_t i = 0; i < w.noffs; i++) { uint8_t b[8]; put64(b, w.offs[i]); fwrite(b, 1, 8, f); }
    { uint8_t b[8]; put64(b, w.pos); fwrite(b, 1, 8, f); }
    w.pos += (w.noffs + 1) * 8;
    free(w.offs);

    qsort(w.pl, w.npl, sizeof *w.pl, pl_cmp);
    for (size_t i = 0; i < w.npl; i++) pl_finish(&w.pl[i]);

    uint32_t ht_size = next_prime((uint32_t)w.npl);
    slot_t *ht;
    while (!(ht = build_table(w.pl, w.npl, ht_size))) ht_size = next_prime((uint32_t)(ht_size * 1.05));
    size_t nslots = (size_t)ht_size + NUM_OVERFLOW + 1;
    uint64_t table_off = w.pos, offset = w.pos + nslots * 16;
    for (size_t i = 0; i < nslots; i++) {
        ht[i].off = offset;
        if (ht[i].num) offset += w.pl[ht[i].pl - 1].len;
    }
    for (size_t i = 0; i < nslots; i++) {
        uint8_t b[16];
        put32(b, ht[i].trgm); put32(b + 4, ht[i].num); put64(b + 8, ht[i].off);
        fwrite(b, 1, 16, f);
    }
    w.pos += nslots * 16;
    for (size_t i = 0; i < nslots; i++)
        if (ht[i].num) { const pl_t *p = &w.pl[ht[i].pl - 1]; fwrite(p->b, 1, p->len, f); w.pos += p->len; }

    /* conf block: the volumes this file covers, so a later run can update it */
    buf_t conf = {0};
    buf_put(&conf, CONF_VAR, sizeof CONF_VAR);
    for (size_t i = 0; i < db->nmounts; i++) buf_put(&conf, db->mounts[i], strlen(db->mounts[i]) + 1);
    buf_putc(&conf, 0);
    uint64_t conf_off = w.pos;
    fwrite(conf.p, 1, conf.len, f);

    memcpy(hdr, "\0plocate", 8);
    put32(hdr + 8, 1);                                        /* version */
    put32(hdr + 12, ht_size); put32(hdr + 16, NUM_OVERFLOW); put32(hdr + 20, num_docids);
    put64(hdr + 24, table_off); put64(hdr + 32, index_off);
    put32(hdr + 40, 2);                                       /* max_version */
    put64(hdr + 88, conf.len); put64(hdr + 96, conf_off);
    hdr[104] = db->require_visibility ? 1 : 0;
    fseek(f, 0, SEEK_SET);
    fwrite(hdr, 1, sizeof hdr, f);

    for (size_t i = 0; i < w.npl; i++) free(w.pl[i].b);
    free(w.pl); free(ht); free(conf.p); free(w.blk.p); free(w.cbuf.p);
    ZSTD_freeCCtx(w.cctx);
    int rc = fsl_commit_tmp(f, tmp, file, w.err);
    free(tmp);
    return rc;
}

/* ------------------------------------------------------------------ reader */
static uint32_t get32(const uint8_t *p) { return le32(p); }
static uint64_t get64(const uint8_t *p) { return le64(p); }

int plocate_read(const char *file, db_t *db) {
    blk_t *b = blk_open(file);
    if (!b) return -2;
    blk_set_chunk(b, 1u << 20);
    uint8_t hdr[HDR_SIZE];
    if (blk_read(b, 0, hdr, sizeof hdr) || memcmp(hdr, "\0plocate", 8)) { blk_close(b); return 1; }
    uint32_t version = get32(hdr + 8), maxv = get32(hdr + 40), ndoc = get32(hdr + 20);
    if (version > 1) { blk_close(b); return 1; }
    uint64_t index_off = get64(hdr + 32);
    uint32_t dlen = version ? get32(hdr + 44) : 0;
    uint64_t doff = version ? get64(hdr + 48) : 0;

    ZSTD_DDict *dd = NULL;
    if (dlen) {
        uint8_t *dict = xmalloc(dlen);
        if (blk_read(b, doff, dict, dlen)) { free(dict); blk_close(b); return -1; }
        dd = ZSTD_createDDict(dict, dlen);
        free(dict);
    }
    uint64_t *offs = xmalloc(((size_t)ndoc + 1) * sizeof *offs);
    uint8_t *raw = xmalloc(((size_t)ndoc + 1) * 8);
    int rc = 0;
    if (blk_read(b, index_off, raw, ((size_t)ndoc + 1) * 8)) rc = -1;
    else for (size_t i = 0; i <= ndoc; i++) offs[i] = get64(raw + 8 * i);
    free(raw);

    ZSTD_DCtx *dctx = ZSTD_createDCtx();
    buf_t cb = {0}, out = {0};
    for (uint32_t i = 0; i < ndoc && !rc; i++) {
        if (offs[i + 1] < offs[i] || offs[i + 1] - offs[i] > (1u << 28)) { rc = -1; break; }
        size_t cl = (size_t)(offs[i + 1] - offs[i]);
        cb.len = 0; buf_reserve(&cb, cl ? cl : 1);
        if (blk_read(b, offs[i], cb.p, cl)) { rc = -1; break; }
        unsigned long long cs = ZSTD_getFrameContentSize(cb.p, cl);
        size_t cap = (cs == ZSTD_CONTENTSIZE_UNKNOWN || cs == ZSTD_CONTENTSIZE_ERROR || cs > (1u << 28)) ? (4u << 20) : (size_t)cs;
        out.len = 0; buf_reserve(&out, cap + 1);
        size_t n = dd ? ZSTD_decompress_usingDDict(dctx, out.p, cap, cb.p, cl, dd) : ZSTD_decompressDCtx(dctx, out.p, cap, cb.p, cl);
        if (ZSTD_isError(n)) { rc = -1; break; }
        out.p[n] = 0;
        const uint8_t *p = out.p, *end = out.p + n;
        while (p <= end) {
            const uint8_t *e = memchr(p, 0, (size_t)(end - p));
            if (!e) e = end;
            if (e > p) { dirrec_t *r = db_add(db); r->flat = 1; r->path = xmalloc((size_t)(e - p) + 1); memcpy(r->path, p, (size_t)(e - p)); r->path[e - p] = 0; }
            p = e + 1;
        }
    }
    if (!rc && maxv >= 2) {                                   /* our list of covered mounts, if present */
        uint64_t cl = get64(hdr + 88), co = get64(hdr + 96);
        if (cl >= sizeof CONF_VAR && cl < (1u << 24)) {
            uint8_t *c = xmalloc((size_t)cl);
            if (!blk_read(b, co, c, (size_t)cl) && !memcmp(c, CONF_VAR, sizeof CONF_VAR)) {
                const uint8_t *q = c + sizeof CONF_VAR, *cend = c + cl;
                while (q < cend && *q) {
                    const uint8_t *e = memchr(q, 0, (size_t)(cend - q));
                    if (!e) break;
                    db_add_mount(db, (const char *)q);
                    q = e + 1;
                }
            }
            free(c);
        }
        db->require_visibility = hdr[104];
    }
    if (!db->nmounts) db_add_mount(db, "/");
    db->flat = 1;
    free(cb.p); free(out.p); free(offs);
    ZSTD_freeDCtx(dctx);
    if (dd) ZSTD_freeDDict(dd);
    blk_close(b);
    return rc;
}
#endif
