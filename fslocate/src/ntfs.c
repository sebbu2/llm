/* NTFS: read $MFT straight from the volume and rebuild the tree from the
 * $FILE_NAME attributes (name + parent record number). Nothing is written. */
#include "fsl.h"

typedef struct { uint64_t vcn, len; int64_t lcn; } run_t;   /* lcn < 0: sparse */

static int64_t ft2unix(uint64_t ft) {
    if (!ft) return 0;
    int64_t s = (int64_t)(ft / 10000000ull) - 11644473600ll;
    return s > 0 ? s : 0;
}

static int fixup(uint8_t *rec, size_t recsz) {
    if (memcmp(rec, "FILE", 4)) return -1;
    uint16_t uo = le16(rec + 4), uc = le16(rec + 6);
    if (uc < 2 || (size_t)uo + (size_t)uc * 2 > recsz || (size_t)(uc - 1) * 512 > recsz) return -1;
    uint16_t usn = le16(rec + uo);
    for (size_t i = 1; i < uc; i++) {
        size_t pos = i * 512 - 2;
        if (le16(rec + pos) != usn) return -1;
        rec[pos] = rec[uo + 2 * i];
        rec[pos + 1] = rec[uo + 2 * i + 1];
    }
    return 0;
}

static int parse_runs(const uint8_t *p, const uint8_t *end, uint64_t vcn0, run_t **out, size_t *nr) {
    uint64_t vcn = vcn0; int64_t lcn = 0;
    size_t cap = *nr, n = *nr; run_t *r = *out;       /* appends to an existing list */
    while (p < end && *p) {
        unsigned ls = *p & 15, os = *p >> 4;
        p++;
        if (ls == 0 || ls > 8 || os > 8 || p + ls + os > end) break;
        uint64_t len = 0;
        for (unsigned i = 0; i < ls; i++) len |= (uint64_t)p[i] << (8 * i);
        p += ls;
        int sparse = (os == 0);
        if (!sparse) {
            uint64_t u = 0;
            for (unsigned i = 0; i < os; i++) u |= (uint64_t)p[i] << (8 * i);
            if (os < 8 && (p[os - 1] & 0x80)) u |= ~0ull << (8 * os);
            lcn += (int64_t)u;
            p += os;
        }
        if (n == cap) { cap = cap ? cap * 2 : 16; r = xrealloc(r, cap * sizeof *r); }
        r[n].vcn = vcn; r[n].len = len; r[n].lcn = sparse ? -1 : lcn;
        n++; vcn += len;
    }
    *out = r; *nr = n;
    return n ? 0 : -1;
}

static int stream_read(blk_t *b, const run_t *r, size_t nr, uint64_t csz, uint64_t off,
                       uint8_t *dst, size_t len, size_t *hint) {
    while (len) {
        uint64_t vc = off / csz;
        size_t i = *hint;
        if (i >= nr || vc < r[i].vcn) i = 0;
        while (i < nr && vc >= r[i].vcn + r[i].len) i++;
        if (i >= nr) return -1;
        *hint = i;
        uint64_t in_run = off - r[i].vcn * csz;
        uint64_t avail = r[i].len * csz - in_run;
        size_t take = len < avail ? len : (size_t)avail;
        if (r[i].lcn < 0) memset(dst, 0, take);
        else if (blk_read(b, (uint64_t)r[i].lcn * csz + in_run, dst, take)) return -1;
        off += take; dst += take; len -= take;
    }
    return 0;
}

typedef struct { char name[768]; uint32_t parent; uint8_t ns; int64_t mt; } fname_t;
typedef struct { uint32_t base, ext; } extref_t;

typedef struct {
    blk_t *b; uint64_t csz, recsz;
    extref_t *ext; size_t next, cext;       /* names that live in extension records */
} ntctx_t;

/* Give record `recno` its name(s). The first non-DOS name becomes the node's own name when it
 * has none yet; every other distinct non-DOS name is a hard link and gets an extra file node. */
static void add_names(scan_t *s, uint32_t recno, uint32_t fl, int64_t mt, const fname_t *names, int nn) {
    if (!nn || recno >= s->cnt) return;
    int have = s->n[recno].name != NULL;
    int prim = -1;
    if (!have) {
        for (int i = 0; i < nn; i++) if (names[i].ns != 2) { prim = i; break; }
        if (prim < 0) prim = 0;                          /* DOS-only name: better than nothing */
        node_t *nd = &s->n[recno];
        nd->name = xstrdup(names[prim].name);
        nd->parent = names[prim].parent;
        nd->flags = fl;
        if (!nd->mtime) nd->mtime = mt;
    }
    for (int i = 0; i < nn; i++) {
        if (i == prim || names[i].ns == 2) continue;
        const node_t *nd = &s->n[recno];
        int dup = nd->name && nd->parent == names[i].parent && !strcmp(nd->name, names[i].name);
        for (int j = 0; j < i && !dup; j++)
            if (names[j].ns != 2) dup = names[j].parent == names[i].parent && !strcmp(names[j].name, names[i].name);
        if (!dup) scan_add(s, names[i].name, names[i].parent, N_USED, mt);
    }
}

/* Collect $FILE_NAME attributes of a (base or extension) record. */
static int collect_names(const uint8_t *rec, size_t recsz, fname_t *names, int max, int64_t *si_mtime) {
    size_t used = le32(rec + 0x18);
    if (used > recsz) used = recsz;
    size_t off = le16(rec + 0x14);
    int nn = 0;
    while (off + 24 <= used) {
        uint32_t type = le32(rec + off);
        if (type == 0xFFFFFFFFu) break;
        uint32_t len = le32(rec + off + 4);
        if (len < 24 || off + len > used) break;
        if (!rec[off + 8]) {                              /* resident */
            uint32_t vlen = le32(rec + off + 0x10);
            uint32_t voff = le16(rec + off + 0x14);
            if ((uint64_t)voff + vlen <= len) {
                const uint8_t *v = rec + off + voff;
                if (type == 0x10 && vlen >= 0x10 && si_mtime) *si_mtime = ft2unix(le64(v + 8));
                else if (type == 0x30 && vlen >= 0x42 && nn < max) {
                    unsigned nlen = v[0x40];
                    if (0x42 + nlen * 2 <= vlen && nlen > 0) {
                        fname_t *f = &names[nn++];
                        f->parent = (uint32_t)(le64(v) & 0xFFFFFFFFFFFFull);
                        f->ns = v[0x41];
                        f->mt = ft2unix(le64(v + 0x10));
                        utf16le_to_utf8(v + 0x42, nlen, f->name);
                    }
                }
            }
        }
        off += len;
    }
    return nn;
}

static void note_ext(ntctx_t *c, uint32_t base, uint32_t ext) {
    if (c->next == c->cext) { c->cext = c->cext ? c->cext * 2 : 64; c->ext = xrealloc(c->ext, c->cext * sizeof *c->ext); }
    c->ext[c->next++] = (extref_t){ base, ext };
}

/* $ATTRIBUTE_LIST: remember which extension records hold more $FILE_NAME attributes. */
static void scan_attr_list(ntctx_t *c, const uint8_t *rec, size_t recsz, uint32_t recno) {
    size_t used = le32(rec + 0x18);
    if (used > recsz) used = recsz;
    size_t off = le16(rec + 0x14);
    while (off + 24 <= used) {
        uint32_t type = le32(rec + off), len = le32(rec + off + 4);
        if (type == 0xFFFFFFFFu || len < 24 || off + len > used) break;
        if (type == 0x20) {
            uint8_t *list = NULL; size_t llen = 0;
            if (!rec[off + 8]) {                          /* resident list */
                uint32_t vlen = le32(rec + off + 0x10), voff = le16(rec + off + 0x14);
                if ((uint64_t)voff + vlen <= len) { list = xmalloc(vlen ? vlen : 1); memcpy(list, rec + off + voff, vlen); llen = vlen; }
            } else {                                      /* non-resident: read it through its own runs */
                run_t *runs = NULL; size_t nr = 0;
                uint64_t real = le64(rec + off + 0x30);
                uint32_t ro = le16(rec + off + 0x20);
                if (ro < len && real && real < (64u << 20) && parse_runs(rec + off + ro, rec + off + len, 0, &runs, &nr) == 0) {
                    list = xmalloc((size_t)real);
                    size_t hint = 0;
                    if (stream_read(c->b, runs, nr, c->csz, 0, list, (size_t)real, &hint) == 0) llen = (size_t)real;
                    else { free(list); list = NULL; }
                }
                free(runs);
            }
            for (size_t p = 0; list && p + 26 <= llen;) {
                uint32_t etype = le32(list + p);
                unsigned elen = le16(list + p + 4);
                if (elen < 26) break;
                uint32_t ref = (uint32_t)(le64(list + p + 16) & 0xFFFFFFFFFFFFull);
                if (etype == 0x30 && ref != recno) note_ext(c, recno, ref);
                p += elen;
            }
            free(list);
        }
        off += len;
    }
}

static void parse_record(ntctx_t *c, scan_t *s, const uint8_t *rec, size_t recsz, uint32_t recno) {
    uint16_t flags = le16(rec + 0x16);
    if (!(flags & 1)) return;                         /* not in use */
    if (le64(rec + 0x20) & 0xFFFFFFFFFFFFull) return; /* extension record: handled through its base */
    if (recno < 16 && recno != 5) return;             /* NTFS metafiles ($MFT, $Bitmap ...) */
    if (recno >= s->cnt) return;

    fname_t names[8];
    int64_t si_mtime = -1;
    int nn = collect_names(rec, recsz, names, 8, &si_mtime);
    size_t before = c->next;
    scan_attr_list(c, rec, recsz, recno);
    uint32_t fl = N_USED | ((flags & 2) ? N_DIR : 0);
    node_t *nd = &s->n[recno];
    if (si_mtime >= 0) nd->mtime = si_mtime;
    if (nn) {
        if (!nd->mtime) nd->mtime = names[0].mt;
        add_names(s, recno, fl, nd->mtime, names, nn);
    } else if (c->next > before) {
        nd->flags = fl;                               /* name arrives later from an extension record */
        nd->parent = 0xFFFFFFFFu;
    }
}

static int ext_cmp(const void *a, const void *b) {
    const extref_t *x = a, *y = b;
    if (x->ext != y->ext) return x->ext < y->ext ? -1 : 1;
    return x->base < y->base ? -1 : x->base > y->base;
}

/* Second pass: names stored in extension records. */
static void resolve_ext(ntctx_t *c, scan_t *s, const run_t *runs, size_t nruns) {
    if (!c->next) return;
    qsort(c->ext, c->next, sizeof *c->ext, ext_cmp);
    uint8_t *rec = xmalloc(c->recsz);
    size_t hint = 0;
    for (size_t i = 0; i < c->next; i++) {
        if (i && c->ext[i].ext == c->ext[i - 1].ext && c->ext[i].base == c->ext[i - 1].base) continue;
        if (stream_read(c->b, runs, nruns, c->csz, (uint64_t)c->ext[i].ext * c->recsz, rec, (size_t)c->recsz, &hint)) continue;
        if (fixup(rec, (size_t)c->recsz)) continue;
        if (!(le16(rec + 0x16) & 1) || (uint32_t)(le64(rec + 0x20) & 0xFFFFFFFFFFFFull) != c->ext[i].base) continue;
        fname_t names[16];
        int nn = collect_names(rec, (size_t)c->recsz, names, 16, NULL);
        uint32_t base = c->ext[i].base;
        if (base >= s->cnt || !nn) continue;
        uint32_t fl = s->n[base].flags ? s->n[base].flags : N_USED;
        add_names(s, base, fl, s->n[base].mtime ? s->n[base].mtime : names[0].mt, names, nn);
    }
    free(rec);
}

int ntfs_scan(blk_t *b, scan_t *s) {
    uint8_t bs[512];
    if (blk_read(b, 0, bs, sizeof bs)) return -1;
    if (memcmp(bs + 3, "NTFS    ", 8)) return 1;

    uint64_t bps = le16(bs + 0x0B);
    uint64_t spc = bs[0x0D];
    if (spc > 0x80) spc = 1ull << (256 - spc);
    if (!bps || !spc) return -1;
    uint64_t csz = bps * spc;
    int8_t cpr = (int8_t)bs[0x40];
    uint64_t recsz = cpr > 0 ? (uint64_t)cpr * csz : (1ull << (-cpr));
    if (recsz < 512 || recsz > 65536) return -1;
    uint64_t mft_off = le64(bs + 0x30) * csz;

    blk_set_chunk(b, 1u << 20);
    uint8_t *rec = xmalloc(recsz);
    if (blk_read(b, mft_off, rec, recsz) || fixup(rec, recsz)) {
        /* damaged first record: $MFTMirr holds a copy of it */
        uint64_t mir = le64(bs + 0x38) * csz;
        if (!mir || blk_read(b, mir, rec, recsz) || fixup(rec, recsz)) {
            fsl_warn("NTFS: cannot read $MFT record 0 (nor $MFTMirr)");
            free(rec); return -1;
        }
        fsl_warn("NTFS: $MFT record 0 is damaged, using $MFTMirr");
    }

    /* the unnamed non-resident $DATA of $MFT: where every record lives. A fragmented $MFT continues
     * in extension records named by its $ATTRIBUTE_LIST. */
    run_t *runs = NULL; size_t nruns = 0; uint64_t dsize = 0;
    size_t off = le16(rec + 0x14), used = le32(rec + 0x18);
    if (used > recsz) used = recsz;
    uint8_t *alist = NULL; size_t alen = 0;
    while (off + 24 <= used) {
        uint32_t type = le32(rec + off), len = le32(rec + off + 4);
        if (type == 0xFFFFFFFFu || len < 24 || off + len > used) break;
        if (type == 0x80 && rec[off + 8] && rec[off + 9] == 0) {
            uint32_t ro = le16(rec + off + 0x20);
            if (!dsize) dsize = le64(rec + off + 0x30);
            if (ro < len) parse_runs(rec + off + ro, rec + off + len, le64(rec + off + 0x10), &runs, &nruns);
        } else if (type == 0x20 && !rec[off + 8]) {
            uint32_t vlen = le32(rec + off + 0x10), voff = le16(rec + off + 0x14);
            if ((uint64_t)voff + vlen <= len) { alist = xmalloc(vlen ? vlen : 1); memcpy(alist, rec + off + voff, vlen); alen = vlen; }
        }
        off += len;
    }
    if (runs && alist) {
        uint8_t *er = xmalloc(recsz);
        size_t hint = 0;
        uint32_t seen[64]; int nseen = 0;
        for (size_t p = 0; p + 26 <= alen;) {
            uint32_t etype = le32(alist + p); unsigned elen = le16(alist + p + 4);
            if (elen < 26) break;
            uint32_t ref = (uint32_t)(le64(alist + p + 16) & 0xFFFFFFFFFFFFull);
            int dup = 0;
            for (int i = 0; i < nseen; i++) dup |= seen[i] == ref;
            if (etype == 0x80 && alist[p + 6] == 0 && ref != 0 && !dup && nseen < 64 &&
                !stream_read(b, runs, nruns, csz, (uint64_t)ref * recsz, er, (size_t)recsz, &hint) && !fixup(er, (size_t)recsz)) {
                seen[nseen++] = ref;
                size_t o2 = le16(er + 0x14), u2 = le32(er + 0x18);
                if (u2 > recsz) u2 = (size_t)recsz;
                while (o2 + 24 <= u2) {
                    uint32_t t2 = le32(er + o2), l2 = le32(er + o2 + 4);
                    if (t2 == 0xFFFFFFFFu || l2 < 24 || o2 + l2 > u2) break;
                    if (t2 == 0x80 && er[o2 + 8] && er[o2 + 9] == 0) {
                        uint32_t ro = le16(er + o2 + 0x20);
                        if (ro < l2) parse_runs(er + o2 + ro, er + o2 + l2, le64(er + o2 + 0x10), &runs, &nruns);
                    }
                    o2 += l2;
                }
            }
            p += elen;
        }
        free(er);
    }
    free(alist);
    free(rec);
    if (!runs || !dsize) { fsl_warn("NTFS: $MFT data runs not found"); free(runs); return -1; }

    uint64_t nrec = dsize / recsz;
    VLOG("  NTFS: cluster %llu B, record %llu B, %llu MFT records, %zu runs\n",
         (unsigned long long)csz, (unsigned long long)recsz, (unsigned long long)nrec, nruns);
    scan_reserve(s, (size_t)nrec);
    s->root = 5;

    ntctx_t ctx; memset(&ctx, 0, sizeof ctx);
    ctx.b = b; ctx.csz = csz; ctx.recsz = recsz;
    const size_t BATCH = 4096;
    uint8_t *buf = xmalloc(BATCH * recsz);
    size_t hint = 0;
    int warned = 0;
    for (uint64_t r = 0; r < nrec; r += BATCH) {
        size_t cnt = (nrec - r) < BATCH ? (size_t)(nrec - r) : BATCH;
        if (stream_read(b, runs, nruns, csz, r * recsz, buf, cnt * recsz, &hint)) {
            if (!warned++) fsl_warn("NTFS: unreadable part of the MFT (records %llu..), skipped", (unsigned long long)r);
            continue;
        }
        for (size_t i = 0; i < cnt; i++) {
            uint8_t *p = buf + i * recsz;
            if (fixup(p, recsz) == 0) parse_record(&ctx, s, p, recsz, (uint32_t)(r + i));
        }
    }
    free(buf);
    resolve_ext(&ctx, s, runs, nruns);
    free(ctx.ext); free(runs);
    return 0;
}
