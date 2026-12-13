#include "fsl.h"
#include <ctype.h>
#include <errno.h>

typedef struct { char *dev; char **devs; size_t ndevs; char *mount; int walk_ok; int disk; } src_t;   /* walk_ok: eligible for -t fallback; disk: whole disk with a partition table */
static src_t *srcs;
static size_t nsrc;
static int g_fallback;

static void add_src(const char *dev, const char *mount, int walk_ok);
static void add_disk(const char *dev, const char *mount);
static void add_src(const char *dev, const char *mount, int walk_ok) {
    srcs = xrealloc(srcs, (nsrc + 1) * sizeof *srcs);
    srcs[nsrc].dev = dev ? xstrdup(dev) : NULL;
    srcs[nsrc].mount = path_norm(mount);
    srcs[nsrc].walk_ok = walk_ok;
    srcs[nsrc].disk = 0;
    srcs[nsrc].devs = NULL; srcs[nsrc].ndevs = 0;
    nsrc++;
}

static void add_disk(const char *dev, const char *mount) {
    add_src(dev, mount, 0);
    srcs[nsrc - 1].disk = 1;
}

static void usage(FILE *o) {
    fputs(
"fslocate " FSL_VERSION " - build/update a locate database from raw filesystem metadata\n"
"\n"
"Usage:\n"
"  fslocate [options] -d DEVICE[:MOUNTPOINT] ...    scan volumes / images\n"
"  fslocate [options] -a [-t]                       scan every mounted local volume\n"
"  fslocate -I OLD -o NEW -f FMT                    convert a database (add sources to update it too)\n"
"  fslocate -o DB -l | -S                           list all paths / print statistics (any format)\n"
"  fslocate -o DB [-s] [-i] [-A] [-W|-E|-F|-G|-P] [--] PATTERNS...   search\n"
"\n"
"Sources (read-only; NTFS, FAT/exFAT, ext2/3/4, Btrfs, XFS, HFS/HFS+ are parsed directly):\n"
"  -d, --device DEV[:MNT]  /dev/sdb1:/mnt/usb   disk.img:/img   C:   (MNT = path stored in the db)\n"
"                          Several devices of one pool (ZFS mirror/raidz): -d dev1,dev2,dev3:MNT\n"
"  -D, --disk DEV[:MNT]    a whole disk or disk image: every partition (MBR, GPT, Apple map) with a\n"
"                          supported filesystem is scanned as MNT/<partition name> (MNT defaults to /)\n"
"  -a, --auto              all mounted local volumes (raw parsing only)\n"
"      CD/DVD/BD/HD DVD images and drives (ISO 9660 + Joliet + Rock Ridge, UDF 1.02-2.60; 2048/2352/2336/2448-byte\n"
"      sectors) are read like any other volume; for multi-session discs:\n"
"      --sessions MODE         last (default, what an OS mounts) | merge (all sessions, newer replaces older) |\n"
"                              all (merge, and keep replaced versions as 'name (session N)') | each (a directory per session)\n"
"  -M, --media-info DEV    describe a disc image or drive (layout, sessions, filesystems, disc type), then exit\n"
"  -t, --walk-fallback     volumes of -a, and /dev nodes of -d, that have an unknown filesystem or\n"
"                          cannot be opened (e.g. insufficient rights) fall back to a tree walk\n"
"  -w, --walk DIR          always use the plain directory walk for DIR (POSIX only)\n"
"\n"
"Database:\n"
"  -o, --output FILE       database to create/update (default: fslocate.db)\n"
"  -f, --format FMT        output format: mlocate (default), plocate (native plocate.db, needs libzstd),\n"
"                          gnu (GNU locate LOCATE02) or slocate. Every format can be read and written.\n"
"  -I, --input FILE        database to start from, any format (default: the -o file, if it exists).\n"
"                          Alone it converts FILE to the -o file/-f format; with sources it also updates it\n"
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
static int (*const backends[])(blk_t *, scan_t *) = { ntfs_scan, fat_scan, ext_scan, btrfs_scan, xfs_scan, hfs_scan, apfs_scan, zfs_scan, refs_scan, optical_scan };

/* 0 = scanned, 1 = no known filesystem, -1 = error */
static int try_backends(blk_t *b, scan_t *s) {
    int rc = 1;
    for (size_t k = 0; k < sizeof backends / sizeof *backends; k++) {
        rc = backends[k](b, s);
        if (rc != 1) break;
        scan_clear(s);
    }
    return rc;
}

/* a whole disk: every partition with a recognizable filesystem becomes MOUNT/<name>;
 * a partition holding another partition table (nested images) is searched one level deeper */
static size_t scan_parts(blk_t *b, const char *dev, const char *mount, db_t *out, int depth) {
    part_t *parts; size_t np;
    if (parts_enum(b, &parts, &np)) return 0;
    size_t found = 0;
    for (size_t i = 0; i < np; i++) {
        blk_t *sub = blk_sub(b, parts[i].start, parts[i].size);
        scan_t s; memset(&s, 0, sizeof s);
        char *mnt = path_join(mount, parts[i].name);
        int r = try_backends(sub, &s);
        VLOG("  [depth %d] partition %s start=%llu size=%llu -> %d\n", depth, mnt, (unsigned long long)parts[i].start, (unsigned long long)parts[i].size, r);
        if (r == 0) {
            VLOG("  partition %s at %llu: %zu records\n", mnt, (unsigned long long)parts[i].start, s.cnt);
            scan_emit(&s, mnt, out);
            db_add_mount(out, mnt);
            found++;
        } else if (r < 0) fsl_warn("%s partition %s: could not be read", dev, mnt);
        else if (depth < 2) found += scan_parts(sub, dev, mnt, out, depth + 1);
        free(mnt);
        scan_clear(&s);
        blk_close(sub);
    }
    free(parts);
    return found;
}

static int scan_disk(const src_t *sr, db_t *out) {
    blk_t *b = blk_open(sr->dev);
    if (!b) { fsl_warn("cannot open %s (root/Administrator needed for raw devices)", sr->dev); return -1; }
    part_t *parts; size_t np;
    int rc = parts_enum(b, &parts, &np);
    free(parts);
    if (rc) { fsl_warn("%s: no partition table found (use -d for a single volume)", sr->dev); blk_close(b); return rc < 0 ? -1 : 1; }
    size_t found = scan_parts(b, sr->dev, sr->mount, out, 0);
    blk_close(b);
    if (!found) { fsl_warn("%s: no partition with a supported filesystem", sr->dev); return 1; }
    db_add_mount(out, sr->mount);
    return 0;
}

/* a pool/volume spread over several devices: -d dev1,dev2,...:MOUNT */
static int scan_multi(const src_t *sr, db_t *out) {
    blk_t **b = xcalloc(sr->ndevs, sizeof *b);
    int rc = 0;
    for (size_t i = 0; i < sr->ndevs && !rc; i++) {
        b[i] = blk_open(sr->devs[i]);
        if (!b[i]) { fsl_warn("cannot open %s", sr->devs[i]); rc = -1; }
    }
    scan_t s; memset(&s, 0, sizeof s);
    if (!rc) {
        rc = zfs_scan_devs(b, sr->ndevs, &s);
        if (rc == 1) fsl_warn("%s ...: not a multi-device pool this tool understands (ZFS only)", sr->devs[0]);
    }
    if (rc == 0) { scan_emit(&s, sr->mount, out); db_add_mount(out, sr->mount); }
    scan_clear(&s);
    for (size_t i = 0; i < sr->ndevs; i++) if (b[i]) blk_close(b[i]);
    free(b);
    return rc;
}

static int scan_one(const src_t *sr, db_t *out) {
    if (sr->ndevs > 1) return scan_multi(sr, out);
    if (sr->disk) return scan_disk(sr, out);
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
            rc = try_backends(b, &s);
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

static void add_device_arg(const char *arg, int disk) {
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
    if (!disk && strchr(a, ',')) {                      /* dev1,dev2,...: several devices of one pool */
        if (!mnt) die("a device list needs an explicit mount point: DEV1,DEV2:MOUNTPOINT");
        add_src(NULL, mnt, 0);
        src_t *sr = &srcs[nsrc - 1];
        for (char *tok = strtok(a, ","); tok; tok = strtok(NULL, ",")) {
            sr->devs = xrealloc(sr->devs, (sr->ndevs + 1) * sizeof *sr->devs);
            sr->devs[sr->ndevs++] = raw_dev_path(tok);
        }
        sr->dev = sr->devs[0];
        return;
    }
    char *dev = raw_dev_path(a);
    if (disk) { add_disk(dev, mnt ? mnt : "/"); free(dev); free(a); return; }
    if (!mnt) {
        vol_t *v; size_t n;
        vols_enum(&v, &n);
        for (size_t i = 0; i < n && !mnt; i++) if (!strcmp(v[i].device, a)) mnt = v[i].mount;
        if (!mnt) die("no mount point known for %s; give it as DEVICE:MOUNTPOINT", a);
    }
    add_src(dev, mnt, !strncmp(a, "/dev/", 5));       /* real device nodes may fall back to a walk with -t */
    free(dev); free(a);
}

static const char *fmt_label(int fmt) {
    return fmt == FMT_GNU ? "GNU locate" : fmt == FMT_PLOCATE ? "plocate" : fmt == FMT_SLOCATE ? "slocate" : "mlocate";
}

/* One line, same for the end of a scan and for -S. Flat formats cannot tell directories from files. */
static void print_stats(FILE *o, const char *name, const db_t *db, int fmt) {
    size_t dirs, files;
    db_counts(db, &dirs, &files);
    if (fmt == FMT_MLOCATE && !db->flat) fprintf(o, "%s: %zu directories, %zu files (mlocate format)\n", name, dirs, files);
    else fprintf(o, "%s: %zu entries (%s format)\n", name, dirs + files, fmt_label(fmt));
}

static void read_or_die(const char *file, db_t *db, int *fmt) {
    int r = db_read_any(file, db, fmt);
    if (r == -2) die("cannot open %s: %s", file, strerror(errno));
    if (r == -3) die("%s is a plocate database but this build has no libzstd (see README)", file);
    if (r == -1) die("%s is damaged", file);
    if (r) die("%s is not a recognized database (mlocate, plocate, GNU locate or slocate)", file);
}

static void print_version(void) {
    char buf[160];
    puts("fslocate " FSL_VERSION);
    match_describe(buf, sizeof buf);
    printf("  -P regex engine: %s\n", buf);
    plocate_describe(buf, sizeof buf);
    printf("  plocate format:  %s\n", buf);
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
    const char *input = NULL;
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
        else if (IS("-V", "--version")) { print_version(); return 0; }
        else if (IS("-v", "--verbose")) g_verbose = 1;
        else if (IS("-o", "--output")) out = ARG();
        else if (IS("-I", "--input")) input = ARG();
        else if (!strcmp(a, "--sessions")) {
            const char *sv = ARG();
            if (!strcmp(sv, "last")) g_sessions = SESS_LAST;
            else if (!strcmp(sv, "merge")) g_sessions = SESS_MERGE;
            else if (!strcmp(sv, "all")) g_sessions = SESS_ALL;
            else if (!strcmp(sv, "each")) g_sessions = SESS_EACH;
            else die("unknown --sessions mode '%s' (last|merge|all|each)", sv);
        }
        else if (IS("-M", "--media-info")) {
            const char *dev = ARG();
            char *raw = raw_dev_path(dev);
            blk_t *bm = blk_open(raw);
            if (!bm) die("cannot open %s", dev);
            int r = optical_info(bm, stdout);
            if (r) fprintf(stderr, "fslocate: %s is not a recognized optical disc image\n", dev);
            return r ? 1 : 0;
        }
        else if (IS("-f", "--format")) {
            const char *f = ARG();
            if (!strcmp(f, "gnu")) fmt = FMT_GNU;
            else if (!strcmp(f, "mlocate")) fmt = FMT_MLOCATE;
            else if (!strcmp(f, "plocate")) fmt = FMT_PLOCATE;
            else if (!strcmp(f, "slocate")) fmt = FMT_SLOCATE;
            else die("unknown format '%s' (mlocate|plocate|gnu|slocate)", f);
        }
        else if (IS("-b", "--block-size")) { block_size = atoi(ARG()); if (block_size < 1) die("invalid block size"); }
        else if (IS("-n", "--fresh")) fresh = 1;
        else if (IS("-a", "--auto")) autoscan = 1;
        else if (IS("-t", "--walk-fallback")) g_fallback = 1;
        else if (IS("-d", "--device")) add_device_arg(ARG(), 0);
        else if (IS("-D", "--disk")) add_device_arg(ARG(), 1);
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
        const char *in = input ? input : out;
        db_t db = {0};
        int dfmt = FMT_MLOCATE;
        read_or_die(in, &db, &dfmt);
        if (stats) {
            print_stats(stdout, in, &db, dfmt);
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
    if (!nsrc && !input) { usage(stderr); return 1; }
    if (fmt == FMT_PLOCATE && !plocate_available()) die("this build has no libzstd, so -f plocate is unavailable (use -f mlocate and plocate-build)");

    /* 1. what to start from: scanned volumes, and/or an existing database in any format */
    db_t db = {0};
    size_t ok = 0, bad = 0;
    for (size_t i = 0; i < nsrc; i++) (scan_one(&srcs[i], &db) == 0 ? ok++ : bad++);
    if (nsrc && !ok) die("nothing could be scanned");

    const char *base = input ? input : (fresh ? NULL : out);
    if (base) {
        db_t old = {0};
        int ofmt = FMT_MLOCATE;
        int r = db_read_any(base, &old, &ofmt);
        if (r == -2 && input) die("cannot open %s: %s", base, strerror(errno));
        if (r == -3) die("%s is a plocate database but this build has no libzstd (see README)", base);
        if (r == -1 || (r == 1 && input)) die("%s is not a readable database (mlocate, plocate, GNU locate or slocate)", base);
        if (r == 1) fsl_warn("%s exists but is not a readable database; it will be replaced", base);
        if (r == 0) {
            if (nsrc) {                                   /* update (and possibly convert) */
                VLOG("merging with %s (%zu records)\n", base, old.cnt);
                db_merge_old(&db, &old);
            } else {                                      /* pure conversion */
                VLOG("converting %s (%zu records)\n", base, old.cnt);
                db_merge_old_all(&db, &old);
            }
        }
        db_free(&old);
    }
    if (nexcl) db_prune(&db, excl, nexcl);
    if (vis) db.require_visibility = 1;
    if (fmt == FMT_MLOCATE) db_unflatten(&db);            /* path-only records -> directory records */
    db_finalize(&db);

    int rc = fmt == FMT_GNU ? gnu_write(out, &db, 0) : fmt == FMT_SLOCATE ? gnu_write(out, &db, 1)
           : fmt == FMT_PLOCATE ? plocate_write(out, &db, block_size) : mlocate_write(out, &db);
    if (rc) die("cannot write %s: %s", out, strerror(errno));
    print_stats(stderr, out, &db, fmt);                   /* same line that -S prints for the finished file */
    if (bad) fprintf(stderr, "fslocate: %zu source(s) failed\n", bad);
    return bad ? 2 : 0;
}
