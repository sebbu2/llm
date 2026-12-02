#include "fsl.h"
#include <ctype.h>

#ifdef _WIN32
#include <windows.h>
#elif defined(__linux__)
/* /proc/self/mounts */
#else
#include <sys/param.h>
#include <sys/ucred.h>
#include <sys/mount.h>
#if defined(__NetBSD__)
#include <sys/statvfs.h>
#endif
#endif

static void vadd(vol_t **v, size_t *n, const char *dev, const char *mnt, const char *fs) {
    *v = xrealloc(*v, (*n + 1) * sizeof **v);
    (*v)[*n].device = xstrdup(dev);
    (*v)[*n].mount = xstrdup(mnt);
    (*v)[*n].fstype = xstrdup(fs);
    (*n)++;
}

/* The raw (character) device is what we want on BSD-like systems: the block
 * device is cached/aligned differently and is often unreadable. */
char *raw_dev_path(const char *dev) {
#if defined(__APPLE__) || defined(__OpenBSD__) || defined(__NetBSD__)
    if (!strncmp(dev, "/dev/", 5) && dev[5] && dev[5] != 'r') {
        size_t n = strlen(dev);
        char *r = xmalloc(n + 2);
        memcpy(r, dev, 5); r[5] = 'r'; memcpy(r + 6, dev + 5, n - 4);
        return r;
    }
#endif
    return xstrdup(dev);
}

#ifdef _WIN32
int vols_enum(vol_t **out, size_t *n) {
    *out = NULL; *n = 0;
    DWORD mask = GetLogicalDrives();
    for (int i = 0; i < 26; i++) {
        if (!(mask & (1u << i))) continue;
        char root[4] = { (char)('A' + i), ':', '\\', 0 };
        UINT t = GetDriveTypeA(root);
        if (t != DRIVE_FIXED && t != DRIVE_REMOVABLE) continue;
        char dev[8] = { '\\', '\\', '.', '\\', (char)('A' + i), ':', 0 };
        char mnt[4] = { (char)('A' + i), ':', '/', 0 };
        char fs[32] = "?";
        GetVolumeInformationA(root, NULL, 0, NULL, NULL, NULL, fs, sizeof fs);
        vadd(out, n, dev, mnt, fs);
    }
    return 0;
}
#elif defined(__linux__)
static void unescape(char *s) {
    char *o = s;
    while (*s) {
        if (s[0] == '\\' && isdigit((unsigned char)s[1]) && isdigit((unsigned char)s[2]) && isdigit((unsigned char)s[3])) {
            *o++ = (char)(((s[1] - '0') << 6) | ((s[2] - '0') << 3) | (s[3] - '0'));
            s += 4;
        } else *o++ = *s++;
    }
    *o = 0;
}

static int skip_fs(const char *fs) {
    static const char *skip[] = { "squashfs", "tmpfs", "devtmpfs", "proc", "sysfs", "overlay", "ramfs",
        "nfs", "nfs4", "cifs", "smb3", "9p", "sshfs", NULL };
    for (int i = 0; skip[i]; i++) if (!strcmp(fs, skip[i])) return 1;
    return 0;
}

int vols_enum(vol_t **out, size_t *n) {
    *out = NULL; *n = 0;
    FILE *f = fopen("/proc/self/mounts", "r");
    if (!f) return -1;
    char line[4096], dev[1024], mnt[1024], fs[64];
    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, "%1023s %1023s %63s", dev, mnt, fs) != 3) continue;
        unescape(dev); unescape(mnt);
        if (strncmp(dev, "/dev/", 5) || skip_fs(fs)) continue;
        vadd(out, n, dev, mnt, fs);
    }
    fclose(f);
    return 0;
}
#else
int vols_enum(vol_t **out, size_t *n) {
    *out = NULL; *n = 0;
#if defined(__NetBSD__)
    struct statvfs *m;
#else
    struct statfs *m;
#endif
    int cnt = getmntinfo(&m, MNT_NOWAIT);
    for (int i = 0; i < cnt; i++) {
        if (strncmp(m[i].f_mntfromname, "/dev/", 5)) continue;
        if (!strcmp(m[i].f_fstypename, "devfs") || !strcmp(m[i].f_fstypename, "autofs")) continue;
        vadd(out, n, m[i].f_mntfromname, m[i].f_mntonname, m[i].f_fstypename);
    }
    return 0;
}
#endif
