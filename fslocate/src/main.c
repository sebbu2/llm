#include "fsl.h"
#include <ctype.h>
#include <errno.h>

typedef struct { char *dev; char *mount; int walk_ok; } src_t;   /* walk_ok: eligible for -t fallback */
static src_t *srcs;
static size_t nsrc;
static int g_fallback;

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
"  fslocate [options] -a [-t]                       scan every mounted local volume\n"
"  fslocate -o DB -l | -S                           list all paths / print statistics (any format)\n"
"  fslocate -o DB [-s] [-i] [-A] [-W|-E|-F|-G|-P] [--] PATTERNS...   search\n"
"\n"
"Sources (read-only; NTFS, FAT/exFAT, ext2/3/4, Btrfs, XFS, HFS/HFS+ are parsed directly):\n"
"  -d, --device DEV[:MNT]  /dev/sdb1:/mnt/usb   disk.img:/img   C:   (MNT = path stored in the db)\n"
"  -a, --auto              all mounted local volumes (raw parsing only)\n"
"  -t, --walk-fallback     volumes of -a, and /dev nodes of -d, that have an unknown filesystem or\n"
"                          cannot be opened (e.g. insufficient rights) fall back to a tree walk\n"
"  -w, --walk DIR          always use the plain directory walk for DIR (POSIX only)\n"
"\n"
"Database:\n"
"  -o, --output FILE       database to create/update (default: fslocate.db)\n"
"  -f, --format FMT        mlocate (default), plocate (native plocate.db, needs a build with libzstd)\n"
"                          or gnu (LOCATE02, cannot be updated in place)\n"
"  -b, --block-size N      plocate format: paths per compressed block (default 32)\n"
"  -n, --fresh             ignore the existing database instead of updating it\n"
"  -x, --exclude PATH      leave PATH and everything below it out (repeatable)\n"
"      --visibility        set mlocate's require-visibility flag\n"
"  -S, --stats             print statistics of the database given with -o, in the format shown at the\n"
"                          end of a scan; GNU/plocate files only know the number of entries\n"
"\n"
"Search (patterns are positional; they imply -s; several patterns are ORed):\n"
"  -s, --search            search mode (without PATTERNS: list everything, like -l)\n"
"  -A, --and               a path must match ALL patterns instead of any one\n"
"  -i, --ignore-case       case-insensitive matching\n"
"  -W, --wildcards         PATTERNS are wildcards (*? only); with a wildcard the whole path must match,\n"
"                          without one it is a substring test (like locate)\n"
"  -E, --extended-regexp   PATTERNS are extended regular expressions\n"
"  -F, --fixed-strings     PATTERNS are strings (default)\n"
"  -G, --basic-regexp      PATTERNS are basic regular expressions\n"
"  -P, --perl-regexp       PATTERNS are Perl regular expressions (common subset, see README)\n"
"  The last of -W -E -F -G -P on the command line wins. Use -- before patterns starting with '-'.\n"
"\n"
"Other:  -l, --list   -v, --verbose   -V, --version   -h, --help\n", o);
}

/* ---- list / search ---- */
typedef struct { const pats_t *pt; size_t hits; } search_t;
static void print_cb(const char *p, void *ud) {
    search_t *s = ud;
    if (pats_match(s->pt, p)) { puts(p); s->hits++; }
}

/* ---- scanning ---- */
static int scan_one(const src_t *sr, db_t *out) {
    scan_t s;
    memset(&s, 0, sizeof s);
    int rc = 1;
    int can_walk = !sr->dev || (sr->walk_ok && g_fallback);
    if (sr->dev) {
        blk_t *b = blk_open(sr->dev);
        if (!b) {
            fsl_warn("cannot open %s (root/Administrator needed for raw devices)%s", sr->dev,
                     can_walk ? "" : sr->walk_ok ? "; use -t to fall back to a tree walk" : "");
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
    if (rc != 0 && can_walk) {
        scan_clear(&s);
        VLOG("  %s: using directory walk\n", sr->mount);
        rc = walk_scan(sr->mount, &s);
        if (rc != 0) fsl_warn("%s: tree walk failed", sr->mount);
    } else if (rc == 1)
        fsl_warn("%s: unsupported filesystem%s", sr->dev ? sr->dev : sr->mount,
                 sr->walk_ok ? " (use -t to fall back to a tree walk)" : "");
    if (rc == 0) {
        VLOG("%s: %zu records\n", sr->mount, s.cnt);
        scan_emit(&s, sr->mount, out);
        db_add_mount(out, sr->mount);
    }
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
    add_src(dev, mnt, !strncmp(a, "/dev/", 5));       /* real device nodes may fall back to a walk with -t */
    free(dev); free(a);
}

/* -iE  ->  -i -E  (only for bundles made purely of flags without arguments) */
static char **expand_bundles(int *argc, char **argv) {
    char **av = xmalloc((size_t)(*argc * 8 + 2) * sizeof *av);
    int n = 0, stop = 0;
    for (int i = 0; i < *argc; i++) {
        const char *a = argv[i];
        if (i == 0 || stop || a[0] != '-' || a[1] == '-' || strlen(a) <= 2 || strspn(a + 1, "aAtSsliInvVhWEFGP") != strlen(a + 1)) {
            if (!strcmp(a, "--")) stop = 1;
            av[n++] = argv[i];
            continue;
        }
        for (const char *c = a + 1; *c; c++) { char *f = xmalloc(3); f[0] = '-'; f[1] = *c; f[2] = 0; av[n++] = f; }
    }
    *argc = n;
    return av;
}

int main(int argc, char **argv) {
    argv = expand_bundles(&argc, argv);
    const char *out = "fslocate.db";
    int fmt = FMT_MLOCATE, block_size = 32, fresh = 0, autoscan = 0, list = 0, search = 0, stats = 0, icase = 0, all = 0, vis = 0;
    int pmode = PM_FIXED;
    char **excl = NULL; size_t nexcl = 0;
    char **pats = NULL; size_t npats = 0;
    int only_pos = 0;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
#define ARG() (++i < argc ? argv[i] : (die("option %s needs an argument", a), (char *)0))
#define IS(s, l) (!strcmp(a, s) || !strcmp(a, l))
        if (only_pos || a[0] != '-' || !a[1]) { pats = xrealloc(pats, (npats + 1) * sizeof *pats); pats[npats++] = argv[i]; }
        else if (!strcmp(a, "--")) only_pos = 1;
        else if (IS("-h", "--help")) { usage(stdout); return 0; }
        else if (IS("-V", "--version")) { puts("fslocate " FSL_VERSION); return 0; }
        else if (IS("-v", "--verbose")) g_verbose = 1;
        else if (IS("-o", "--output")) out = ARG();
        else if (IS("-f", "--format")) {
            const char *f = ARG();
            if (!strcmp(f, "gnu")) fmt = FMT_GNU;
            else if (!strcmp(f, "mlocate")) fmt = FMT_MLOCATE;
            else if (!strcmp(f, "plocate")) fmt = FMT_PLOCATE;
            else die("unknown format '%s' (mlocate|plocate|gnu)", f);
        }
        else if (IS("-b", "--block-size")) { block_size = atoi(ARG()); if (block_size < 1) die("invalid block size"); }
        else if (IS("-n", "--fresh")) fresh = 1;
        else if (IS("-a", "--auto")) autoscan = 1;
        else if (IS("-t", "--walk-fallback")) g_fallback = 1;
        else if (IS("-d", "--device")) add_device_arg(ARG());
        else if (IS("-w", "--walk")) { const char *d = ARG(); add_src(NULL, d, 1); }
        else if (IS("-x", "--exclude")) { excl = xrealloc(excl, (nexcl + 1) * sizeof *excl); excl[nexcl++] = path_norm(ARG()); }
        else if (!strcmp(a, "--visibility")) vis = 1;
        else if (IS("-l", "--list")) list = 1;
        else if (IS("-s", "--search")) search = 1;
        else if (IS("-S", "--stats")) stats = 1;
        else if (IS("-A", "--and")) all = 1;
        else if (IS("-i", "--ignore-case")) icase = 1;
        else if (IS("-W", "--wildcards")) pmode = PM_WILD;
        else if (IS("-E", "--extended-regexp")) pmode = PM_ERE;
        else if (IS("-F", "--fixed-strings")) pmode = PM_FIXED;
        else if (IS("-G", "--basic-regexp")) pmode = PM_BRE;
        else if (IS("-P", "--perl-regexp")) pmode = PM_PERL;
        else { fprintf(stderr, "fslocate: unknown option %s\n\n", a); usage(stderr); return 1; }
    }

    if (npats) search = 1;
    if (list || search || stats) {
        db_t db = {0};
        int dfmt = FMT_MLOCATE;
        int r = db_read_any(out, &db, &dfmt);
        if (r == -2) die("cannot open %s: %s", out, strerror(errno));
        if (r == -3) die("%s is a plocate database but this build has no libzstd (see README)", out);
        if (r == -1) die("%s is damaged", out);
        if (r) die("%s is not a recognized database (mlocate, plocate or GNU locate)", out);
        if (stats) {
            if (db.flat) printf("%s: %zu entries (%s format)\n", out, db.cnt, dfmt == FMT_GNU ? "GNU locate" : "plocate");
            else {
                size_t dirs, files;
                db_counts(&db, &dirs, &files);
                printf("%s: %zu directories, %zu files (mlocate format)\n", out, dirs, files);
            }
            if (!list && !search) return 0;
        }
        if (!db.flat) db_finalize(&db);
        pats_t *pt = search ? pats_new(pats, npats, pmode, icase, all) : NULL;
        search_t s = { pt, 0 };
        db_foreach(&db, print_cb, &s);
        return npats && !s.hits ? 1 : 0;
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

    if (fmt == FMT_PLOCATE && !plocate_available()) die("this build has no libzstd, so -f plocate is unavailable (use -f mlocate and plocate-build)");
    if (!fresh && fmt != FMT_GNU) {
        db_t old = {0};
        int ofmt = FMT_MLOCATE;
        int r = db_read_any(out, &old, &ofmt);
        if (r == 0 && ofmt == FMT_GNU) fsl_warn("%s is in GNU format, which cannot be updated in place; it will be replaced", out);
        else if (r == 0) { VLOG("merging with existing %s (%zu records)\n", out, old.cnt); db_merge_old(&db, &old); }
        else if (r == 1 || r == -1) fsl_warn("%s exists but is not a readable database; it will be replaced", out);
        else if (r == -3) fsl_warn("%s is a plocate database and this build has no libzstd; it will be replaced", out);
        db_free(&old);
    }
    if (nexcl) db_prune(&db, excl, nexcl);
    if (vis) db.require_visibility = 1;
    db_finalize(&db);

    int rc = fmt == FMT_GNU ? gnu_write(out, &db) : fmt == FMT_PLOCATE ? plocate_write(out, &db, block_size) : mlocate_write(out, &db);
    if (rc) die("cannot write %s: %s", out, strerror(errno));
    size_t dirs, files;
    db_counts(&db, &dirs, &files);
    /* same line that -S prints for the finished file */
    if (fmt == FMT_MLOCATE) fprintf(stderr, "%s: %zu directories, %zu files (mlocate format)%s\n", out, dirs, files, bad ? ", some sources failed" : "");
    else fprintf(stderr, "%s: %zu entries (%s format)%s\n", out, dirs + files, fmt == FMT_GNU ? "GNU locate" : "plocate", bad ? ", some sources failed" : "");
    return bad ? 2 : 0;
}
