/* Pattern matching for -s/--search: fixed strings, wildcards, regexes. */
#include "fsl.h"
#include <ctype.h>

typedef struct { int mode; char *text; re_t *re; int wild; } pat_t;
struct pats { pat_t *p; size_t n; int icase, all; };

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

static int u8len(unsigned char c) { return c < 0x80 ? 1 : c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1; }

static int ceq(unsigned char a, unsigned char b, int icase) {
    return icase ? tolower(a) == tolower(b) : a == b;
}

/* '*' any run, '?' any one character (UTF-8 aware), '\' escapes. Matches the whole string. */
static int glob(const char *p, const char *s, int icase) {
    const char *star = NULL, *ss = NULL;
    while (*s) {
        if (*p == '*') { star = p++; ss = s; continue; }
        if (*p == '?') { p++; s += u8len((unsigned char)*s); continue; }
        if (*p == '\\' && p[1]) { if (ceq((unsigned char)p[1], (unsigned char)*s, icase)) { p += 2; s++; continue; } }
        else if (ceq((unsigned char)*p, (unsigned char)*s, icase)) { p++; s++; continue; }
        if (star) { p = star + 1; ss += u8len((unsigned char)*ss); s = ss; continue; }
        return 0;
    }
    while (*p == '*') p++;
    return !*p;
}

static int has_wild(const char *p) {
    for (; *p; p++) { if (*p == '\\' && p[1]) { p++; continue; } if (*p == '*' || *p == '?') return 1; }
    return 0;
}

/* wildcard pattern without * or ?: strip escapes so it can be used as a plain substring */
static char *unescape(const char *p) {
    char *o = xmalloc(strlen(p) + 1), *w = o;
    for (; *p; p++) { if (*p == '\\' && p[1]) p++; *w++ = *p; }
    *w = 0;
    return o;
}

pats_t *pats_new(char **v, size_t n, int mode, int icase, int all) {
    pats_t *ps = xcalloc(1, sizeof *ps);
    ps->p = xcalloc(n ? n : 1, sizeof *ps->p);
    ps->n = n; ps->icase = icase; ps->all = all;
    for (size_t i = 0; i < n; i++) {
        pat_t *p = &ps->p[i];
        p->mode = mode;
        if (mode == PM_FIXED) p->text = xstrdup(v[i]);
        else if (mode == PM_WILD) {
            p->wild = has_wild(v[i]);
            p->text = p->wild ? xstrdup(v[i]) : unescape(v[i]);
        } else {
            char err[128] = "invalid regular expression";
            p->re = re_compile(v[i], mode == PM_BRE ? 0 : mode == PM_ERE ? 1 : 2, icase, err, sizeof err);
            if (!p->re) { fprintf(stderr, "fslocate: pattern '%s': %s\n", v[i], err); exit(2); }   /* like grep: 2 = error */
        }
    }
    return ps;
}

size_t pats_count(const pats_t *p) { return p ? p->n : 0; }

static int one(const pat_t *p, const char *path, int icase) {
    switch (p->mode) {
    case PM_FIXED: return contains(path, p->text, icase);
    case PM_WILD: return p->wild ? glob(p->text, path, icase) : contains(path, p->text, icase);
    default: return re_search(p->re, path, strlen(path));
    }
}

int pats_match(const pats_t *ps, const char *path) {
    if (!ps || !ps->n) return 1;
    for (size_t i = 0; i < ps->n; i++) {
        int m = one(&ps->p[i], path, ps->icase);
        if (ps->all && !m) return 0;
        if (!ps->all && m) return 1;
    }
    return ps->all;
}
