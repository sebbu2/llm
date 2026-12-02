#include "fsl.h"
#include <stdarg.h>

int g_verbose = 0;

void die(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    fputs("fslocate: ", stderr);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
    exit(1);
}

void fsl_warn(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    fputs("fslocate: warning: ", stderr);
    vfprintf(stderr, fmt, ap);
    fputc('\n', stderr);
    va_end(ap);
}

void *xmalloc(size_t n) {
    void *p = malloc(n ? n : 1);
    if (!p) die("out of memory");
    return p;
}
void *xcalloc(size_t n, size_t sz) {
    void *p = calloc(n ? n : 1, sz ? sz : 1);
    if (!p) die("out of memory");
    return p;
}
void *xrealloc(void *p, size_t n) {
    p = realloc(p, n ? n : 1);
    if (!p) die("out of memory");
    return p;
}
char *xstrdup(const char *s) {
    size_t n = strlen(s) + 1;
    return memcpy(xmalloc(n), s, n);
}

void buf_reserve(buf_t *b, size_t extra) {
    if (b->len + extra <= b->cap) return;
    size_t c = b->cap ? b->cap : 256;
    while (c < b->len + extra) c *= 2;
    b->p = xrealloc(b->p, c);
    b->cap = c;
}
void buf_put(buf_t *b, const void *d, size_t n) {
    buf_reserve(b, n);
    memcpy(b->p + b->len, d, n);
    b->len += n;
}
void buf_putc(buf_t *b, int c) {
    uint8_t x = (uint8_t)c;
    buf_put(b, &x, 1);
}

static char *put_utf8(char *o, uint32_t c) {
    if (c < 0x80) *o++ = (char)c;
    else if (c < 0x800) { *o++ = (char)(0xC0 | (c >> 6)); *o++ = (char)(0x80 | (c & 63)); }
    else if (c < 0x10000) {
        *o++ = (char)(0xE0 | (c >> 12)); *o++ = (char)(0x80 | ((c >> 6) & 63)); *o++ = (char)(0x80 | (c & 63));
    } else {
        *o++ = (char)(0xF0 | (c >> 18)); *o++ = (char)(0x80 | ((c >> 12) & 63));
        *o++ = (char)(0x80 | ((c >> 6) & 63)); *o++ = (char)(0x80 | (c & 63));
    }
    return o;
}

size_t utf16le_to_utf8(const uint8_t *src, size_t n, char *dst) {
    char *o = dst;
    for (size_t i = 0; i < n; i++) {
        uint32_t c = le16(src + 2 * i);
        if (c >= 0xD800 && c < 0xDC00) {
            uint32_t d = (i + 1 < n) ? le16(src + 2 * (i + 1)) : 0;
            if (d >= 0xDC00 && d < 0xE000) { c = 0x10000 + ((c - 0xD800) << 10) + (d - 0xDC00); i++; }
            else c = 0xFFFD;
        } else if (c >= 0xDC00 && c < 0xE000) c = 0xFFFD;
        if (c == 0 || c == '/') c = '?';
        o = put_utf8(o, c);
    }
    *o = 0;
    return (size_t)(o - dst);
}

size_t latin1_to_utf8(const uint8_t *src, size_t n, char *dst) {
    char *o = dst;
    for (size_t i = 0; i < n; i++) o = put_utf8(o, src[i] ? src[i] : '?');
    *o = 0;
    return (size_t)(o - dst);
}

static int64_t days_from_civil(int64_t y, unsigned m, unsigned d) {
    y -= m <= 2;
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
    unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (int64_t)doe - 719468;
}

/* FAT/exFAT timestamps are local time without zone; treated as UTC. */
int64_t dos_to_unix(unsigned date, unsigned time) {
    unsigned d = date & 31, m = (date >> 5) & 15, y = 1980 + (date >> 9);
    if (m < 1 || m > 12 || d < 1) return 0;
    return days_from_civil(y, m, d) * 86400 + (int64_t)(time >> 11) * 3600 +
           (int64_t)((time >> 5) & 63) * 60 + (int64_t)(time & 31) * 2;
}

char *path_norm(const char *in) {
    char *s = xstrdup(in);
    for (char *p = s; *p; p++) if (*p == '\\') *p = '/';
    size_t n = strlen(s);
    if (n == 2 && s[1] == ':') {
        s = xrealloc(s, 4);
        s[2] = '/'; s[3] = 0;
        return s;
    }
    while (n > 1 && s[n - 1] == '/' && !(n == 3 && s[1] == ':')) s[--n] = 0;
    return s;
}

char *path_join(const char *dir, const char *name) {
    size_t a = strlen(dir), b = strlen(name);
    int slash = !(a && dir[a - 1] == '/');
    char *r = xmalloc(a + slash + b + 1);
    memcpy(r, dir, a);
    if (slash) r[a] = '/';
    memcpy(r + a + slash, name, b + 1);
    return r;
}

static int pc(unsigned char c) { return c == 0 ? 0 : c == '/' ? 1 : (int)c + 2; }

/* Orders paths the way a depth-first walk with sorted names visits them. */
int path_cmp(const char *a, const char *b) {
    for (;; a++, b++) {
        int x = pc((unsigned char)*a), y = pc((unsigned char)*b);
        if (x != y) return x < y ? -1 : 1;
        if (!x) return 0;
    }
}

int path_under(const char *path, const char *prefix) {
    size_t n = strlen(prefix);
    if (strncmp(path, prefix, n)) return 0;
    return path[n] == 0 || (n && prefix[n - 1] == '/') || path[n] == '/';
}
