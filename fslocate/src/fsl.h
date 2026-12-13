/* fslocate - update a locate database by reading filesystem metadata
 * (NTFS $MFT, FAT12/16/32, exFAT) directly from the raw volume, read-only. */
#ifndef FSL_H
#define FSL_H

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef FSL_VERSION
#define FSL_VERSION "0.1.0"
#endif

extern int g_verbose;
#define VLOG(...) do { if (g_verbose) fprintf(stderr, __VA_ARGS__); } while (0)

/* ---------------------------------------------------------------- util.c */
void  die(const char *fmt, ...);
void  fsl_warn(const char *fmt, ...);
void *xmalloc(size_t n);
void *xcalloc(size_t n, size_t sz);
void *xrealloc(void *p, size_t n);
char *xstrdup(const char *s);

typedef struct { uint8_t *p; size_t len, cap; } buf_t;
void buf_reserve(buf_t *b, size_t extra);
void buf_put(buf_t *b, const void *d, size_t n);
void buf_putc(buf_t *b, int c);

static inline uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static inline uint32_t le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static inline uint64_t le64(const uint8_t *p) { return (uint64_t)le32(p) | ((uint64_t)le32(p + 4) << 32); }

/* dst must hold 3*nchars+1 bytes; returns length. '/' and NUL become '?'. */
size_t  utf16le_to_utf8(const uint8_t *src, size_t nchars, char *dst);
/* dst must hold 2*n+1 bytes. */
size_t  latin1_to_utf8(const uint8_t *src, size_t n, char *dst);
int64_t dos_to_unix(unsigned date, unsigned time);
size_t  nfc_utf16_to_utf8(const uint16_t *in, size_t n, char *out);   /* nfc.c: NFC, '/' -> ':' */

/* Paths are '/'-separated UTF-8 everywhere ("C:/dir", "/mnt/usb"). */
char *path_norm(const char *in);                  /* malloc'd */
char *path_join(const char *dir, const char *name);/* malloc'd */
int   path_cmp(const char *a, const char *b);     /* depth-first order */
int   path_under(const char *path, const char *prefix);

/* -------------------------------------------------------------------- io.c
 * Read-only random access to a block device, volume or image file.
 * Handles sector alignment itself (needed for raw devices everywhere). */
typedef struct blk blk_t;
blk_t   *blk_open(const char *path);
void     blk_set_chunk(blk_t *b, size_t bytes);   /* power of two >= 4096 */
int      blk_read(blk_t *b, uint64_t off, void *dst, size_t n); /* 0 = ok */
uint64_t blk_size(blk_t *b);                      /* 0 = unknown */
void     blk_close(blk_t *b);
blk_t   *blk_sub(blk_t *parent, uint64_t off, uint64_t size);
blk_t   *blk_sectors(blk_t *parent, uint64_t base, unsigned ss, unsigned uoff, uint64_t nsectors);   /* view of a byte range (partition); close it before the parent */

/* parts.c: MBR (incl. logical), GPT and Apple partition maps */
typedef struct { uint64_t start, size; char name[80]; } part_t;
int parts_enum(blk_t *b, part_t **out, size_t *n);    /* 0 = a partition table was found */

/* ------------------------------------------------------ scan.c: node tree */
#define N_USED 1u
#define N_DIR  2u
typedef struct { char *name; uint32_t parent; uint32_t flags; int64_t mtime; } node_t;
typedef struct { node_t *n; size_t cnt, cap; uint32_t root; } scan_t;

uint32_t scan_add(scan_t *s, const char *name, uint32_t parent, uint32_t flags, int64_t mtime);
uint32_t scan_add_n(scan_t *s, const char *name, size_t len, uint32_t parent, uint32_t flags, int64_t mtime);
void     scan_reserve(scan_t *s, size_t count);   /* zeroed nodes [0,count) */
void     scan_clear(scan_t *s);

/* ----------------------------------------------------------- database model
 * One record per directory, exactly like mlocate: the entries of a directory
 * are stored as repeated { uint8 type (0 file, 1 dir); name\0 }. */
typedef struct {
    char *path; uint64_t sec; uint32_t nsec;
    uint8_t *ents; size_t len; int fresh;
    int flat;                        /* path-only pseudo record (from a flat format, no directory structure) */
} dirrec_t;
typedef struct {
    dirrec_t *d; size_t cnt, cap;
    char **mounts; size_t nmounts;   /* roots covered by this database */
    int require_visibility;
    int flat;                        /* read from a flat format (GNU/plocate): one pseudo-record per path */
} db_t;

dirrec_t *db_add(db_t *db);
void db_add_mount(db_t *db, const char *mount);
void db_free(db_t *db);
void db_finalize(db_t *db);                       /* sort + dedupe */
void db_prune(db_t *db, char **prefixes, size_t n);
void db_merge_old(db_t *nw, db_t *old);           /* keep what nw did not rescan */
void db_merge_old_all(db_t *nw, db_t *old);       /* take over everything (pure conversion) */
typedef void (*path_cb)(const char *path, void *ud);
void db_foreach(const db_t *db, path_cb cb, void *ud);
void db_counts(const db_t *db, size_t *dirs, size_t *files);

int mlocate_read(const char *file, db_t *db);     /* 0 ok, 1 not mlocate, -2 no file */
int mlocate_write(const char *file, db_t *db);    /* 0 ok */
int gnu_write(const char *file, db_t *db, int slocate);   /* LOCATE02, or slocate (security level = db->require_visibility) */
int gnu_read(const char *file, db_t *db, int *fmt);       /* LOCATE02 or slocate; 0 ok, 1 neither, -2 no file */
void db_unflatten(db_t *db);                      /* rebuild directory records from path-only records */

/* plocate.db (needs libzstd; otherwise both return -3) */
int plocate_available(void);
int plocate_write(const char *file, db_t *db, int block_size);
int plocate_read(const char *file, db_t *db);     /* 0 ok, 1 not plocate, -1 damaged, -2 no file, -3 no zstd */

enum { FMT_MLOCATE = 0, FMT_GNU = 1, FMT_PLOCATE = 2, FMT_SLOCATE = 3 };
int db_read_any(const char *file, db_t *db, int *fmt);  /* detects the format; 0 ok, else as above */
FILE *fsl_open_tmp(const char *file, char **tmpname);
int   fsl_commit_tmp(FILE *f, const char *tmp, const char *file, int err);

void scan_emit(scan_t *s, const char *mount, db_t *out);

/* ------------------------------------------------------------ backends
 * return 0 = scanned, 1 = not this filesystem, -1 = error */
int ntfs_scan(blk_t *b, scan_t *s);
int fat_scan(blk_t *b, scan_t *s);                /* FAT12/16/32 + exFAT */
int ext_scan(blk_t *b, scan_t *s);                /* ext2/3/4 */
int btrfs_scan(blk_t *b, scan_t *s);              /* Btrfs */
int xfs_scan(blk_t *b, scan_t *s);                /* XFS v4/v5 */
int hfs_scan(blk_t *b, scan_t *s);                /* HFS / HFS+ / HFSX */
int apfs_scan(blk_t *b, scan_t *s);               /* APFS (unencrypted volumes) */
int zfs_scan(blk_t *b, scan_t *s);                /* ZFS pool made of one device */
int refs_scan(blk_t *b, scan_t *s);               /* ReFS 1.x / 3.x */

/* optical.c / udf.c: ISO 9660 (+Joliet, Rock Ridge), UDF, raw sector layouts, multi-session */
enum { SESS_LAST = 0, SESS_MERGE, SESS_ALL, SESS_EACH };
extern int g_sessions;
int optical_scan(blk_t *b, scan_t *s);
int optical_info(blk_t *b, FILE *o);                  /* media description; 0 = recognized */
int zfs_scan_devs(blk_t **devs, size_t n, scan_t *s);   /* ZFS pool made of several devices (mirror, raidz, stripes) */
int walk_scan(const char *mount, scan_t *s);      /* fallback: plain readdir (POSIX) */

/* -------------------------------------------------------------------- re.c
 * Portable regex engine: flavor 0 = BRE (-G), 1 = ERE (-E), 2 = Perl subset (-P). */
typedef struct re re_t;
re_t *re_compile(const char *pat, int flavor, int icase, char *err, size_t errlen);
int   re_search(const re_t *re, const char *s, size_t len);
void  re_free(re_t *re);

/* ----------------------------------------------------------------- match.c */
enum { PM_FIXED, PM_WILD, PM_BRE, PM_ERE, PM_PERL };
typedef struct pats pats_t;
pats_t *pats_new(char **pat, size_t n, int mode, int icase, int all);  /* dies on a bad pattern */
size_t  pats_count(const pats_t *p);
void    match_describe(char *buf, size_t n);              /* which engine -P uses */
void    plocate_describe(char *buf, size_t n);
int     pats_match(const pats_t *p, const char *path);

/* ---------------------------------------------------------------- mounts.c */
typedef struct { char *device; char *mount; char *fstype; } vol_t;
int   vols_enum(vol_t **out, size_t *n);
char *raw_dev_path(const char *dev);              /* /dev/disk3s1 -> /dev/rdisk3s1 on macOS... */

#endif
