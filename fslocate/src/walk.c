/* Fallback for filesystems without a raw parser (APFS, ext4, UFS, ZFS, ...):
 * plain readdir() walk that never crosses into another filesystem. */
#include "fsl.h"

#ifdef _WIN32
int walk_scan(const char *mount, scan_t *s) { (void)mount; (void)s; return 1; }
#else
#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>

typedef struct { char *p; size_t cap; } pathbuf_t;

static void walk_dir(scan_t *s, uint32_t node, pathbuf_t *pb, size_t plen, dev_t dev, int depth) {
    if (depth > 4096) return;
    DIR *d = opendir(pb->p);
    if (!d) return;
    struct dirent *de;
    while ((de = readdir(d))) {
        const char *nm = de->d_name;
        if (nm[0] == '.' && (!nm[1] || (nm[1] == '.' && !nm[2]))) continue;
        size_t nl = strlen(nm);
        size_t need = plen + 1 + nl + 1;
        if (need > pb->cap) { pb->cap = need * 2; pb->p = xrealloc(pb->p, pb->cap); }
        size_t base = plen;
        if (!(plen && pb->p[plen - 1] == '/')) pb->p[base++] = '/';
        memcpy(pb->p + base, nm, nl + 1);

        int isdir = 0;
#ifdef DT_DIR
        if (de->d_type == DT_DIR) isdir = 1;
        else if (de->d_type == DT_UNKNOWN) {
            struct stat st;
            isdir = lstat(pb->p, &st) == 0 && S_ISDIR(st.st_mode);
        }
#else
        { struct stat st; isdir = lstat(pb->p, &st) == 0 && S_ISDIR(st.st_mode); }
#endif
        if (!isdir) { scan_add(s, nm, node, N_USED, 0); pb->p[plen] = 0; continue; }
        struct stat st;
        if (lstat(pb->p, &st) != 0 || st.st_dev != dev) { pb->p[plen] = 0; continue; }
        uint32_t id = scan_add(s, nm, node, N_USED | N_DIR, (int64_t)st.st_mtime);
        walk_dir(s, id, pb, base + nl, dev, depth + 1);
        pb->p[plen] = 0;
    }
    closedir(d);
}

int walk_scan(const char *mount, scan_t *s) {
    struct stat st;
    if (stat(mount, &st) != 0 || !S_ISDIR(st.st_mode)) return -1;
    s->root = scan_add(s, "", 0, N_USED | N_DIR, (int64_t)st.st_mtime);
    pathbuf_t pb;
    pb.cap = 4096;
    pb.p = xmalloc(pb.cap);
    size_t n = strlen(mount);
    if (n + 1 > pb.cap) { pb.cap = n + 4096; pb.p = xrealloc(pb.p, pb.cap); }
    memcpy(pb.p, mount, n + 1);
    walk_dir(s, s->root, &pb, n, st.st_dev, 0);
    free(pb.p);
    return 0;
}
#endif
