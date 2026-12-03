/* Pattern matching for -s/--search: fixed strings, wildcards, regexes. */
#include "fsl.h"
#include <ctype.h>

/* -P engine, chosen at build time: PCRE2, else legacy PCRE, else the built-in engine (re.c). */
#if defined(FSL_HAVE_PCRE2)
#define PCRE2_CODE_UNIT_WIDTH 8
#include <pcre2.h>
#elif defined(FSL_HAVE_PCRE)
#include <pcre.h>
#endif

typedef struct { int mode; char *text; re_t *re; int wild; void *ext, *ext2; } pat_t;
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

#if defined(FSL_HAVE_PCRE2)
static int perl_compile(pat_t *p, const char *pat, int icase) {
    int ec; PCRE2_SIZE eo;
    uint32_t fl = PCRE2_UTF | (icase ? PCRE2_CASELESS : 0);
#ifdef PCRE2_MATCH_INVALID_UTF
    fl |= PCRE2_MATCH_INVALID_UTF;                        /* paths need not be valid UTF-8 */
#endif
    pcre2_code *c = pcre2_compile((PCRE2_SPTR)pat, PCRE2_ZERO_TERMINATED, fl, &ec, &eo, NULL);
    if (!c) {
        PCRE2_UCHAR msg[256];
        pcre2_get_error_message(ec, msg, sizeof msg);
        fprintf(stderr, "fslocate: pattern '%s': %s (offset %zu)\n", pat, (char *)msg, (size_t)eo);
        exit(2);
    }
    pcre2_jit_compile(c, PCRE2_JIT_COMPLETE);             /* optional speed-up, failure is fine */
    p->ext = c;
    p->ext2 = pcre2_match_data_create_from_pattern(c, NULL);
    return 1;
}
static int perl_match(const pat_t *p, const char *s) {
    int rc = pcre2_match(p->ext, (PCRE2_SPTR)s, strlen(s), 0, 0, p->ext2, NULL);
    if (rc >= 0) return 1;
    if (rc == PCRE2_ERROR_MATCHLIMIT || rc == PCRE2_ERROR_DEPTHLIMIT || rc == PCRE2_ERROR_HEAPLIMIT) {
        static int warned; if (!warned++) fsl_warn("regular expression too expensive on some path; treated as no match");
    }
    return 0;                                             /* no match, or an unusable subject */
}
#elif defined(FSL_HAVE_PCRE)
static int perl_compile(pat_t *p, const char *pat, int icase) {
    const char *err; int eo;
    pcre *c = pcre_compile(pat, PCRE_UTF8 | (icase ? PCRE_CASELESS : 0), &err, &eo, NULL);
    if (!c) { fprintf(stderr, "fslocate: pattern '%s': %s (offset %d)\n", pat, err, eo); exit(2); }
    p->ext = c;
#ifdef PCRE_STUDY_JIT_COMPILE
    p->ext2 = pcre_study(c, PCRE_STUDY_JIT_COMPILE, &err);
#else
    p->ext2 = pcre_study(c, 0, &err);
#endif
    return 1;
}
static int perl_match(const pat_t *p, const char *s) {
    int rc = pcre_exec(p->ext, p->ext2, s, (int)strlen(s), 0, 0, NULL, 0);
    if (rc >= 0) return 1;
    if (rc == PCRE_ERROR_MATCHLIMIT || rc == PCRE_ERROR_RECURSIONLIMIT) {
        static int warned; if (!warned++) fsl_warn("regular expression too expensive on some path; treated as no match");
    }
    return 0;
}
#else
static int perl_compile(pat_t *p, const char *pat, int icase) { (void)p; (void)pat; (void)icase; return 0; }
static int perl_match(const pat_t *p, const char *s) { return re_search(p->re, s, strlen(s)); }
#endif

void match_describe(char *buf, size_t n) {
#if defined(FSL_HAVE_PCRE2)
    char ver[64] = "?"; uint32_t jit = 0;
    pcre2_config(PCRE2_CONFIG_VERSION, ver);
    pcre2_config(PCRE2_CONFIG_JIT, &jit);
    snprintf(buf, n, "PCRE2 %s%s", ver, jit ? " (JIT)" : "");
#elif defined(FSL_HAVE_PCRE)
    int jit = 0;
    pcre_config(PCRE_CONFIG_JIT, &jit);
    snprintf(buf, n, "PCRE %s%s", pcre_version(), jit ? " (JIT)" : "");
#else
    snprintf(buf, n, "built-in engine (neither PCRE2 nor PCRE was available at build time)");
#endif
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
        } else if (mode == PM_PERL && perl_compile(p, v[i], icase)) {
            /* compiled by PCRE2 / PCRE */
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
    case PM_PERL: return perl_match(p, path);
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
