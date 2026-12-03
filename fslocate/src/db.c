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

/* ------------------------------------------------ GNU locate (LOCATE02) */
typedef struct { FILE *f; char *prev; size_t cap; int prevpre; } gnu_ctx;

static void gnu_cb(const char *path, void *ud) {
    gnu_ctx *g = ud;
    int pre = 0;
    while (g->prev[pre] && g->prev[pre] == path[pre]) pre++;
    int diff = pre - g->prevpre;
    if (diff > 127 || diff < -127) { fputc(0x80, g->f); fputc((diff >> 8) & 0xFF, g->f); fputc(diff & 0xFF, g->f); }
    else fputc(diff & 0xFF, g->f);
    fputs(path + pre, g->f); fputc(0, g->f);
    size_t n = strlen(path) + 1;
    if (n > g->cap) { g->cap = n * 2; g->prev = xrealloc(g->prev, g->cap); }
    memcpy(g->prev, path, n);
    g->prevpre = pre;
}

int gnu_write(const char *file, db_t *db) {
    char *tmp;
    FILE *f = fsl_open_tmp(file, &tmp);
    if (!f) { free(tmp); return -1; }
    setvbuf(f, NULL, _IOFBF, 1 << 20);
    fwrite("\0LOCATE02", 1, 9, f);
    fputc(0, f);
    gnu_ctx g = { f, xmalloc(64), 64, 0 };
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
}

int gnu_read(const char *file, db_t *db) {
    FILE *f = fopen(file, "rb");
    if (!f) return -2;
    buf_t b = {0};
    static uint8_t tmp[1 << 16];
    size_t n;
    while ((n = fread(tmp, 1, sizeof tmp, f)) > 0) buf_put(&b, tmp, n);
    fclose(f);
    if (b.len < 10 || memcmp(b.p, "\0LOCATE02\0", 10)) { free(b.p); return 1; }
    size_t p = 10;
    char *cur = xmalloc(1); size_t cap = 1; cur[0] = 0;
    long pre = 0;
    while (p < b.len) {
        int diff = (int8_t)b.p[p++];
        if (diff == -128) {                                   /* 0x80: 16-bit big-endian offset follows */
            if (p + 2 > b.len) break;
            diff = (int16_t)((b.p[p] << 8) | b.p[p + 1]);
            p += 2;
        }
        pre += diff;
        const uint8_t *e = memchr(b.p + p, 0, b.len - p);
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
    if (n >= 10 && !memcmp(m, "\0LOCATE02\0", 10)) { *fmt = FMT_GNU; return gnu_read(file, db); }
    if (n >= 8 && !memcmp(m, "\0plocate", 8)) { *fmt = FMT_PLOCATE; return plocate_read(file, db); }
    return 1;
}
