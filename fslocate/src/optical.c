/* CD / DVD / Blu-ray / HD DVD images and devices.
 *  - sector layouts: 2048 (ISO), 2352 (raw Mode 1 / Mode 2 / XA), 2336, 2448; Nero (.nrg) data tracks are
 *    found by probing (no chunk parsing); CUE sheets are not parsed, pass the .bin/.img instead
 *  - ISO 9660 with Joliet and Rock Ridge (NM names, CE continuation, CL/RE relocated deep directories),
 *    multi-extent files; UDF via udf.c
 *  - sessions: every session leaves a volume recognition area at session start + 16; they are found by
 *    scanning, and combined according to --sessions (last / merge / all / each)
 *  - disc recognition from content (DVD-Video, Blu-ray/AVCHD, HD DVD, Video CD/SVCD, CD-i, data) */
#include "optical.h"
#include <ctype.h>

int g_sessions = SESS_LAST;

void ents_add(ents_t *e, const char *path, int isdir, int64_t mtime, uint64_t id, int sess) {
    if (e->n == e->cap) { e->cap = e->cap ? e->cap * 2 : 256; e->a = xrealloc(e->a, e->cap * sizeof *e->a); }
    ent_t *x = &e->a[e->n++];
    x->path = xstrdup(path); x->isdir = (uint8_t)isdir; x->mtime = mtime; x->id = id; x->sess = sess;
}
static void ents_free(ents_t *e) { for (size_t i = 0; i < e->n; i++) free(e->a[i].path); free(e->a); memset(e, 0, sizeof *e); }

int64_t opt_timegm(int y, int mo, int d, int h, int mi, int s) {
    if (mo < 1 || mo > 12 || d < 1) return 0;
    int64_t yy = y - (mo <= 2);
    int64_t era = (yy >= 0 ? yy : yy - 399) / 400;
    unsigned yoe = (unsigned)(yy - era * 400);
    unsigned doy = (153 * (mo > 2 ? mo - 3 : mo + 9) + 2) / 5 + d - 1;
    unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    int64_t days = era * 146097 + (int64_t)doe - 719468;
    return days * 86400 + h * 3600 + mi * 60 + s;
}

/* ------------------------------------------------------------------ layout */
typedef struct { unsigned ss, uoff; const char *name; } layout_t;
static const layout_t layouts[] = {
    { 2048, 0, "2048-byte sectors" }, { 2352, 16, "raw 2352-byte sectors, Mode 1" }, { 2352, 24, "raw 2352-byte sectors, Mode 2 XA Form 1" },
    { 2336, 8, "2336-byte sectors, Mode 2" }, { 2448, 16, "raw 2448-byte sectors (with subchannels), Mode 1" },
    { 2448, 24, "raw 2448-byte sectors (with subchannels), Mode 2 XA" } };

typedef struct { blk_t *v; uint64_t nsec; const layout_t *lay; uint64_t base; } disc_t;

static int probe(blk_t *v, uint64_t nsec) {
    uint8_t d[2048];
    if (nsec > 17 && !blk_read(v, 16 * 2048, d, sizeof d) && (!memcmp(d + 1, "CD001", 5) || !memcmp(d + 1, "BEA01", 5))) return 1;
    if (nsec > 257 && !blk_read(v, 256 * 2048, d, sizeof d) && le16(d) == 2 && le32(d + 12) == 256) return 1;     /* UDF anchor */
    return 0;
}

/* Nero (.nrg): a trailer lists the tracks (ETNF in the old format, ETN2 in the new one) */
typedef struct { uint64_t off, len; unsigned mode; } ntrk_t;
static uint32_t be32(const uint8_t *p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }
static uint64_t be64(const uint8_t *p) { return ((uint64_t)be32(p) << 32) | be32(p + 4); }

static int g_nrg_dao;                                         /* trailer has a DAOX/DAOI chunk (disc-at-once, usually audio) */
static int nrg_tracks(blk_t *raw, uint64_t size, ntrk_t *t, int max) {
    uint8_t tail[12]; uint64_t off;
    g_nrg_dao = 0;
    if (size < 24 || blk_read(raw, size - 12, tail, 12)) return 0;
    if (!memcmp(tail, "NER5", 4)) off = be64(tail + 4);
    else if (!memcmp(tail + 4, "NERO", 4)) off = be32(tail + 8);
    else return 0;
    if (off >= size) return 0;
    size_t n = (size_t)(size - off);
    if (n > (4u << 20)) return 0;
    uint8_t *c = xmalloc(n);
    int cnt = 0;
    if (!blk_read(raw, off, c, n)) {
        for (size_t p = 0; p + 8 <= n;) {
            uint32_t sz = be32(c + p + 4);
            if (p + 8 + sz > n) break;
            const uint8_t *b = c + p + 8;
            if (!memcmp(c + p, "ETNF", 4)) for (uint32_t k = 0; k + 20 <= sz && cnt < max; k += 20) t[cnt++] = (ntrk_t){ be32(b + k), be32(b + k + 4), be32(b + k + 8) };
            else if (!memcmp(c + p, "ETN2", 4)) for (uint32_t k = 0; k + 32 <= sz && cnt < max; k += 32) t[cnt++] = (ntrk_t){ be64(b + k), be64(b + k + 8), be32(b + k + 16) };
            else if (!memcmp(c + p, "DAOX", 4) || !memcmp(c + p, "DAOI", 4)) g_nrg_dao = 1;
            else if (!memcmp(c + p, "END!", 4)) break;
            p += 8 + sz;
        }
    }
    free(c);
    return cnt;
}

static int open_disc(blk_t *raw, disc_t *dc) {
    uint64_t size = blk_size(raw);
    ntrk_t nt[99]; int nn = nrg_tracks(raw, size, nt, 99);
    for (int k = 0; k < nn; k++) {                                /* data tracks of a Nero image: layout from the track table */
        unsigned ss, uoff;
        switch (nt[k].mode) {
        case 0: ss = 2048; uoff = 0; break;
        case 2: case 3: case 6: case 0x20: ss = 2336; uoff = 8; break;
        case 5: ss = 2352; uoff = 16; break;
        default: continue;                                        /* audio (7, 0xF) or unknown */
        }
        uint64_t nsec = nt[k].len / ss;
        blk_t *v = blk_sectors(raw, nt[k].off, ss, uoff, nsec);
        if (probe(v, nsec)) {
            for (size_t i = 0; i < sizeof layouts / sizeof *layouts; i++) if (layouts[i].ss == ss && layouts[i].uoff == uoff) dc->lay = &layouts[i];
            if (!dc->lay) dc->lay = &layouts[0];
            dc->v = v; dc->nsec = nsec; dc->base = nt[k].off;
            return 0;
        }
        blk_close(v);
    }
    if (!size) size = (uint64_t)1 << 36;
    for (size_t i = 0; i < sizeof layouts / sizeof *layouts; i++) {
        for (int pre = 0; pre < 2; pre++) {                      /* Nero images may start 150 sectors early */
            uint64_t base = pre ? 150ull * layouts[i].ss : 0;
            if (size <= base) continue;
            uint64_t nsec = (size - base) / layouts[i].ss;
            blk_t *v = blk_sectors(raw, base, layouts[i].ss, layouts[i].uoff, nsec);
            if (layouts[i].ss == 2352 || layouts[i].ss == 2448) {   /* raw sectors start with the 12-byte sync pattern */
                uint8_t sy[12];
                static const uint8_t sync[12] = { 0, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 0 };
                if (blk_read(raw, base + 16ull * layouts[i].ss, sy, 12) || memcmp(sy, sync, 12)) { blk_close(v); continue; }
            }
            if (probe(v, nsec)) { dc->v = v; dc->nsec = nsec; dc->lay = &layouts[i]; dc->base = base; return 0; }
            blk_close(v);
        }
    }
    return -1;
}

/* ------------------------------------------------------------ sessions */
static int cmp_u32(const void *a, const void *b) { uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b; return x < y ? -1 : x > y; }

static size_t find_sessions(blk_t *v, uint64_t nsec, uint32_t **out) {
    uint32_t *pv = NULL, *bea = NULL; size_t np = 0, nb = 0;
    uint8_t *buf = xmalloc(512 * 2048);
    for (uint64_t lba = 0; lba < nsec; lba += 512) {
        size_t cnt = nsec - lba < 512 ? (size_t)(nsec - lba) : 512;
        if (blk_read(v, lba * 2048, buf, cnt * 2048)) {            /* unreadable region: try sector by sector */
            for (size_t i = 0; i < cnt; i++) if (blk_read(v, (lba + i) * 2048, buf + i * 2048, 2048)) memset(buf + i * 2048, 0, 2048);
        }
        for (size_t i = 0; i < cnt; i++) {
            const uint8_t *d = buf + i * 2048;
            if (d[1] == 'C' && !memcmp(d + 1, "CD001", 5) && d[0] == 1 && d[6] == 1 && lba + i >= 16) { pv = xrealloc(pv, (np + 1) * 4); pv[np++] = (uint32_t)(lba + i - 16); }
            else if (d[0] == 0 && !memcmp(d + 1, "BEA01", 5) && lba + i >= 16) { bea = xrealloc(bea, (nb + 1) * 4); bea[nb++] = (uint32_t)(lba + i); }
        }
    }
    free(buf);
    for (size_t i = 0; i < nb; i++) {                               /* UDF-only sessions: BEA01 not following an ISO descriptor set */
        int covered = 0;
        for (size_t k = 0; k < np; k++) if (bea[i] >= pv[k] + 16 && bea[i] <= pv[k] + 16 + 8) covered = 1;
        if (!covered) { pv = xrealloc(pv, (np + 1) * 4); pv[np++] = bea[i] - 16; }
    }
    free(bea);
    qsort(pv, np, 4, cmp_u32);
    size_t w = 0;
    for (size_t i = 0; i < np; i++) if (!w || pv[w - 1] != pv[i]) pv[w++] = pv[i];
    *out = pv;
    return w;
}

/* ----------------------------------------------------------------- ISO 9660 */
typedef struct { uint32_t lba, size; char *path; } dstk_t;
typedef struct { blk_t *v; uint64_t nsec; uint8_t *vis; int has_rr, has_cl, has_xa; } iso_t;

static int64_t iso_date(const uint8_t *p) {
    if (!p[1]) return 0;
    int64_t t = opt_timegm(1900 + p[0], p[1], p[2], p[3], p[4], p[5]);
    int tz = (int8_t)p[6];
    t -= (int64_t)tz * 900;
    return t > 0 ? t : 0;
}

/* Rock Ridge / SUSP: name (NM), child link (CL), relocated (RE). */
static void susp(iso_t *iso, const uint8_t *su, size_t n, char *nm, size_t nmcap, int *cl, uint32_t *cllba, int *re, int depth) {
    for (size_t o = 0; o + 4 <= n;) {
        unsigned len = su[o + 2];
        if (len < 4 || o + len > n) break;
        const uint8_t *e = su + o;
        if (e[0] == 'N' && e[1] == 'M' && len > 5) {
            iso->has_rr = 1;
            if (!(e[4] & 6)) { size_t cur = strlen(nm), add = len - 5; if (cur + add < nmcap) { memcpy(nm + cur, e + 5, add); nm[cur + add] = 0; } }
        } else if (e[0] == 'C' && e[1] == 'L' && len >= 12) { *cl = 1; *cllba = le32(e + 4); iso->has_rr = 1; iso->has_cl = 1; }
        else if (e[0] == 'R' && e[1] == 'E') *re = 1;
        else if (e[0] == 'C' && e[1] == 'E' && len >= 28 && depth < 8) {
            uint32_t lba = le32(e + 4), off = le32(e + 12), cl2 = le32(e + 20);
            if (cl2 <= 2048 && off + cl2 <= 2048 && lba < iso->nsec) {
                uint8_t *blk = xmalloc(2048);
                if (!blk_read(iso->v, (uint64_t)lba * 2048, blk, 2048)) susp(iso, blk + off, cl2, nm, nmcap, cl, cllba, re, depth + 1);
                free(blk);
            }
        } else if (e[0] == 'X' && e[1] == 'A') iso->has_xa = 1;
        o += len;
    }
}

static void ucs2_name(const uint8_t *p, size_t n, char *out) {
    uint8_t *le = xmalloc(n + 2);
    for (size_t i = 0; i + 1 < n; i += 2) { le[i] = p[i + 1]; le[i + 1] = p[i]; }
    utf16le_to_utf8(le, n / 2, out);
    free(le);
}

static int iso_tree(iso_t *iso, const uint8_t *root, int joliet, ents_t *out, int sess) {
    size_t cap = 64, sp = 0;
    dstk_t *stk = xmalloc(cap * sizeof *stk);
    stk[sp++] = (dstk_t){ le32(root + 2), le32(root + 10), xstrdup("") };
    int any = 0;
    while (sp) {
        dstk_t cur = stk[--sp];
        if (cur.lba >= iso->nsec || cur.size == 0 || cur.size > (64u << 20) || (iso->vis[cur.lba >> 3] & (1u << (cur.lba & 7)))) { free(cur.path); continue; }
        iso->vis[cur.lba >> 3] |= (uint8_t)(1u << (cur.lba & 7));
        size_t nb = (cur.size + 2047) / 2048;
        uint8_t *d = xmalloc(nb * 2048);
        if (blk_read(iso->v, (uint64_t)cur.lba * 2048, d, nb * 2048)) { free(d); free(cur.path); continue; }
        any = 1;
        char lastname[512] = ""; int lastmulti = 0;
        for (size_t p = 0; p < cur.size;) {
            unsigned len = d[p];
            if (!len) { p = (p / 2048 + 1) * 2048; continue; }
            if (p + len > nb * 2048 || len < 34) break;
            const uint8_t *r = d + p;
            unsigned flags = r[25], idl = r[32];
            p += len;
            if (33 + idl > len) continue;
            if (idl == 1 && (r[33] == 0 || r[33] == 1)) continue;                   /* . and .. */
            char name[1024]; name[0] = 0;
            int cl = 0, re = 0; uint32_t cllba = 0;
            size_t sul = 33 + idl + ((idl & 1) ? 0 : 1);
            if (!joliet && sul < len) susp(iso, r + sul, len - sul, name, sizeof name - 4, &cl, &cllba, &re, 0);
            if (re) continue;                                                        /* relocated: listed through its CL link */
            if (!name[0]) {
                if (joliet) ucs2_name(r + 33, idl, name);
                else {
                    snprintf(name, sizeof name, "%.*s", (int)idl, (const char *)r + 33);
                    char *sc = strchr(name, ';'); if (sc) *sc = 0;
                    size_t L = strlen(name); if (L > 1 && name[L - 1] == '.') name[L - 1] = 0;
                }
            } else if (joliet) ucs2_name(r + 33, idl, name);
            char *sc = strchr(name, ';'); if (sc && joliet) *sc = 0;
            for (char *c = name; *c; c++) if (*c == '/') *c = '_';
            if (!name[0]) continue;
            if (lastmulti && !strcmp(lastname, name)) { lastmulti = flags & 0x80; continue; }   /* further extents of a multi-extent file */
            snprintf(lastname, sizeof lastname, "%s", name); lastmulti = flags & 0x80;
            char *path = cur.path[0] ? path_join(cur.path, name) : xstrdup(name);
            uint32_t ext = le32(r + 2), size = le32(r + 10);
            int isdir = (flags & 2) != 0;
            if (cl) { isdir = 1; ext = cllba; uint8_t fr[2048]; size = 0; if (ext < iso->nsec && !blk_read(iso->v, (uint64_t)ext * 2048, fr, 2048)) size = le32(fr + 10); }
            if (isdir) {
                ents_add(out, path, 1, iso_date(r + 18), ext, sess);
                if (sp == cap) { cap *= 2; stk = xrealloc(stk, cap * sizeof *stk); }
                stk[sp++] = (dstk_t){ ext, size, path };
            } else { ents_add(out, path, 0, 0, ((uint64_t)ext << 32) | size, sess); free(path); }
        }
        free(d); free(cur.path);
    }
    free(stk);
    return any ? 0 : -1;
}

static void trim(char *s) { size_t n = strlen(s); while (n && (s[n - 1] == ' ' || s[n - 1] == 0)) s[--n] = 0; }

/* returns 0 when an ISO tree was read */
static int iso_session(blk_t *v, uint64_t nsec, uint32_t start, ents_t *out, int sess, sessinfo_t *info) {
    uint8_t d[2048], pvd[2048];
    uint8_t joliet_root[34]; int have_pvd = 0, have_joliet = 0;
    for (uint32_t l = start + 16; l < start + 16 + 32 && l < nsec; l++) {
        if (blk_read(v, (uint64_t)l * 2048, d, sizeof d) || memcmp(d + 1, "CD001", 5)) break;
        if (d[0] == 255) break;
        if (d[0] == 1 && !have_pvd) { memcpy(pvd, d, sizeof pvd); have_pvd = 1; }
        else if (d[0] == 2 && d[88] == '%' && d[89] == '/' && (d[90] == '@' || d[90] == 'C' || d[90] == 'E') && !have_joliet) {
            memcpy(joliet_root, d + 156, 34); have_joliet = 1; info->has_joliet = 1;
        }
    }
    if (!have_pvd) return -1;
    info->has_iso = 1;
    snprintf(info->label, sizeof info->label, "%.32s", (const char *)pvd + 40); trim(info->label);
    iso_t iso; memset(&iso, 0, sizeof iso);
    iso.v = v; iso.nsec = nsec; iso.vis = xcalloc((size_t)(nsec / 8 + 1), 1);
    ents_t tmp = {0};
    int rc = iso_tree(&iso, pvd + 156, 0, &tmp, sess);
    if (rc == 0 && !iso.has_rr && have_joliet) {                 /* no Rock Ridge names: Joliet's are better than 8.3 ones */
        ents_free(&tmp);
        memset(iso.vis, 0, (size_t)(nsec / 8 + 1));
        rc = iso_tree(&iso, joliet_root, 1, &tmp, sess);
    }
    info->has_rr = iso.has_rr; info->has_xa = iso.has_xa;
    if (iso.has_cl) {                                            /* hide the rr_moved holding directory */
        size_t w = 0;
        for (size_t i = 0; i < tmp.n; i++) {
            if (!strcmp(tmp.a[i].path, "rr_moved") || !strcmp(tmp.a[i].path, "RR_MOVED")) { free(tmp.a[i].path); continue; }
            tmp.a[w++] = tmp.a[i];
        }
        tmp.n = w;
    }
    for (size_t i = 0; i < tmp.n; i++) { ents_add(out, tmp.a[i].path, tmp.a[i].isdir, tmp.a[i].mtime, tmp.a[i].id, sess); }
    ents_free(&tmp);
    free(iso.vis);
    return rc;
}

/* ------------------------------------------------ combining the sessions */
static int ent_cmp(const void *a, const void *b) {
    const ent_t *x = a, *y = b;
    int c = strcmp(x->path, y->path);
    return c ? c : x->sess - y->sess;
}
typedef struct { char *path; uint32_t node; } dmap_t;
static int dmap_cmp(const void *a, const void *b) { return strcmp(((const dmap_t *)a)->path, ((const dmap_t *)b)->path); }

static uint32_t ensure_dir(scan_t *s, dmap_t **map, size_t *n, size_t *cap, const char *path, int64_t mt) {
    if (!path[0]) return s->root;
    dmap_t key = { (char *)path, 0 };
    dmap_t *h = bsearch(&key, *map, *n, sizeof **map, dmap_cmp);
    if (h) return h->node;
    const char *sl = strrchr(path, '/');
    char *par = sl ? xstrdup(path) : xstrdup("");
    if (sl) par[sl - path] = 0;
    uint32_t pn = ensure_dir(s, map, n, cap, par, 0);
    free(par);
    uint32_t id = scan_add(s, sl ? sl + 1 : path, pn, N_USED | N_DIR, mt);
    if (*n == *cap) { *cap = *cap ? *cap * 2 : 64; *map = xrealloc(*map, *cap * sizeof **map); }
    /* keep the array sorted: insert at the right position */
    size_t pos = 0; while (pos < *n && strcmp((*map)[pos].path, path) < 0) pos++;
    memmove(*map + pos + 1, *map + pos, (*n - pos) * sizeof **map);
    (*map)[pos] = (dmap_t){ xstrdup(path), id };
    (*n)++;
    return id;
}

static void build_tree(ents_t *all, scan_t *s) {
    qsort(all->a, all->n, sizeof *all->a, ent_cmp);
    s->root = scan_add(s, "", 0, N_USED | N_DIR, 0);
    dmap_t *map = NULL; size_t nm = 0, cm = 0;
    for (size_t i = 0; i < all->n;) {
        size_t j = i;
        while (j < all->n && !strcmp(all->a[j].path, all->a[i].path)) j++;           /* versions of one path, oldest first */
        const ent_t *nw = &all->a[j - 1];
        if (nw->isdir) ensure_dir(s, &map, &nm, &cm, nw->path, nw->mtime);
        else {
            const char *sl = strrchr(nw->path, '/');
            char *par = xstrdup("");
            if (sl) { free(par); par = xstrdup(nw->path); par[sl - nw->path] = 0; }
            const char *base = sl ? sl + 1 : nw->path;
            uint32_t pn = ensure_dir(s, &map, &nm, &cm, par, 0);
            scan_add(s, base, pn, N_USED, 0);
            if (g_sessions == SESS_ALL)                                              /* replaced versions stay visible */
                for (size_t k = i; k + 1 < j; k++) {
                    const ent_t *o = &all->a[k];
                    if (o->isdir || o->id == nw->id) continue;
                    int dup = 0;
                    for (size_t q = i; q < k; q++) if (!all->a[q].isdir && all->a[q].id == o->id) dup = 1;
                    if (dup) continue;
                    char nmv[1100]; snprintf(nmv, sizeof nmv, "%s (session %d)", base, o->sess);
                    scan_add(s, nmv, pn, N_USED, 0);
                }
            free(par);
        }
        i = j;
    }
    for (size_t i = 0; i < nm; i++) free(map[i].path);
    free(map);
}

/* ------------------------------------------------------ recognition */
static int has_path(const ents_t *e, const char *p) {
    for (size_t i = 0; i < e->n; i++) {
        const char *a = e->a[i].path, *b = p;
        while (*a && *b && tolower((unsigned char)*a) == tolower((unsigned char)*b)) { a++; b++; }
        if (!*a && !*b) return 1;
    }
    return 0;
}

static const char *classify(const ents_t *e) {
    if (has_path(e, "VIDEO_TS/VIDEO_TS.IFO") || has_path(e, "VIDEO_TS")) return "DVD-Video";
    if (has_path(e, "BDMV/index.bdmv") || has_path(e, "BDMV")) return has_path(e, "AVCHD") || has_path(e, "BDMV/CLIPINF") ? (has_path(e, "AVCHDTN") ? "AVCHD (Blu-ray structure)" : "Blu-ray Video (BDMV)") : "Blu-ray Video (BDMV)";
    if (has_path(e, "HVDVD_TS")) return "HD DVD Video";
    if (has_path(e, "SVCD/INFO.SVD") || has_path(e, "MPEG2")) return "Super Video CD (SVCD)";
    if (has_path(e, "VCD/INFO.VCD") || has_path(e, "MPEGAV")) return "Video CD (VCD)";
    if (has_path(e, "CDI")) return "CD-i";
    if (has_path(e, "AUDIO_TS")) return "DVD-Audio";
    return "data disc";
}

static const char *capacity_class(uint64_t bytes) {
    if (bytes <= 900ull << 20) return "CD-sized (<= 900 MB)";
    if (bytes <= 4812ull << 20) return "single-layer DVD-sized (<= 4.7 GB)";
    if (bytes <= 8700ull << 20) return "dual-layer DVD-sized (<= 8.5 GB)";
    if (bytes <= 25100ull << 20) return "single-layer Blu-ray / HD DVD-sized (<= 25 GB)";
    if (bytes <= 50200ull << 20) return "dual-layer Blu-ray-sized (<= 50 GB)";
    return "multi-layer Blu-ray (BDXL)-sized (> 50 GB)";
}

typedef struct { sessinfo_t info; ents_t ents; int ok; } sess_t;

/* reads every session of the disc */
static size_t read_sessions(disc_t *dc, sess_t **out) {
    uint32_t *starts; size_t n = find_sessions(dc->v, dc->nsec, &starts);
    sess_t *ss = xcalloc(n ? n : 1, sizeof *ss);
    for (size_t i = 0; i < n; i++) {
        sess_t *x = &ss[i];
        x->info.start = starts[i];
        ents_t iso = {0}, udf = {0};
        sessinfo_t ui; memset(&ui, 0, sizeof ui);
        int ri = iso_session(dc->v, dc->nsec, starts[i], &iso, (int)i + 1, &x->info);
        int ru = udf_session(dc->v, starts[i], dc->nsec, &udf, (int)i + 1, &ui);
        if (ru == 0) { x->info.has_udf = 1; x->info.udf_rev = ui.udf_rev; if (!x->info.label[0]) snprintf(x->info.label, sizeof x->info.label, "%s", ui.label); }
        if (ru == 0 && (ri != 0 || udf.n >= iso.n)) { x->ents = udf; ents_free(&iso); x->ok = 1; snprintf(x->info.fsname, sizeof x->info.fsname, "UDF"); }
        else if (ri == 0) { x->ents = iso; ents_free(&udf); x->ok = 1; snprintf(x->info.fsname, sizeof x->info.fsname, "ISO 9660"); }
        else { ents_free(&iso); ents_free(&udf); }
    }
    free(starts);
    *out = ss;
    return n;
}

static void free_sessions(sess_t *ss, size_t n) { for (size_t i = 0; i < n; i++) ents_free(&ss[i].ents); free(ss); }

int optical_scan(blk_t *raw, scan_t *s) {
    disc_t dc;
    if (open_disc(raw, &dc)) return 1;
    sess_t *ss; size_t n = read_sessions(&dc, &ss);
    ents_t all = {0};
    size_t last = n;
    for (size_t i = 0; i < n; i++) if (ss[i].ok) last = i;
    if (last == n) { free_sessions(ss, n); blk_close(dc.v); return 1; }
    int sn = 0;
    for (size_t i = 0; i < n; i++) {
        if (!ss[i].ok) continue;
        sn++;
        if (g_sessions == SESS_LAST && i != last) continue;
        char pre[32]; snprintf(pre, sizeof pre, "session %d", sn);
        if (g_sessions == SESS_EACH) ents_add(&all, pre, 1, 0, 0, sn);
        for (size_t k = 0; k < ss[i].ents.n; k++) {
            const ent_t *e = &ss[i].ents.a[k];
            if (g_sessions == SESS_EACH) { char *p = path_join(pre, e->path); ents_add(&all, p, e->isdir, e->mtime, e->id, sn); free(p); }
            else ents_add(&all, e->path, e->isdir, e->mtime, e->id, sn);
        }
    }
    VLOG("  optical: %s, %zu session(s), %s\n", dc.lay->name, n, classify(&ss[last].ents));
    build_tree(&all, s);
    ents_free(&all);
    free_sessions(ss, n);
    blk_close(dc.v);
    return 0;
}

int optical_info(blk_t *raw, FILE *o) {
    disc_t dc;
    uint64_t size = blk_size(raw);
    if (open_disc(raw, &dc)) {
        ntrk_t nt[99]; int nn = nrg_tracks(raw, size, nt, 99), audio = 0;
        for (int k = 0; k < nn; k++) if (nt[k].mode == 7 || nt[k].mode == 0xF) audio++;
        if (!nn && g_nrg_dao) {
            fprintf(o, "Audio CD (Nero disc-at-once image, no data track): %llu bytes of CD-DA\n", (unsigned long long)size);
            return 0;
        }
        if (nn && audio == nn) {
            fprintf(o, "Audio CD (Nero image): %d track(s), %llu bytes of CD-DA\n", nn, (unsigned long long)(size));
            return 0;
        }
        if (size && size % 2352 == 0) {                          /* no data filesystem: maybe CD-DA */
            uint8_t sy[12]; static const uint8_t sync[12] = { 0, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 0 };
            if (!blk_read(raw, 0, sy, 12) && memcmp(sy, sync, 12)) {
                uint64_t sec = size / 2352;
                fprintf(o, "Audio CD (raw 2352-byte CD-DA sectors): %llu sectors, about %llu:%02llu minutes\n", (unsigned long long)sec,
                        (unsigned long long)(sec / 75 / 60), (unsigned long long)(sec / 75 % 60));
                return 0;
            }
        }
        return 1;
    }
    sess_t *ss; size_t n = read_sessions(&dc, &ss);
    fprintf(o, "Image layout:  %s, %llu sectors (%.1f MB), %s\n", dc.lay->name, (unsigned long long)dc.nsec, dc.nsec * 2048 / 1048576.0, capacity_class(dc.nsec * 2048));
    fprintf(o, "Sessions:      %zu\n", n);
    const ents_t *lastents = NULL;
    for (size_t i = 0; i < n; i++) {
        const sessinfo_t *x = &ss[i].info;
        fprintf(o, "  session %zu at sector %u: ", i + 1, x->start);
        if (!ss[i].ok) { fprintf(o, "no readable filesystem\n"); continue; }
        lastents = &ss[i].ents;
        fprintf(o, "%s", x->fsname);
        if (x->has_iso) fprintf(o, " [ISO 9660%s%s%s]", x->has_joliet ? " + Joliet" : "", x->has_rr ? " + Rock Ridge" : "", x->has_xa ? " + CD-ROM XA" : "");
        if (x->has_udf) fprintf(o, " [UDF %x.%02x]", x->udf_rev >> 8, x->udf_rev & 0xFF);
        if (x->label[0]) fprintf(o, ", label \"%s\"", x->label);
        fprintf(o, ", %zu entries\n", ss[i].ents.n);
    }
    if (lastents) fprintf(o, "Disc content:  %s\n", classify(lastents));
    free_sessions(ss, n);
    blk_close(dc.v);
    return 0;
}
