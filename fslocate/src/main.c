#include "fsl.h"
#include <ctype.h>
#include <errno.h>

typedef struct { char *dev; char *mount; int walk_ok; } src_t;
static src_t *srcs;
static size_t nsrc;

static void add_src(const char *dev, const char *mount, int walk_ok) {
    srcs = xrealloc(srcs, (nsrc + 1) * sizeof *srcs);
    srcs[nsrc].dev = dev ? xstrdup(dev) : NULL;
    srcs[nsrc].mount = path_norm(mount);
    srcs[nsrc].walk_ok = walk_ok;
    nsrc++;
}

static void usage(FILE *o) {
    fputs(
"fslocate " FSL_VERSION " - build/update a locate database from raw filesystem metadata\n"
"\n"
"Usage:\n"
"  fslocate [options] -d DEVICE[:MOUNTPOINT] ...    scan volumes / images\n"
"  fslocate [options] -a                            scan every mounted local volume\n"
"  fslocate -o DB -l | -s TEXT [-i]                 list / search a database\n"
"\n"
"Sources (read-only; NTFS, FAT12/16/32 and exFAT are parsed directly):\n"
"  -d, --device DEV[:MNT]  /dev/sdb1:/mnt/usb   disk.img:/img   C:   (MNT = path stored in the db)\n"
"  -a, --auto              all mounted local volumes; unknown filesystems fall back to a tree walk\n"
"  -w, --walk DIR          force the plain directory walk for DIR (POSIX only)\n"
"\n"
"Database:\n"
"  -o, --output FILE       database to create/update (default: fslocate.db)\n"
"  -f, --format FMT        mlocate (default; plocate-build can convert it) or gnu (LOCATE02)\n"
"  -n, --fresh             ignore the existing database instead of updating it\n"
"  -x, --exclude PATH      leave PATH and everything below it out (repeatable)\n"
"      --visibility        set mlocate's require-visibility flag\n"
"\n"
"Other:  -l, --list   -s, --search TEXT   -i (case-insensitive search)   -v   -V   -h\n", o);
}

/* ---- list / search ---- */
typedef struct { const char *needle; int icase; size_t hits; } search_t;

static int contains(const char *h, const char *n, int icase) {
    if (!icase) return strstr(h, n) != NULL;
    size_t nl = strlen(n);
    for (; *h; h++) {
        size_t i = 0;
        while (i < nl && h[i] && tolower((unsigned char)h[i]) == tolower((unsigned char)n[i])) i++;
        if (i == nl) return 1;
    }
    return 0;
}
static void print_cb(const char *p, void *ud) {
    search_t *s = ud;
    if (!s->needle || contains(p, s->needle, s->icase)) { puts(p); s->hits++; }
}

/* ---- scanning ---- */
static int scan_one(const src_t *sr, db_t *out) {
    scan_t s;
    memset(&s, 0, sizeof s);
    int rc = 1;
    if (sr->dev) {
        blk_t *b = blk_open(sr->dev);
        if (!b) {
            fsl_warn("cannot open %s (root/Administrator needed for raw devices)", sr->dev);
            rc = -1;
        } else {
            static int (*const backends[])(blk_t *, scan_t *) = { ntfs_scan, fat_scan, ext_scan, btrfs_scan, xfs_scan, hfs_scan };
            for (size_t k = 0; k < sizeof backends / sizeof *backends; k++) {
                rc = backends[k](b, &s);
                if (rc != 1) break;
                scan_clear(&s);
            }
            blk_close(b);
        }
    }
    if (rc != 0 && sr->walk_ok) {
        scan_clear(&s);
        VLOG("  %s: using directory walk\n", sr->mount);
        rc = walk_scan(sr->mount, &s);
    }
    if (rc == 0) {
        VLOG("%s: %zu records\n", sr->mount, s.cnt);
        scan_emit(&s, sr->mount, out);
        db_add_mount(out, sr->mount);
    } else if (rc == 1) fsl_warn("%s: unsupported filesystem (use --auto to fall back to a tree walk)", sr->dev ? sr->dev : sr->mount);
    scan_clear(&s);
    return rc;
}

static void add_device_arg(const char *arg) {
    char *a = xstrdup(arg), *mnt = NULL;
    char *c = strrchr(a, ':');
    if (c && c - a > 1 && (c[1] == '/' || c[1] == '\\')) { *c = 0; mnt = c + 1; }
#ifdef _WIN32
    if (isalpha((unsigned char)a[0]) && a[1] == ':' && (!a[2] || ((a[2] == '\\' || a[2] == '/') && !a[3]))) {
        char dev[8] = { '\\', '\\', '.', '\\', a[0], ':', 0 }, m[4] = { a[0], ':', '/', 0 };
        add_src(dev, mnt ? mnt : m, 0);
        free(a);
        return;
    }
#endif
    char *dev = raw_dev_path(a);
    if (!mnt) {
        vol_t *v; size_t n;
        vols_enum(&v, &n);
        for (size_t i = 0; i < n && !mnt; i++) if (!strcmp(v[i].device, a)) mnt = v[i].mount;
        if (!mnt) die("no mount point known for %s; give it as DEVICE:MOUNTPOINT", a);
    }
    add_src(dev, mnt, 0);
    free(dev); free(a);
}

int main(int argc, char **argv) {
    const char *out = "fslocate.db", *search = NULL;
    int gnu = 0, fresh = 0, autoscan = 0, list = 0, icase = 0, vis = 0;
    char **excl = NULL; size_t nexcl = 0;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
#define ARG() (++i < argc ? argv[i] : (die("option %s needs an argument", a), (char *)0))
#define IS(s, l) (!strcmp(a, s) || !strcmp(a, l))
        if (IS("-h", "--help")) { usage(stdout); return 0; }
        else if (IS("-V", "--version")) { puts("fslocate " FSL_VERSION); return 0; }
        else if (IS("-v", "--verbose")) g_verbose = 1;
        else if (IS("-o", "--output")) out = ARG();
        else if (IS("-f", "--format")) {
            const char *f = ARG();
            if (!strcmp(f, "gnu")) gnu = 1;
            else if (!strcmp(f, "mlocate") || !strcmp(f, "plocate")) gnu = 0;
            else die("unknown format '%s' (mlocate|gnu)", f);
        }
        else if (IS("-n", "--fresh")) fresh = 1;
        else if (IS("-a", "--auto")) autoscan = 1;
        else if (IS("-d", "--device")) add_device_arg(ARG());
        else if (IS("-w", "--walk")) { const char *d = ARG(); add_src(NULL, d, 1); }
        else if (IS("-x", "--exclude")) { excl = xrealloc(excl, (nexcl + 1) * sizeof *excl); excl[nexcl++] = path_norm(ARG()); }
        else if (!strcmp(a, "--visibility")) vis = 1;
        else if (IS("-l", "--list")) list = 1;
        else if (IS("-s", "--search")) { search = ARG(); list = 1; }
        else if (!strcmp(a, "-i")) icase = 1;
        else { fprintf(stderr, "fslocate: unknown option %s\n\n", a); usage(stderr); return 1; }
    }

    if (list) {
        db_t db = {0};
        int r = mlocate_read(out, &db);
        if (r == -2) die("cannot open %s: %s", out, strerror(errno));
        if (r) die("%s is not an mlocate-format database", out);
        db_finalize(&db);
        search_t s = { search, icase, 0 };
        db_foreach(&db, print_cb, &s);
        return search && !s.hits ? 1 : 0;
    }

    if (autoscan) {
        vol_t *v; size_t n;
        if (vols_enum(&v, &n)) die("cannot enumerate mounted volumes");
        for (size_t i = 0; i < n; i++) {
            char *raw = raw_dev_path(v[i].device);
            VLOG("volume %s on %s (%s)\n", v[i].device, v[i].mount, v[i].fstype);
            add_src(raw, v[i].mount, 1);
            free(raw);
        }
    }
    if (!nsrc) { usage(stderr); return 1; }

    db_t db = {0};
    size_t ok = 0, bad = 0;
    for (size_t i = 0; i < nsrc; i++) (scan_one(&srcs[i], &db) == 0 ? ok++ : bad++);
    if (!ok) die("nothing could be scanned");

    if (!fresh && !gnu) {
        db_t old = {0};
        int r = mlocate_read(out, &old);
        if (r == 0) { VLOG("merging with existing %s (%zu directories)\n", out, old.cnt); db_merge_old(&db, &old); }
        else if (r == 1) fsl_warn("%s exists but is not an mlocate database; it will be replaced", out);
        db_free(&old);
    }
    if (nexcl) db_prune(&db, excl, nexcl);
    if (vis) db.require_visibility = 1;
    db_finalize(&db);

    int rc = gnu ? gnu_write(out, &db) : mlocate_write(out, &db);
    if (rc) die("cannot write %s: %s", out, strerror(errno));
    size_t dirs, files;
    db_counts(&db, &dirs, &files);
    fprintf(stderr, "%s: %zu directories, %zu files (%s format)%s\n", out, dirs, files,
            gnu ? "GNU locate" : "mlocate", bad ? ", some sources failed" : "");
    return bad ? 2 : 0;
}
