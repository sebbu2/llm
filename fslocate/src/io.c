#include "fsl.h"

#ifdef _WIN32
#include <windows.h>
#include <winioctl.h>
#else
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/ioctl.h>
#if defined(__linux__)
#include <linux/fs.h>
#elif defined(__APPLE__)
#include <sys/disk.h>
#elif defined(__FreeBSD__) || defined(__DragonFly__)
#include <sys/disk.h>
#endif
#endif

struct blk {
    struct blk *parent;             /* sub-view of a parent device (partition) */
    uint64_t soff;
    unsigned sv_ss, sv_uoff;        /* optical sector view: raw sector size / user-data offset (0 = plain sub-view) */
#ifdef _WIN32
    HANDLE h;
#else
    int fd;
#endif
    uint8_t *cache;
    size_t chunk, got;
    uint64_t base, size;
    int valid;
};

#define DEFAULT_CHUNK (256u * 1024u)

blk_t *blk_open(const char *path) {
    blk_t *b = xcalloc(1, sizeof *b);
    b->chunk = DEFAULT_CHUNK;
#ifdef _WIN32
    b->h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                       NULL, OPEN_EXISTING, FILE_FLAG_RANDOM_ACCESS, NULL);
    if (b->h == INVALID_HANDLE_VALUE) { free(b); return NULL; }
    GET_LENGTH_INFORMATION li;
    DWORD ret;
    LARGE_INTEGER fs;
    if (DeviceIoControl(b->h, IOCTL_DISK_GET_LENGTH_INFO, NULL, 0, &li, sizeof li, &ret, NULL))
        b->size = (uint64_t)li.Length.QuadPart;
    else if (GetFileSizeEx(b->h, &fs)) b->size = (uint64_t)fs.QuadPart;
#else
    b->fd = open(path, O_RDONLY);   /* never opened for writing */
    if (b->fd < 0) { free(b); return NULL; }
    struct stat st;
    if (fstat(b->fd, &st) == 0 && S_ISREG(st.st_mode)) b->size = (uint64_t)st.st_size;
    else {
        off_t e = lseek(b->fd, 0, SEEK_END);
        if (e > 0) b->size = (uint64_t)e;
#if defined(__linux__)
        else { uint64_t v = 0; if (ioctl(b->fd, BLKGETSIZE64, &v) == 0) b->size = v; }
#elif defined(__APPLE__)
        else {
            uint64_t cnt = 0; uint32_t bs = 0;
            if (ioctl(b->fd, DKIOCGETBLOCKCOUNT, &cnt) == 0 && ioctl(b->fd, DKIOCGETBLOCKSIZE, &bs) == 0)
                b->size = cnt * bs;
        }
#elif defined(__FreeBSD__) || defined(__DragonFly__)
        else { off_t v = 0; if (ioctl(b->fd, DIOCGMEDIASIZE, &v) == 0) b->size = (uint64_t)v; }
#endif
    }
#endif
    return b;
}

void blk_set_chunk(blk_t *b, size_t bytes) {
    if (b->parent) { blk_set_chunk(b->parent, bytes); return; }
    if (bytes < 4096) bytes = 4096;
    free(b->cache); b->cache = NULL; b->valid = 0;
    b->chunk = bytes;
}

uint64_t blk_size(blk_t *b) { return b->size; }

static int raw_read(blk_t *b, uint64_t off, uint8_t *dst, size_t n, size_t *got) {
    size_t total = 0;
#ifdef _WIN32
    LARGE_INTEGER pos; pos.QuadPart = (LONGLONG)off;
    if (!SetFilePointerEx(b->h, pos, NULL, FILE_BEGIN)) return -1;
    while (total < n) {
        DWORD r = 0;
        if (!ReadFile(b->h, dst + total, (DWORD)(n - total), &r, NULL)) return total ? 0 : -1;
        if (r == 0) break;
        total += r;
    }
#else
    while (total < n) {
        ssize_t r = pread(b->fd, dst + total, n - total, (off_t)(off + total));
        if (r < 0) { if (errno == EINTR) continue; if (total) break; return -1; }
        if (r == 0) break;
        total += (size_t)r;
    }
#endif
    *got = total;
    return 0;
}

int blk_read(blk_t *b, uint64_t off, void *vdst, size_t n) {
    if (b->parent && b->sv_ss) {                         /* logical 2048-byte sectors stored as raw sectors */
        uint8_t *d = vdst;
        while (n) {
            uint64_t lba = off / 2048; size_t in = (size_t)(off % 2048);
            size_t take = 2048 - in < n ? 2048 - in : n;
            if (blk_read(b->parent, b->soff + lba * b->sv_ss + b->sv_uoff + in, d, take)) return -1;
            off += take; d += take; n -= take;
        }
        return 0;
    }
    if (b->parent) {
        if (b->size && (off > b->size || n > b->size - off)) return -1;
        return blk_read(b->parent, b->soff + off, vdst, n);
    }
    uint8_t *dst = vdst;
    if (!b->cache) b->cache = xmalloc(b->chunk);
    while (n) {
        uint64_t base = off & ~((uint64_t)b->chunk - 1);
        if (!b->valid || b->base != base) {
            size_t got = 0;
            b->valid = 0;
            if (raw_read(b, base, b->cache, b->chunk, &got)) return -1;
            b->base = base; b->got = got; b->valid = 1;
        }
        size_t in = (size_t)(off - base);
        if (in >= b->got) return -1;
        size_t take = b->got - in;
        if (take > n) take = n;
        memcpy(dst, b->cache + in, take);
        off += take; dst += take; n -= take;
    }
    return 0;
}

blk_t *blk_sub(blk_t *parent, uint64_t off, uint64_t size) {
    blk_t *b = xcalloc(1, sizeof *b);
    b->parent = parent; b->soff = off; b->size = size;
    return b;
}

/* view of an optical image as 2048-byte logical sectors; raw sectors of ss bytes with user data at uoff, starting at base */
blk_t *blk_sectors(blk_t *parent, uint64_t base, unsigned ss, unsigned uoff, uint64_t nsectors) {
    blk_t *b = blk_sub(parent, base, nsectors * 2048);
    b->sv_ss = ss; b->sv_uoff = uoff;
    return b;
}

void blk_close(blk_t *b) {
    if (!b) return;
    if (b->parent) { free(b); return; }
#ifdef _WIN32
    CloseHandle(b->h);
#else
    close(b->fd);
#endif
    free(b->cache);
    free(b);
}
