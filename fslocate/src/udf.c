/* UDF 1.01 - 2.60 (ECMA-167 + OSTA UDF): anchor -> volume descriptor sequence -> partition maps ->
 * file set descriptor -> directory trees. Partition map types: physical, sparable (read as physical:
 * remapped bad blocks are not followed), metadata (UDF 2.50/2.60, Blu-ray) and virtual (VAT, CD-R
 * incremental writing, UDF 1.50+). Logical block size must be 2048 (optical media). */
#include "optical.h"

#define SS 2048

typedef struct { uint32_t len, lbn; uint16_t pref; } ad_t;
typedef struct { int type; uint16_t part; uint32_t meta_loc; } pmap_t;

typedef struct {
    blk_t *v; uint64_t nsec;
    uint32_t pstart[256]; uint8_t have[256];
    pmap_t maps[32]; int nmaps;
    uint32_t *vat; size_t nvat;
    ad_t *meta; size_t nmeta;
    uint8_t *vis;
} udf_t;

typedef struct { uint8_t ftype; uint64_t info; int64_t mtime; unsigned alloc; ad_t *ads; size_t nads; uint8_t *emb; size_t emblen; } fe_t;

static int64_t phys(const udf_t *u, uint16_t pref, uint32_t lbn) {
    if (pref >= u->nmaps) return -1;
    const pmap_t *m = &u->maps[pref];
    uint8_t pn = (uint8_t)m->part;
    if (!u->have[pn]) return -1;
    int64_t ps = u->pstart[pn];
    switch (m->type) {
    case 1: case 3: return ps + lbn;
    case 2: return (u->vat && lbn < u->nvat) ? ps + u->vat[lbn] : -1;
    case 4: {
        uint64_t acc = 0;
        for (size_t i = 0; i < u->nmeta; i++) {
            uint64_t blocks = u->meta[i].len / SS;
            if (lbn < acc + blocks) return ps + u->meta[i].lbn + (lbn - acc);
            acc += blocks;
        }
        return -1;
    }
    }
    return -1;
}

static int rd_sector(const udf_t *u, int64_t sec, uint8_t *buf) {
    if (sec < 0 || (uint64_t)sec >= u->nsec) return -1;
    return blk_read(u->v, (uint64_t)sec * SS, buf, SS);
}

static int64_t udf_ts(const uint8_t *p) {
    unsigned y = le16(p + 2);
    if (y < 1970 || y > 2200) return 0;
    int tz = le16(p) & 0xFFF; if (tz & 0x800) tz -= 0x1000;
    int64_t t = opt_timegm((int)y, p[4], p[5], p[6], p[7], p[8]);
    if (tz > -1440 && tz < 1440) t -= (int64_t)tz * 60;
    return t > 0 ? t : 0;
}

static void fe_free(fe_t *f) { free(f->ads); free(f->emb); memset(f, 0, sizeof *f); }

static void fe_add_ad(fe_t *f, uint32_t len, uint32_t lbn, uint16_t pref) {
    f->ads = xrealloc(f->ads, (f->nads + 1) * sizeof *f->ads);
    f->ads[f->nads++] = (ad_t){ len, lbn, pref };
}

/* parses the allocation descriptors found in buf[0..n) */
static void parse_ads(udf_t *u, fe_t *f, const uint8_t *buf, size_t n, uint16_t pref, int depth) {
    size_t step = f->alloc == 0 ? 8 : f->alloc == 1 ? 16 : 20;
    for (size_t o = 0; o + step <= n; o += step) {
        uint32_t len = le32(buf + o), lbn; uint16_t pr = pref;
        unsigned type = len >> 30; len &= 0x3FFFFFFF;
        if (f->alloc == 0) lbn = le32(buf + o + 4);
        else if (f->alloc == 1) { lbn = le32(buf + o + 4); pr = le16(buf + o + 8); }
        else { lbn = le32(buf + o + 12); pr = le16(buf + o + 16); len = le32(buf + o + 4) & 0x3FFFFFFF; }
        if (!len) break;
        if (type == 3) {                                     /* continuation: an Allocation Extent Descriptor */
            if (depth > 32) return;
            uint8_t *s = xmalloc(SS);
            if (!rd_sector(u, phys(u, pr, lbn), s) && le16(s) == 258) {
                uint32_t l = le32(s + 20);
                if (l > SS - 24) l = SS - 24;
                parse_ads(u, f, s + 24, l, pref, depth + 1);
            }
            free(s);
            return;
        }
        if (type == 0) fe_add_ad(f, len, lbn, pr);
    }
}

static int read_fe(udf_t *u, uint16_t pref, uint32_t lbn, fe_t *f, int depth) {
    memset(f, 0, sizeof *f);
    uint8_t *b = xmalloc(SS);
    if (rd_sector(u, phys(u, pref, lbn), b)) { free(b); return -1; }
    unsigned tag = le16(b);
    if (tag == 259 && depth < 4) {                           /* ICB indirect entry */
        uint32_t nl = le32(b + 36 + 4); uint16_t np = le16(b + 36 + 8);
        free(b);
        return read_fe(u, np, nl, f, depth + 1);
    }
    if (tag != 261 && tag != 266) { free(b); return -1; }
    int efe = tag == 266;
    f->ftype = b[27];
    f->alloc = le16(b + 34) & 7;
    f->info = le64(b + 56);
    f->mtime = udf_ts(b + (efe ? 92 : 84));
    uint32_t lea = le32(b + (efe ? 208 : 168)), lad = le32(b + (efe ? 212 : 172));
    size_t ado = (efe ? 216 : 176) + (size_t)lea;
    if (ado > SS) { free(b); return -1; }
    if (lad > SS - ado) lad = (uint32_t)(SS - ado);
    if (f->alloc == 3) { f->emb = xmalloc(lad ? lad : 1); memcpy(f->emb, b + ado, lad); f->emblen = lad; }
    else parse_ads(u, f, b + ado, lad, pref, 0);
    free(b);
    return 0;
}

static uint8_t *fe_data(udf_t *u, const fe_t *f, size_t *len) {
    uint64_t want = f->info > (64u << 20) ? (64u << 20) : f->info;
    if (f->alloc == 3) { uint8_t *o = xmalloc(f->emblen ? f->emblen : 1); memcpy(o, f->emb, f->emblen); *len = f->emblen; return o; }
    uint8_t *out = xmalloc((size_t)want + SS);
    size_t got = 0;
    for (size_t i = 0; i < f->nads && got < want; i++) {
        uint32_t nsec = (f->ads[i].len + SS - 1) / SS;
        int64_t p = phys(u, f->ads[i].pref, f->ads[i].lbn);
        for (uint32_t k = 0; k < nsec && got < want; k++) {
            if (rd_sector(u, p + k, out + got)) { memset(out + got, 0, SS); }
            got += SS;
        }
    }
    if (got > want) got = (size_t)want;
    *len = got;
    return out;
}

static void cs0_name(const uint8_t *p, size_t n, char *out, size_t cap) {
    out[0] = 0;
    if (!n) return;
    unsigned comp = p[0];
    if (comp == 8) latin1_to_utf8(p + 1, n - 1 < cap / 2 - 1 ? n - 1 : cap / 2 - 1, out);
    else if (comp == 16) {
        uint8_t *le = xmalloc(n);
        size_t nc = (n - 1) / 2;
        for (size_t i = 0; i < nc; i++) { le[2 * i] = p[2 + 2 * i]; le[2 * i + 1] = p[1 + 2 * i]; }
        if (nc > cap / 4 - 1) nc = cap / 4 - 1;
        utf16le_to_utf8(le, nc, out);
        free(le);
    } else if (comp == 254) snprintf(out, cap, "%.*s", (int)(n - 1), (const char *)p + 1);
}

typedef struct { uint16_t pref; uint32_t lbn; char *path; } ust_t;

static int walk_tree(udf_t *u, uint16_t rpref, uint32_t rlbn, ents_t *out, int sess) {
    size_t cap = 64, sp = 0;
    ust_t *stk = xmalloc(cap * sizeof *stk);
    stk[sp++] = (ust_t){ rpref, rlbn, xstrdup("") };
    int ok = 0;
    while (sp) {
        ust_t cur = stk[--sp];
        int64_t ps = phys(u, cur.pref, cur.lbn);
        fe_t fe;
        if (ps < 0 || (uint64_t)ps >= u->nsec || (u->vis[ps >> 3] & (1u << (ps & 7))) || read_fe(u, cur.pref, cur.lbn, &fe, 0)) { free(cur.path); continue; }
        u->vis[ps >> 3] |= (uint8_t)(1u << (ps & 7));
        ok = 1;
        if (cur.path[0]) ents_add(out, cur.path, 1, fe.mtime, (uint64_t)ps, sess);
        size_t len; uint8_t *d = fe_data(u, &fe, &len);
        fe_free(&fe);
        for (size_t p = 0; p + 38 <= len;) {
            if (le16(d + p) != 257) break;
            unsigned chars = d[p + 18], lfi = d[p + 19], liu = le16(d + p + 36);
            size_t total = (38 + (size_t)liu + lfi + 3) & ~(size_t)3;
            if (p + total > len + 3) break;
            if (!(chars & 0x0C) && lfi) {
                char name[1024];
                cs0_name(d + p + 38 + liu, lfi, name, sizeof name);
                for (char *c = name; *c; c++) if (*c == '/') *c = '_';
                uint32_t lbn = le32(d + p + 24); uint16_t pr = le16(d + p + 28);
                char *path = cur.path[0] ? path_join(cur.path, name) : xstrdup(name);
                if (chars & 2) {
                    if (sp == cap) { cap *= 2; stk = xrealloc(stk, cap * sizeof *stk); }
                    stk[sp++] = (ust_t){ pr, lbn, path };
                } else { ents_add(out, path, 0, 0, (uint64_t)phys(u, pr, lbn), sess); free(path); }
            }
            p += total;
        }
        free(d); free(cur.path);
    }
    free(stk);
    return ok ? 0 : -1;
}

static int find_vat(udf_t *u) {
    int pphys = -1;
    for (int i = 0; i < u->nmaps; i++) if (u->maps[i].type == 1) { pphys = i; break; }
    if (pphys < 0) return -1;
    uint8_t *b = xmalloc(SS);
    /* the VAT is the last thing recorded: skip the unwritten (zero) tail, then look a little way back */
    uint64_t top = u->nsec, zeros = 0;
    while (top > 0 && zeros < (1u << 20)) {
        if (rd_sector(u, (int64_t)top - 1, b)) break;
        int nz = 0;
        for (int i = 0; i < SS && !nz; i += 8) nz = *(const uint64_t *)(b + i) != 0;
        if (nz) break;
        top--; zeros++;
    }
    for (uint64_t s = top; s > 0 && s + 80 > top; s--) {
        if (rd_sector(u, (int64_t)s - 1, b)) continue;
        unsigned tag = le16(b);
        if (tag != 261 && tag != 266) continue;
        if (b[27] != 248 && b[27] != 0) continue;
        fe_t f;
        uint32_t plbn = (uint32_t)((int64_t)s - 1 - (int64_t)u->pstart[u->maps[pphys].part & 255]);
        if (read_fe(u, (uint16_t)pphys, plbn, &f, 0)) continue;
        size_t len = 0; uint8_t *d = fe_data(u, &f, &len);
        fe_free(&f);
        if (len < 36) { free(d); continue; }
        size_t start = 0, end = len;
        if (len >= 36 && !memcmp(d + len - 36 + 1, "*UDF Virtual Alloc Tbl", 22)) end = len - 36;         /* 1.50 trailer */
        else { start = le16(d); if (start < 36 || start > len) { free(d); continue; } }                    /* 2.00 header */
        size_t n = (end - start) / 4;
        u->vat = xmalloc((n ? n : 1) * 4); u->nvat = n;
        for (size_t i = 0; i < n; i++) u->vat[i] = le32(d + start + 4 * i);
        free(d); free(b);
        return 0;
    }
    free(b);
    return -1;
}

int udf_session(blk_t *v, uint32_t sess_start, uint64_t nsec, ents_t *out, int sess, sessinfo_t *info) {
    udf_t u; memset(&u, 0, sizeof u);
    u.v = v; u.nsec = nsec;
    uint8_t *b = xmalloc(SS), *vds = xmalloc(SS);
    uint64_t cand[3] = { (uint64_t)sess_start + 256, nsec > 256 ? nsec - 256 : 0, nsec ? nsec - 1 : 0 };
    uint32_t loc = 0, vlen = 0; int found = 0;
    for (int i = 0; i < 3 && !found; i++) {
        if (rd_sector(&u, (int64_t)cand[i], b) || le16(b) != 2) continue;
        vlen = le32(b + 16); loc = le32(b + 20); found = 1;
        if (!vlen) { vlen = le32(b + 24); loc = le32(b + 28); }
    }
    int rc = -1;
    if (!found || vlen < SS || vlen > (1u << 20) * 8) goto done;

    uint8_t *lvd = NULL; uint32_t lvd_seq = 0;
    for (uint32_t i = 0; i < vlen / SS; i++) {
        if (rd_sector(&u, (int64_t)loc + i, vds)) break;
        unsigned tag = le16(vds), seq = le32(vds + 16);
        if (tag == 8) break;
        if (tag == 5) {
            unsigned pn = le16(vds + 22) & 255;
            u.pstart[pn] = le32(vds + 188); u.have[pn] = 1;
        } else if (tag == 6 && (!lvd || seq >= lvd_seq)) {
            if (!lvd) lvd = xmalloc(SS);
            memcpy(lvd, vds, SS); lvd_seq = seq;
        }
    }
    if (!lvd || le32(lvd + 212) != SS) { free(lvd); goto done; }
    info->has_udf = 1;
    info->udf_rev = le16(lvd + 240);
    cs0_name(lvd + 84, lvd[84 + 127] <= 127 ? lvd[84 + 127] : 127, info->label, sizeof info->label);   /* dstring: the last byte is its length */
    uint32_t fsd_lbn = le32(lvd + 252); uint16_t fsd_pref = le16(lvd + 256);
    unsigned nmaps = le32(lvd + 268);
    const uint8_t *m = lvd + 440;
    for (unsigned i = 0; i < nmaps && i < 32 && m + 6 <= lvd + SS; i++) {
        unsigned t = m[0], ml = m[1];
        if (ml < 6 || m + ml > lvd + SS) break;
        pmap_t *pm = &u.maps[u.nmaps];
        if (t == 1) { pm->type = 1; pm->part = le16(m + 4); }
        else if (t == 2 && ml >= 40) {
            pm->part = le16(m + 38);
            if (!strncmp((const char *)m + 5, "*UDF Virtual Partition", 22)) pm->type = 2;
            else if (!strncmp((const char *)m + 5, "*UDF Sparable Partition", 23)) pm->type = 3;
            else if (!strncmp((const char *)m + 5, "*UDF Metadata Partition", 23)) { pm->type = 4; pm->meta_loc = le32(m + 40); }
            else pm->type = 1;
        } else pm->type = 1;
        u.nmaps++;
        m += ml;
    }
    free(lvd);
    for (int i = 0; i < u.nmaps; i++) {
        if (u.maps[i].type == 4) {                           /* metadata file: where the metadata partition lives */
            fe_t f;
            int pp = -1;
            for (int k = 0; k < u.nmaps; k++) if (u.maps[k].type != 4 && u.maps[k].part == u.maps[i].part) { pp = k; break; }
            if (pp >= 0 && !read_fe(&u, (uint16_t)pp, u.maps[i].meta_loc, &f, 0)) {
                u.meta = xmalloc((f.nads ? f.nads : 1) * sizeof *u.meta); u.nmeta = f.nads;
                memcpy(u.meta, f.ads, f.nads * sizeof *u.meta);
                fe_free(&f);
            }
        } else if (u.maps[i].type == 2) find_vat(&u);
    }
    u.vis = xcalloc((size_t)(nsec / 8 + 1), 1);
    uint8_t *fsd = xmalloc(SS);
    if (!rd_sector(&u, phys(&u, fsd_pref, fsd_lbn), fsd) && le16(fsd) == 256)
        rc = walk_tree(&u, le16(fsd + 408), le32(fsd + 404), out, sess);
    free(fsd);
    free(u.vis); free(u.vat); free(u.meta);
done:
    free(b); free(vds);
    return rc;
}
