#include "fsl.h"
#include <errno.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#endif

/* ----------------------------------------------------------- model */
dirrec_t *db_add(db_t *db) {
    if (db->cnt == db->cap) {
        db->cap = db->cap ? db->cap * 2 : 1024;
        db->d = xrealloc(db->d, db->cap * sizeof *db->d);
    }
    dirrec_t *r = &db->d[db->cnt++];
    memset(r, 0, sizeof *r);
    return r;
}

void db_add_mount(db_t *db, const char *m) {
    for (size_t i = 0; i < db->nmounts; i++) if (!strcmp(db->mounts[i], m)) return;
    db->mounts = xrealloc(db->mounts, (db->nmounts + 1) * sizeof *db->mounts);
    db->mounts[db->nmounts++] = xstrdup(m);
}

void db_free(db_t *db) {
    for (size_t i = 0; i < db->cnt; i++) { free(db->d[i].path); free(db->d[i].ents); }
    for (size_t i = 0; i < db->nmounts; i++) free(db->mounts[i]);
    free(db->d); free(db->mounts);
    memset(db, 0, sizeof *db);
}

static int rec_cmp(const void *a, const void *b) {
    const dirrec_t *x = a, *y = b;
    int c = path_cmp(x->path, y->path);
    return c ? c : y->fresh - x->fresh;     /* fresh data wins over old data */
}

void db_finalize(db_t *db) {
    qsort(db->d, db->cnt, sizeof *db->d, rec_cmp);
    size_t w = 0;
    for (size_t r = 0; r < db->cnt; r++) {
        if (w && !strcmp(db->d[w - 1].path, db->d[r].path)) { free(db->d[r].path); free(db->d[r].ents); continue; }
        db->d[w++] = db->d[r];
    }
    db->cnt = w;
}

void db_prune(db_t *db, char **pfx, size_t n) {
    size_t w = 0;
    for (size_t r = 0; r < db->cnt; r++) {
        int drop = 0;
        for (size_t i = 0; i < n && !drop; i++) drop = path_under(db->d[r].path, pfx[i]);
        if (drop) { free(db->d[r].path); free(db->d[r].ents); continue; }
        db->d[w++] = db->d[r];
    }
    db->cnt = w;
}

/* Keep old records unless this run rescanned the volume that owns them. */
void db_merge_old(db_t *nw, db_t *old) {
    for (size_t i = 0; i < old->cnt; i++) {
        dirrec_t *r = &old->d[i];
        size_t olen = 0;
        for (size_t k = 0; k < old->nmounts; k++)
            if (path_under(r->path, old->mounts[k]) && strlen(old->mounts[k]) > olen) olen = strlen(old->mounts[k]);
        int drop = 0;
        for (size_t k = 0; k < nw->nmounts && !drop; k++)
            drop = path_under(r->path, nw->mounts[k]) && strlen(nw->mounts[k]) >= olen;
        if (drop) { free(r->path); free(r->ents); }
        else { *db_add(nw) = *r; }
        r->path = NULL; r->ents = NULL;
    }
    for (size_t k = 0; k < old->nmounts; k++) db_add_mount(nw, old->mounts[k]);
    nw->require_visibility |= old->require_visibility;
}

/* Take over everything from a database read for conversion (no rescan). */
void db_merge_old_all(db_t *nw, db_t *old) {
    for (size_t i = 0; i < old->cnt; i++) { *db_add(nw) = old->d[i]; old->d[i].path = NULL; old->d[i].ents = NULL; }
    for (size_t k = 0; k < old->nmounts; k++) db_add_mount(nw, old->mounts[k]);
    nw->require_visibility |= old->require_visibility;
    nw->flat = old->flat;
}

void db_foreach(const db_t *db, path_cb cb, void *ud) {
    for (size_t i = 0; i < db->cnt; i++) {
        const dirrec_t *r = &db->d[i];
        cb(r->path, ud);
        size_t off = 0;
        while (off < r->len) {
            uint8_t type = r->ents[off];
            const char *name = (const char *)r->ents + off + 1;
            size_t nl = strlen(name);
            if (type == 0) { char *full = path_join(r->path, name); cb(full, ud); free(full); }
            off += 2 + nl;
        }
    }
}

void db_counts(const db_t *db, size_t *dirs, size_t *files) {
    *dirs = db->cnt; *files = 0;
    for (size_t i = 0; i < db->cnt; i++) {
        size_t off = 0;
        while (off < db->d[i].len) {
            if (db->d[i].ents[off] == 0) (*files)++;
            off += 2 + strlen((const char *)db->d[i].ents + off + 1);
        }
    }
}

/* --------------------------------------------------- mlocate format
 * magic "\0mlocate", u32be conf size, u8 version(0), u8 require_visibility,
 * 2 pad, root path\0, conf block, then per directory:
 * u64be sec, u32be nsec, u32 pad, path\0, { u8 type, name\0 }*, u8 2 (end).
 * Our own conf group "fslocate_mounts" remembers which volumes the file covers. */
#define CONF_VAR "fslocate_mounts"

static uint32_t be32(const uint8_t *p) { return ((uint32_t)p[0] << 24) | (p[1] << 16) | (p[2] << 8) | p[3]; }
static uint64_t be64(const uint8_t *p) { return ((uint64_t)be32(p) << 32) | be32(p + 4); }

int mlocate_read(const char *file, db_t *db) {
    FILE *f = fopen(file, "rb");
    if (!f) return -2;
    buf_t b = {0};
    static uint8_t tmp[1 << 16];
    size_t n;
    while ((n = fread(tmp, 1, sizeof tmp, f)) > 0) buf_put(&b, tmp, n);
    fclose(f);
    const uint8_t *p = b.p, *end = b.p + b.len;
    if (b.len < 17 || memcmp(p, "\0mlocate", 8) || p[12] != 0) { free(b.p); return 1; }
    uint32_t conf = be32(p + 8);
    db->require_visibility = p[13];
    const uint8_t *q = p + 16;
    const uint8_t *e = memchr(q, 0, (size_t)(end - q));
    if (!e) { free(b.p); return 1; }
    char *root = xstrdup((const char *)q);
    q = e + 1;
    if ((uint64_t)conf > (uint64_t)(end - q)) { free(root); free(b.p); return 1; }
    const uint8_t *cp = q, *cend = q + conf;
    int have_mounts = 0;
    while (cp < cend) {
        e = memchr(cp, 0, (size_t)(cend - cp));
        if (!e) break;
        int mine = !strcmp((const char *)cp, CONF_VAR);
        cp = e + 1;
        while (cp < cend && *cp) {
            e = memchr(cp, 0, (size_t)(cend - cp));
            if (!e) { cp = cend; break; }
            if (mine) { db_add_mount(db, (const char *)cp); have_mounts = 1; }
            cp = e + 1;
        }
        cp++;
    }
    if (!have_mounts) db_add_mount(db, root);
    free(root);
    q = cend;
    while (q + 16 <= end) {
        uint64_t sec = be64(q); uint32_t nsec = be32(q + 8);
        q += 16;
        e = memchr(q, 0, (size_t)(end - q));
        if (!e) break;
        char *path = xstrdup((const char *)q);
        q = e + 1;
        const uint8_t *st = q;
        int ok = 0;
        while (q < end) {
            uint8_t type = *q;
            if (type == 2) { ok = 1; break; }
            e = memchr(q + 1, 0, (size_t)(end - q - 1));
            if (!e) break;
            q = e + 1;
        }
        if (!ok) { free(path); break; }
        dirrec_t *r = db_add(db);
        r->path = path; r->sec = sec; r->nsec = nsec;
        r->len = (size_t)(q - st);
        r->ents = xmalloc(r->len ? r->len : 1);
        memcpy(r->ents, st, r->len);
        q++;
    }
    free(b.p);
    return 0;
}

FILE *fsl_open_tmp(const char *file, char **tmpname) {
    size_t n = strlen(file);
    char *t = xmalloc(n + 8);
    memcpy(t, file, n); memcpy(t + n, ".tmp", 5);
    *tmpname = t;
#ifdef _WIN32
    return fopen(t, "wb");
#else
    int fd = open(t, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    return fd < 0 ? NULL : fdopen(fd, "wb");
#endif
}

int fsl_commit_tmp(FILE *f, const char *tmp, const char *file, int err) {
    if (ferror(f)) err = 1;
    if (fclose(f)) err = 1;
    if (!err) {
#ifdef _WIN32
        if (!MoveFileExA(tmp, file, MOVEFILE_REPLACE_EXISTING)) err = 1;
#else
        if (rename(tmp, file)) err = 1;
#endif
    }
    if (err) remove(tmp);
    return err ? -1 : 0;
}

static void w32(FILE *f, uint32_t v) {
    uint8_t b[4] = { (uint8_t)(v >> 24), (uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v };
    fwrite(b, 1, 4, f);
}

int mlocate_write(const char *file, db_t *db) {
    char *tmp;
    FILE *f = fsl_open_tmp(file, &tmp);
    if (!f) { free(tmp); return -1; }
    setvbuf(f, NULL, _IOFBF, 1 << 20);

    buf_t conf = {0};
    buf_put(&conf, CONF_VAR, sizeof CONF_VAR);          /* includes NUL */
    for (size_t i = 0; i < db->nmounts; i++) buf_put(&conf, db->mounts[i], strlen(db->mounts[i]) + 1);
    buf_putc(&conf, 0);

    fwrite("\0mlocate", 1, 8, f);
    w32(f, (uint32_t)conf.len);
    fputc(0, f); fputc(db->require_visibility ? 1 : 0, f); fputc(0, f); fputc(0, f);
    fputs("/", f); fputc(0, f);
    fwrite(conf.p, 1, conf.len, f);
    free(conf.p);

    for (size_t i = 0; i < db->cnt; i++) {
        const dirrec_t *r = &db->d[i];
        w32(f, (uint32_t)(r->sec >> 32)); w32(f, (uint32_t)r->sec);
        w32(f, r->nsec); w32(f, 0);
        fwrite(r->path, 1, strlen(r->path) + 1, f);
        fwrite(r->ents, 1, r->len, f);
        fputc(2, f);
    }
    int rc = fsl_commit_tmp(f, tmp, file, 0);
    free(tmp);
    return rc;
}

/* ------------------------------------------------ GNU locate (LOCATE02) / slocate
 * Both are one front-coded stream: an offset-differential byte (signed; 0x80 + big-endian
 * 16-bit for larger jumps) followed by the NUL-terminated suffix. LOCATE02 starts with the
 * dummy entry "LOCATE02". slocate starts with the 2 bytes '0'|'1' (security level) and NUL,
 * and its first entry has no differential byte. */
typedef struct { FILE *f; char *prev; size_t cap; int prevpre; int first_raw; } gnu_ctx;

static void gnu_cb(const char *path, void *ud) {
    gnu_ctx *g = ud;
    int pre = 0;
    if (g->first_raw) {
        g->first_raw = 0;
        fputs(path, g->f); fputc(0, g->f);
    } else {
        while (g->prev[pre] && g->prev[pre] == path[pre]) pre++;
        int diff = pre - g->prevpre;
        if (diff > 127 || diff < -127) { fputc(0x80, g->f); fputc((diff >> 8) & 0xFF, g->f); fputc(diff & 0xFF, g->f); }
        else fputc(diff & 0xFF, g->f);
        fputs(path + pre, g->f); fputc(0, g->f);
    }
    size_t n = strlen(path) + 1;
    if (n > g->cap) { g->cap = n * 2; g->prev = xrealloc(g->prev, g->cap); }
    memcpy(g->prev, path, n);
    g->prevpre = pre;
}

int gnu_write(const char *file, db_t *db, int slocate) {
    char *tmp;
    FILE *f = fsl_open_tmp(file, &tmp);
    if (!f) { free(tmp); return -1; }
    setvbuf(f, NULL, _IOFBF, 1 << 20);
    if (slocate) { fputc(db->require_visibility ? '1' : '0', f); fputc(0, f); }
    else { fwrite("\0LOCATE02", 1, 9, f); fputc(0, f); }
    gnu_ctx g = { f, xmalloc(64), 64, 0, slocate };
    g.prev[0] = 0;
    db_foreach(db, gnu_cb, &g);
    free(g.prev);
    int rc = fsl_commit_tmp(f, tmp, file, 0);
    free(tmp);
    return rc;
}

/* ----------------------------------------------- GNU locate reader + detection */
static void flat_add(db_t *db, const char *path) {
    dirrec_t *r = db_add(db);
    r->path = xstrdup(path);
    r->flat = 1;
}

int gnu_read(const char *file, db_t *db, int *fmt) {
    FILE *f = fopen(file, "rb");
    if (!f) return -2;
    buf_t b = {0};
    static uint8_t tmp[1 << 16];
    size_t n;
    while ((n = fread(tmp, 1, sizeof tmp, f)) > 0) buf_put(&b, tmp, n);
    fclose(f);
    size_t p;
    int first_raw = 0;
    if (b.len >= 10 && !memcmp(b.p, "\0LOCATE02\0", 10)) { p = 10; *fmt = FMT_GNU; }
    else if (b.len >= 2 && (b.p[0] == '0' || b.p[0] == '1') && b.p[1] == 0) {
        p = 2; first_raw = 1; *fmt = FMT_SLOCATE;
        db->require_visibility = b.p[0] == '1';
    } else { free(b.p); return 1; }
    char *cur = xmalloc(1); size_t cap = 1; cur[0] = 0;
    long pre = 0;
    while (p < b.len) {
        if (first_raw) first_raw = 0;                         /* slocate: first entry has an implicit count of 0 */
        else {
            int diff = (int8_t)b.p[p++];
            if (diff == -128) {                               /* 0x80: 16-bit big-endian offset follows */
                if (p + 2 > b.len) break;
                diff = (int16_t)((b.p[p] << 8) | b.p[p + 1]);
                p += 2;
            }
            pre += diff;
        }
        const uint8_t *e = p < b.len ? memchr(b.p + p, 0, b.len - p) : NULL;
        if (!e || pre < 0 || (size_t)pre > strlen(cur)) break;
        size_t sl = (size_t)(e - (b.p + p));
        if ((size_t)pre + sl + 1 > cap) { cap = ((size_t)pre + sl + 1) * 2; cur = xrealloc(cur, cap); }
        memcpy(cur + pre, b.p + p, sl);
        cur[pre + sl] = 0;
        flat_add(db, cur);
        p = (size_t)(e - b.p) + 1;
    }
    free(cur); free(b.p);
    db->flat = 1;
    return 0;
}

int db_read_any(const char *file, db_t *db, int *fmt) {
    FILE *f = fopen(file, "rb");
    if (!f) return -2;
    uint8_t m[10] = {0};
    size_t n = fread(m, 1, sizeof m, f);
    fclose(f);
    if (n >= 8 && !memcmp(m, "\0mlocate", 8)) { *fmt = FMT_MLOCATE; return mlocate_read(file, db); }
    if ((n >= 10 && !memcmp(m, "\0LOCATE02\0", 10)) || (n >= 2 && (m[0] == '0' || m[0] == '1') && m[1] == 0)) return gnu_read(file, db, fmt);
    if (n >= 8 && !memcmp(m, "\0plocate", 8)) { *fmt = FMT_PLOCATE; return plocate_read(file, db); }
    return 1;
}

/* ------------------------------------------------------------ unflatten
 * Flat formats (GNU, slocate, plocate) only list paths. For an mlocate output we
 * rebuild directory records: a path that is the parent of another one is a
 * directory; a leaf is taken for a file (an empty directory cannot be told apart). */
static int cmp_pp(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }
static const char **g_unf_paths; static const size_t *g_unf_noff;
static int cmp_child(const void *a, const void *b) {
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return strcmp(g_unf_paths[x] + g_unf_noff[x], g_unf_paths[y] + g_unf_noff[y]);
}

static int split_parent(const char *p, size_t *plen, size_t *noff) {
    size_t n = strlen(p);
    if (n == 0 || (n == 1 && p[0] == '/') || (n == 3 && p[1] == ':' && p[2] == '/')) return 0;
    const char *s = strrchr(p, '/');
    if (!s) return 0;
    size_t k = (size_t)(s - p);
    if (k == n - 1) return 0;
    *plen = k == 0 ? 1 : (k == 2 && p[1] == ':') ? 3 : k;
    *noff = k + 1;
    return 1;
}

void db_unflatten(db_t *db) {
    db->flat = 0;
    size_t nfl = 0;
    for (size_t i = 0; i < db->cnt; i++) if (db->d[i].flat) nfl++;
    if (!nfl) return;
    char **paths = xmalloc(nfl * sizeof *paths);
    size_t k = 0, w = 0;
    for (size_t i = 0; i < db->cnt; i++) {
        if (db->d[i].flat) { paths[k++] = db->d[i].path; free(db->d[i].ents); }
        else db->d[w++] = db->d[i];
    }
    db->cnt = w;
    qsort(paths, k, sizeof *paths, cmp_pp);
    size_t u = 0;
    for (size_t i = 0; i < k; i++) {
        if (u && !strcmp(paths[u - 1], paths[i])) free(paths[i]); else paths[u++] = paths[i];
    }
    k = u;

    int64_t *par = xmalloc(k * sizeof *par);
    size_t *noff = xmalloc(k * sizeof *noff);
    uint32_t *cnt = xcalloc(k + 1, sizeof *cnt);
    for (size_t i = 0; i < k; i++) {
        size_t pl, no;
        par[i] = -1; noff[i] = 0;
        if (!split_parent(paths[i], &pl, &no)) continue;
        char *pp = xmalloc(pl + 1);
        memcpy(pp, paths[i], pl); pp[pl] = 0;
        char **hit = bsearch(&pp, paths, k, sizeof *paths, cmp_pp);
        free(pp);
        if (hit) { par[i] = hit - paths; noff[i] = no; cnt[par[i] + 1]++; }
    }
    for (size_t i = 0; i < k; i++) cnt[i + 1] += cnt[i];
    uint32_t *ord = xmalloc((k ? k : 1) * sizeof *ord);
    for (size_t i = 0; i < k; i++) if (par[i] >= 0) ord[cnt[par[i]]++] = (uint32_t)i;
    g_unf_paths = (const char **)paths; g_unf_noff = noff;
    for (size_t p = 0; p < k; p++) {
        size_t b = p ? cnt[p - 1] : 0, e = cnt[p];
        if (e - b > 1) qsort(ord + b, e - b, sizeof *ord, cmp_child);
    }
    for (size_t p = 0; p < k; p++) {
        size_t b = p ? cnt[p - 1] : 0, e = cnt[p];
        if (e == b && par[p] >= 0) continue;                      /* a file: listed in its parent */
        buf_t eb = {0};
        for (size_t j = b; j < e; j++) {
            uint32_t c = ord[j];
            size_t cb = c ? cnt[c - 1] : 0, ce = cnt[c];
            buf_putc(&eb, ce > cb ? 1 : 0);
            buf_put(&eb, paths[c] + noff[c], strlen(paths[c] + noff[c]) + 1);
        }
        dirrec_t *r = db_add(db);
        r->path = xstrdup(paths[p]);
        r->ents = eb.p; r->len = eb.len; r->fresh = 0;
    }
    for (size_t i = 0; i < k; i++) free(paths[i]);
    free(paths); free(par); free(noff); free(cnt); free(ord);
}
