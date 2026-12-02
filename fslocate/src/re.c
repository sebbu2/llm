/* Small portable regex engine used for -G (BRE), -E (ERE) and -P (Perl subset).
 * Boolean "does it match anywhere" semantics only, which is all a search needs
 * (so POSIX leftmost-longest vs. Perl greedy/lazy cannot change the answer).
 * Backtracking VM with an explicit stack, a step limit against pathological
 * patterns, UTF-8 aware '.', sets and literals. Case folding: ASCII + Latin-1.
 * Supported: . [] [^] [:class:] * + ? {m,n} | () ^ $ \1-\9 \w \W \s \S \b \B \< \>
 * Perl adds: \d \D \A \z \Z \t \n \r \f \v \e \a \xHH \x{H} (?:) (?i) (?i:)
 *            (?=) (?!) (?<=) (?<!) and lazy/possessive suffixes (treated as greedy). */
#include "fsl.h"
#include <ctype.h>

enum { C_ALPHA = 1, C_DIGIT = 2, C_ALNUM = 4, C_UPPER = 8, C_LOWER = 16, C_SPACE = 32, C_BLANK = 64,
       C_PUNCT = 128, C_PRINT = 256, C_GRAPH = 512, C_CNTRL = 1024, C_XDIGIT = 2048, C_WORD = 4096, C_WORDA = 8192 };

typedef struct { uint32_t lo, hi; } range_t;
typedef struct { range_t *r; int nr, cap; unsigned cls, ncls; int neg, icase; } set_t;

enum { A_CHAR, A_ANY, A_SET, A_CAT, A_ALT, A_REP, A_GROUP, A_ASSERT, A_BACKREF, A_LOOK, A_EMPTY };
enum { AS_BOL, AS_EOL, AS_WORDB, AS_NWORDB, AS_BOW, AS_EOW };
typedef struct anode {
    int t, ic, min, max, cap, kind, neg, behind;
    uint32_t c;
    set_t *set;
    struct anode **kid; int nkid, ckid;
    struct anode *sub;
} anode;

enum { I_CHAR, I_ANY, I_SET, I_SPLIT, I_JMP, I_SAVE, I_ASSERT, I_BACKREF, I_LOOK, I_LOOKEND, I_MARK, I_CHK, I_MATCH };
typedef struct { uint8_t op, f1, f2; int x, y; uint32_t c; const set_t *set; } ins_t;

struct re { ins_t *p; int n, cap; int ncap, nslots; set_t **sets; int nsets, csets; int icase, ascii; };
/* ------------------------------------------------------------ chars */
static uint32_t dec(const uint8_t *s, size_t len, size_t pos, int *n) {
    uint32_t c = s[pos];
    *n = 1;
    if (c < 0x80) return c;
    if (c >= 0xC2 && c < 0xE0 && pos + 1 < len && (s[pos + 1] & 0xC0) == 0x80) { *n = 2; return ((c & 0x1F) << 6) | (s[pos + 1] & 0x3F); }
    if (c >= 0xE0 && c < 0xF0 && pos + 2 < len && (s[pos + 1] & 0xC0) == 0x80 && (s[pos + 2] & 0xC0) == 0x80) {
        *n = 3; return ((c & 0x0F) << 12) | ((s[pos + 1] & 0x3F) << 6) | (s[pos + 2] & 0x3F);
    }
    if (c >= 0xF0 && c < 0xF5 && pos + 3 < len && (s[pos + 1] & 0xC0) == 0x80 && (s[pos + 2] & 0xC0) == 0x80 && (s[pos + 3] & 0xC0) == 0x80) {
        *n = 4; return ((c & 0x07) << 18) | ((s[pos + 1] & 0x3F) << 12) | ((s[pos + 2] & 0x3F) << 6) | (s[pos + 3] & 0x3F);
    }
    return 0x110000 + c;                                  /* invalid byte: never equals a pattern char */
}

static uint32_t fold(uint32_t c) {
    if (c >= 'A' && c <= 'Z') return c + 32;
    if (c >= 0xC0 && c <= 0xDE && c != 0xD7) return c + 32;
    return c;
}
static uint32_t upper(uint32_t c) {
    if (c >= 'a' && c <= 'z') return c - 32;
    if (c >= 0xE0 && c <= 0xFE && c != 0xF7) return c - 32;
    return c;
}

static int cls_has(unsigned bit, uint32_t c) {
    if (c >= 128) return c < 0x110000 && (bit == C_ALPHA || bit == C_ALNUM || bit == C_PRINT || bit == C_GRAPH || bit == C_WORD);
    switch (bit) {
    case C_ALPHA: return isalpha((int)c) != 0;
    case C_DIGIT: return isdigit((int)c) != 0;
    case C_ALNUM: return isalnum((int)c) != 0;
    case C_UPPER: return isupper((int)c) != 0;
    case C_LOWER: return islower((int)c) != 0;
    case C_SPACE: return isspace((int)c) != 0;
    case C_BLANK: return c == ' ' || c == '\t';
    case C_PUNCT: return ispunct((int)c) != 0;
    case C_PRINT: return isprint((int)c) != 0;
    case C_GRAPH: return isgraph((int)c) != 0;
    case C_CNTRL: return iscntrl((int)c) != 0;
    case C_XDIGIT: return isxdigit((int)c) != 0;
    case C_WORD: case C_WORDA: return isalnum((int)c) || c == '_';
    }
    return 0;
}

static int set_hit(const set_t *s, uint32_t c) {
    for (int i = 0; i < s->nr; i++) if (c >= s->r[i].lo && c <= s->r[i].hi) return 1;
    for (unsigned bit = 1; bit <= C_WORDA; bit <<= 1) {
        if ((s->cls & bit) && cls_has(bit, c)) return 1;
        if ((s->ncls & bit) && !cls_has(bit, c)) return 1;
    }
    return 0;
}
static int set_match(const set_t *s, uint32_t c) {
    int r = set_hit(s, c);
    if (!r && s->icase) {
        uint32_t f = fold(c), u = upper(c);
        if (f != c) r = set_hit(s, f);
        else if (u != c) r = set_hit(s, u);
    }
    return r != s->neg;
}

/* ----------------------------------------------------------- parser */
enum { BRE, ERE, PERL };
typedef struct {
    const char *p; int fl, ic, ncap, depth, failed, maxref;
    char *err; size_t errlen;
    void **mem; size_t nmem, cmem;
    set_t **sets; int nsets, csets;
} ps_t;

static void seterr(ps_t *ps, const char *m) {
    if (!ps->failed) { ps->failed = 1; snprintf(ps->err, ps->errlen, "%s", m); }
}
static void *amalloc(ps_t *ps, size_t n) {
    void *p = xcalloc(1, n);
    if (ps->nmem == ps->cmem) { ps->cmem = ps->cmem ? ps->cmem * 2 : 64; ps->mem = xrealloc(ps->mem, ps->cmem * sizeof *ps->mem); }
    ps->mem[ps->nmem++] = p;
    return p;
}
static anode *mk(ps_t *ps, int t) { anode *a = amalloc(ps, sizeof *a); a->t = t; a->ic = ps->ic; return a; }
static void kid_add(ps_t *ps, anode *a, anode *k) {
    if (a->nkid == a->ckid) {
        int nc = a->ckid ? a->ckid * 2 : 4;
        anode **nk = amalloc(ps, nc * sizeof *nk);
        if (a->nkid) memcpy(nk, a->kid, a->nkid * sizeof *nk);
        a->kid = nk; a->ckid = nc;
    }
    a->kid[a->nkid++] = k;
}
static set_t *new_set(ps_t *ps) {
    set_t *s = xcalloc(1, sizeof *s);
    if (ps->nsets == ps->csets) { ps->csets = ps->csets ? ps->csets * 2 : 8; ps->sets = xrealloc(ps->sets, ps->csets * sizeof *ps->sets); }
    ps->sets[ps->nsets++] = s;
    s->icase = ps->ic;
    return s;
}
static void set_add(set_t *s, uint32_t lo, uint32_t hi) {
    if (s->nr == s->cap) { s->cap = s->cap ? s->cap * 2 : 8; s->r = xrealloc(s->r, s->cap * sizeof *s->r); }
    s->r[s->nr].lo = lo; s->r[s->nr].hi = hi; s->nr++;
}
static anode *lit(ps_t *ps, uint32_t c) { anode *a = mk(ps, A_CHAR); a->c = a->ic ? fold(c) : c; return a; }
static anode *class_node(ps_t *ps, unsigned bit, int neg) { anode *a = mk(ps, A_SET); a->set = new_set(ps); a->set->cls = bit; a->set->neg = neg; return a; }
static anode *assert_node(ps_t *ps, int kind) { anode *a = mk(ps, A_ASSERT); a->kind = kind; return a; }

static anode *parse_alt(ps_t *ps);

static int at_alt(const ps_t *ps) {
    return ps->fl == BRE ? (ps->p[0] == '\\' && ps->p[1] == '|') : ps->p[0] == '|';
}
static int at_close(const ps_t *ps) {
    return ps->fl == BRE ? (ps->p[0] == '\\' && ps->p[1] == ')') : ps->p[0] == ')';
}

static int hexval(int c) { return isdigit(c) ? c - '0' : (c >= 'a' && c <= 'f') ? c - 'a' + 10 : (c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1; }

/* \x41 or \x{263A}; p points after 'x' */
static uint32_t parse_hex(ps_t *ps) {
    uint32_t v = 0;
    if (*ps->p == '{') {
        ps->p++;
        while (hexval((unsigned char)*ps->p) >= 0) v = v * 16 + (uint32_t)hexval((unsigned char)*ps->p++);
        if (*ps->p == '}') ps->p++; else seterr(ps, "bad \\x{...}");
    } else {
        for (int i = 0; i < 2 && hexval((unsigned char)*ps->p) >= 0; i++) v = v * 16 + (uint32_t)hexval((unsigned char)*ps->p++);
    }
    return v;
}

static int ctrl_escape(int c) {
    switch (c) { case 't': return '\t'; case 'n': return '\n'; case 'r': return '\r'; case 'f': return '\f';
                 case 'v': return '\v'; case 'e': return 27; case 'a': return 7; }
    return -1;
}

static anode *parse_escape(ps_t *ps) {
    int c = (unsigned char)ps->p[1];
    if (!c) { seterr(ps, "trailing backslash"); ps->p++; return mk(ps, A_EMPTY); }
    ps->p += 2;
    switch (c) {
    case 'w': return class_node(ps, ps->fl == PERL ? C_WORDA : C_WORD, 0);   /* PCRE: ASCII-only \w */
    case 'W': return class_node(ps, ps->fl == PERL ? C_WORDA : C_WORD, 1);
    case 's': return class_node(ps, C_SPACE, 0);
    case 'S': return class_node(ps, C_SPACE, 1);
    case 'b': return assert_node(ps, AS_WORDB);
    case 'B': return assert_node(ps, AS_NWORDB);
    case '<': return assert_node(ps, AS_BOW);
    case '>': return assert_node(ps, AS_EOW);
    case '`': return assert_node(ps, AS_BOL);
    case '\'': return assert_node(ps, AS_EOL);
    }
    if (c >= '1' && c <= '9') {
        if (ps->fl == PERL) { if (c - '0' > ps->maxref) ps->maxref = c - '0'; }
        else if (c - '0' > ps->ncap) { seterr(ps, "invalid back reference"); return mk(ps, A_EMPTY); }
        anode *a = mk(ps, A_BACKREF); a->cap = c - '0'; return a;
    }
    if (ps->fl == PERL) {
        switch (c) {
        case 'd': return class_node(ps, C_DIGIT, 0);
        case 'D': return class_node(ps, C_DIGIT, 1);
        case 'A': return assert_node(ps, AS_BOL);
        case 'z': case 'Z': return assert_node(ps, AS_EOL);
        case 'x': return lit(ps, parse_hex(ps));
        case 'Q': {
            anode *cat = mk(ps, A_CAT);
            while (*ps->p && !(ps->p[0] == '\\' && ps->p[1] == 'E')) {
                int n; uint32_t u = dec((const uint8_t *)ps->p, strlen(ps->p), 0, &n);
                ps->p += n; kid_add(ps, cat, lit(ps, u));
            }
            if (*ps->p) ps->p += 2;
            return cat;
        }
        }
        int k = ctrl_escape(c);
        if (k >= 0) return lit(ps, (uint32_t)k);
    }
    ps->p -= 1;                                           /* literal (possibly multibyte) char */
    int n; uint32_t u = dec((const uint8_t *)ps->p, strlen(ps->p), 0, &n);
    ps->p += n;
    return lit(ps, u);
}

static unsigned class_by_name(const char *s, size_t n) {
    static const struct { const char *nm; unsigned bit; } t[] = {
        {"alpha", C_ALPHA}, {"digit", C_DIGIT}, {"alnum", C_ALNUM}, {"upper", C_UPPER}, {"lower", C_LOWER},
        {"space", C_SPACE}, {"blank", C_BLANK}, {"punct", C_PUNCT}, {"print", C_PRINT}, {"graph", C_GRAPH},
        {"cntrl", C_CNTRL}, {"xdigit", C_XDIGIT}, {NULL, 0} };
    for (int i = 0; t[i].nm; i++) if (strlen(t[i].nm) == n && !strncmp(t[i].nm, s, n)) return t[i].bit;
    return 0;
}

/* one bracket element start char; returns 1 if it produced a single code point in *c, 0 if it added a class */
static int bracket_char(ps_t *ps, set_t *set, uint32_t *c) {
    const char *p = ps->p;
    if (ps->fl == PERL && *p == '\\' && p[1]) {
        int e = (unsigned char)p[1];
        ps->p += 2;
        switch (e) {
        case 'd': set->cls |= C_DIGIT; return 0;
        case 'D': set->ncls |= C_DIGIT; return 0;
        case 'w': set->cls |= C_WORDA; return 0;
        case 'W': set->ncls |= C_WORDA; return 0;
        case 's': set->cls |= C_SPACE; return 0;
        case 'S': set->ncls |= C_SPACE; return 0;
        case 'x': *c = parse_hex(ps); return 1;
        }
        int k = ctrl_escape(e);
        if (k >= 0) { *c = (uint32_t)k; return 1; }
        ps->p -= 1;
    }
    if (p[0] == '[' && (p[1] == '.' || p[1] == '=')) {
        char d = p[1];
        const char *q = p + 2; int n; uint32_t u = dec((const uint8_t *)q, strlen(q), 0, &n);
        if (q[n] == d && q[n + 1] == ']') { ps->p = q + n + 2; *c = u; return 1; }
        seterr(ps, "unsupported collating element");
        return 1;
    }
    int n; *c = dec((const uint8_t *)ps->p, strlen(ps->p), 0, &n);
    ps->p += n;
    return 1;
}

static anode *parse_bracket(ps_t *ps) {
    anode *a = mk(ps, A_SET);
    set_t *s = a->set = new_set(ps);
    ps->p++;
    if (*ps->p == '^') { s->neg = 1; ps->p++; }
    int first = 1;
    for (;;) {
        if (!*ps->p) { seterr(ps, "unmatched [ or [^"); break; }
        if (*ps->p == ']' && !first) { ps->p++; break; }
        first = 0;
        if (ps->p[0] == '[' && ps->p[1] == ':') {
            const char *e = strstr(ps->p + 2, ":]");
            unsigned bit = e ? class_by_name(ps->p + 2, (size_t)(e - ps->p - 2)) : 0;
            if (!bit) { seterr(ps, "invalid character class"); break; }
            s->cls |= bit; ps->p = e + 2;
            continue;
        }
        uint32_t lo;
        if (!bracket_char(ps, s, &lo)) continue;
        if (ps->p[0] == '-' && ps->p[1] && ps->p[1] != ']') {
            ps->p++;
            uint32_t hi;
            if (!bracket_char(ps, s, &hi)) { seterr(ps, "invalid range end"); break; }
            if (hi < lo) { seterr(ps, "invalid range end"); break; }
            set_add(s, lo, hi);
        } else set_add(s, lo, lo);
    }
    return a;
}

static anode *parse_group(ps_t *ps) {
    /* ps->p is just after the opening token */
    int saved_ic = ps->ic;
    anode *g = mk(ps, A_GROUP);
    g->cap = -1;
    int look = 0, behind = 0, neg = 0;
    if (ps->fl == PERL && ps->p[0] == '?') {
        char c = ps->p[1];
        if (c == ':') ps->p += 2;
        else if (c == '=' || c == '!') { look = 1; neg = c == '!'; ps->p += 2; }
        else if (c == '<' && (ps->p[2] == '=' || ps->p[2] == '!')) { look = 1; behind = 1; neg = ps->p[2] == '!'; ps->p += 3; }
        else if ((c == '<' && ps->p[2] != '=' && ps->p[2] != '!') || (c == 'P' && ps->p[1] && ps->p[2] == '<')) {
            const char *q = ps->p + (c == 'P' ? 3 : 2);
            const char *e = strchr(q, '>');
            if (!e || e == q) { seterr(ps, "bad group name"); return g; }
            ps->p = e + 1; g->cap = ++ps->ncap;               /* named group = numbered group */
        }
        else {
            const char *q = ps->p + 1; int on = 1, ic = ps->ic;
            while (*q && *q != ')' && *q != ':') {
                if (*q == '-') on = 0;
                else if (*q == 'i') ic = on;
                else if (*q != 'm' && *q != 's' && *q != 'x') { seterr(ps, "unsupported (? construct"); return g; }
                q++;
            }
            if (*q == ')') { ps->ic = ic; ps->p = q + 1; return mk(ps, A_EMPTY); }   /* (?i) lasts until the enclosing group ends */
            if (*q != ':') { seterr(ps, "unmatched ("); return g; }
            ps->ic = ic; ps->p = q + 1;
        }
    } else g->cap = ++ps->ncap;
    ps->depth++;
    anode *sub = parse_alt(ps);
    ps->depth--;
    if (at_close(ps)) ps->p += (ps->fl == BRE ? 2 : 1);
    else seterr(ps, "unmatched ( or \\(");
    ps->ic = saved_ic;
    if (look) { anode *l = mk(ps, A_LOOK); l->sub = sub; l->behind = behind; l->neg = neg; return l; }
    g->sub = sub;
    return g;
}

static int parse_interval(ps_t *ps, const char *q, int *mn, int *mx, const char **end) {
    /* q is after the opening brace; accepts m | m, | m,n | ,n (GNU) */
    int a = -1, b = -1, comma = 0;
    if (isdigit((unsigned char)*q)) { a = 0; while (isdigit((unsigned char)*q)) { a = a * 10 + (*q++ - '0'); if (a > 100000) a = 100000; } }
    if (*q == ',') { comma = 1; q++; if (isdigit((unsigned char)*q)) { b = 0; while (isdigit((unsigned char)*q)) { b = b * 10 + (*q++ - '0'); if (b > 100000) b = 100000; } } }
    if (ps->fl == BRE) { if (q[0] != '\\' || q[1] != '}') return 0; q += 2; }
    else { if (*q != '}') return 0; q++; }
    if (a < 0 && (!comma || b < 0)) return 0;
    if (ps->fl == PERL && a < 0) return 0;
    if (a < 0) a = 0;
    *mn = a; *mx = comma ? b : a;
    *end = q;
    return 1;
}

static anode *parse_atom(ps_t *ps, const char *bstart) {
    const char *p = ps->p;
    unsigned char ch = (unsigned char)*p;
    if (ps->fl == BRE) {
        if (ch == '\\') {
            char n = p[1];
            if (n == '(') { ps->p += 2; return parse_group(ps); }
            if (n == '{' || n == '+' || n == '?') { ps->p += 2; return lit(ps, (unsigned char)n); }
            return parse_escape(ps);
        }
        if (ch == '^' && p == bstart) { ps->p++; return assert_node(ps, AS_BOL); }
        if (ch == '$' && (p[1] == 0 || (p[1] == '\\' && (p[2] == ')' || p[2] == '|')))) { ps->p++; return assert_node(ps, AS_EOL); }
    } else {
        if (ch == '(') { ps->p++; return parse_group(ps); }
        if (ch == '^') { ps->p++; return assert_node(ps, AS_BOL); }
        if (ch == '$') { ps->p++; return assert_node(ps, AS_EOL); }
        if (ch == '\\') return parse_escape(ps);
        if (ch == '*' || ch == '+' || ch == '?') {
            if (ps->fl == PERL) seterr(ps, "nothing to repeat");
            ps->p++; return mk(ps, A_EMPTY);                    /* ERE (GNU): operator with nothing to repeat is ignored */
        }
    }
    if (ch == '.') { ps->p++; return mk(ps, A_ANY); }
    if (ch == '[') return parse_bracket(ps);
    int n; uint32_t u = dec((const uint8_t *)p, strlen(p), 0, &n);
    ps->p += n;
    return lit(ps, u);
}

static anode *parse_piece(ps_t *ps, const char *bstart) {
    anode *a = parse_atom(ps, bstart);
    if (ps->fl == BRE && a->t == A_ASSERT && a->kind == AS_BOL && ps->p == bstart + 1) return a;   /* ^* : literal star follows */
    for (;;) {
        const char *q = ps->p;
        int mn, mx;
        if (ps->fl == BRE) {
            if (*q == '*') { mn = 0; mx = -1; ps->p++; }
            else if (q[0] == '\\' && q[1] == '+') { mn = 1; mx = -1; ps->p += 2; }
            else if (q[0] == '\\' && q[1] == '?') { mn = 0; mx = 1; ps->p += 2; }
            else if (q[0] == '\\' && q[1] == '{') {
                const char *e;
                if (!parse_interval(ps, q + 2, &mn, &mx, &e)) { seterr(ps, "invalid content of \\{\\}"); return a; }
                ps->p = e;
            } else break;
        } else {
            if (*q == '*') { mn = 0; mx = -1; ps->p++; }
            else if (*q == '+') { mn = 1; mx = -1; ps->p++; }
            else if (*q == '?') { mn = 0; mx = 1; ps->p++; }
            else if (*q == '{') {
                const char *e;
                if (!parse_interval(ps, q + 1, &mn, &mx, &e)) break;      /* literal '{' */
                ps->p = e;
            } else break;
            if (ps->fl == PERL && (*ps->p == '?' || *ps->p == '+')) ps->p++;   /* lazy / possessive: same boolean result */
        }
        if (mx != -1 && mx < mn) { seterr(ps, "invalid content of {}"); return a; }
        if (mn > 1000 || mx > 1000) { seterr(ps, "repetition count too large"); return a; }
        anode *r = mk(ps, A_REP);
        r->sub = a; r->min = mn; r->max = mx;
        a = r;
    }
    return a;
}

static anode *parse_cat(ps_t *ps) {
    const char *bstart = ps->p;
    anode *cat = mk(ps, A_CAT);
    while (*ps->p && !ps->failed && !at_alt(ps) && !(ps->depth > 0 && at_close(ps))) {
        if (ps->depth == 0 && at_close(ps) && ps->fl != ERE) { seterr(ps, "unmatched ) or \\)"); break; }
        kid_add(ps, cat, parse_piece(ps, bstart));
    }
    return cat;
}

static anode *parse_alt(ps_t *ps) {
    anode *first = parse_cat(ps);
    if (!at_alt(ps)) return first;
    anode *alt = mk(ps, A_ALT);
    kid_add(ps, alt, first);
    while (at_alt(ps) && !ps->failed) {
        ps->p += (ps->fl == BRE ? 2 : 1);
        kid_add(ps, alt, parse_cat(ps));
    }
    return alt;
}

/* ------------------------------------------------------------- emit */
#define MAX_PROG 200000
typedef struct { re_t *re; int slot; int failed; char *err; size_t errlen; } em_t;

static int emit_i(em_t *e, int op, int x, int y) {
    re_t *r = e->re;
    if (r->n >= MAX_PROG) { if (!e->failed) { e->failed = 1; snprintf(e->err, e->errlen, "regular expression too big"); } return 0; }
    if (r->n == r->cap) { r->cap = r->cap ? r->cap * 2 : 64; r->p = xrealloc(r->p, r->cap * sizeof *r->p); }
    ins_t *i = &r->p[r->n];
    memset(i, 0, sizeof *i);
    i->op = (uint8_t)op; i->x = x; i->y = y;
    return r->n++;
}

static int nullable(const anode *a) {
    switch (a->t) {
    case A_CHAR: case A_ANY: case A_SET: return 0;
    case A_CAT: for (int i = 0; i < a->nkid; i++) if (!nullable(a->kid[i])) return 0; return 1;
    case A_ALT: for (int i = 0; i < a->nkid; i++) if (nullable(a->kid[i])) return 1; return 0;
    case A_REP: return a->min == 0 || nullable(a->sub);
    case A_GROUP: return nullable(a->sub);
    }
    return 1;
}

static void emit(em_t *e, const anode *a) {
    if (e->failed) return;
    re_t *r = e->re;
    int k;
    switch (a->t) {
    case A_CHAR: k = emit_i(e, I_CHAR, 0, 0); if (e->failed) return; r->p[k].c = a->c; r->p[k].f1 = (uint8_t)a->ic; break;
    case A_ANY: emit_i(e, I_ANY, 0, 0); break;
    case A_SET: k = emit_i(e, I_SET, 0, 0); if (e->failed) return; r->p[k].set = a->set; break;
    case A_EMPTY: break;
    case A_CAT: for (int i = 0; i < a->nkid; i++) emit(e, a->kid[i]); break;
    case A_ALT: {
        int *jmps = xmalloc(a->nkid * sizeof *jmps), nj = 0;
        for (int i = 0; i < a->nkid && !e->failed; i++) {
            if (i < a->nkid - 1) {
                int sp = emit_i(e, I_SPLIT, 0, 0);
                if (e->failed) break;
                r->p[sp].x = sp + 1;
                emit(e, a->kid[i]);
                int j = emit_i(e, I_JMP, 0, 0);
                if (e->failed) break;
                jmps[nj++] = j;
                r->p[sp].y = r->n;
            } else emit(e, a->kid[i]);
        }
        if (!e->failed) for (int i = 0; i < nj; i++) r->p[jmps[i]].x = r->n;
        free(jmps);
        break;
    }
    case A_GROUP:
        if (a->cap >= 0) emit_i(e, I_SAVE, 2 * a->cap, 0);
        emit(e, a->sub);
        if (a->cap >= 0) emit_i(e, I_SAVE, 2 * a->cap + 1, 0);
        break;
    case A_ASSERT: emit_i(e, I_ASSERT, a->kind, 0); break;
    case A_BACKREF: k = emit_i(e, I_BACKREF, a->cap, 0); if (e->failed) return; r->p[k].f1 = (uint8_t)a->ic; break;
    case A_LOOK:
        k = emit_i(e, I_LOOK, 0, 0);
        if (e->failed) return;
        r->p[k].f1 = (uint8_t)a->neg; r->p[k].f2 = (uint8_t)a->behind;
        emit(e, a->sub);
        emit_i(e, I_LOOKEND, 0, 0);
        r->p[k].y = r->n;
        break;
    case A_REP: {
        for (int i = 0; i < a->min && !e->failed; i++) emit(e, a->sub);
        if (a->max == -1) {
            int nl = nullable(a->sub), slot = nl ? e->slot++ : -1;
            int L = emit_i(e, I_SPLIT, 0, 0);
            if (e->failed) return;
            r->p[L].x = L + 1;
            if (nl) emit_i(e, I_MARK, slot, 0);
            emit(e, a->sub);
            if (nl) emit_i(e, I_CHK, slot, 0);
            emit_i(e, I_JMP, L, 0);
            if (!e->failed) r->p[L].y = r->n;
        } else {
            int cnt = a->max - a->min;
            int *sp = xmalloc((cnt ? cnt : 1) * sizeof *sp), ns = 0;
            for (int i = 0; i < cnt && !e->failed; i++) {
                int s = emit_i(e, I_SPLIT, 0, 0);
                if (e->failed) break;
                r->p[s].x = s + 1;
                sp[ns++] = s;
                emit(e, a->sub);
            }
            if (!e->failed) for (int i = 0; i < ns; i++) r->p[sp[i]].y = r->n;
            free(sp);
        }
        break;
    }
    }
}

/* --------------------------------------------------------------- VM */
typedef struct { int pc, slot; long val; size_t pos; } bent_t;
typedef struct {
    const ins_t *prog; const uint8_t *s; size_t len; int nslots, ascii;
    bent_t *stk; size_t sp, cap; long steps; int blown;
} vm_t;
#define STEP_LIMIT 5000000L

static void push(vm_t *m, int pc, int slot, long val, size_t pos) {
    if (m->sp == m->cap) { m->cap = m->cap ? m->cap * 2 : 256; m->stk = xrealloc(m->stk, m->cap * sizeof *m->stk); }
    m->stk[m->sp++] = (bent_t){ pc, slot, val, pos };
}

static int isw_at(const vm_t *m, size_t pos) {
    if (pos >= m->len) return 0;
    int n; uint32_t c = dec(m->s, m->len, pos, &n);
    return m->ascii ? (c < 128 && cls_has(C_WORD, c)) : cls_has(C_WORD, c);
}
static int isw_before(const vm_t *m, size_t pos) {
    if (!pos) return 0;
    uint8_t c = m->s[pos - 1];
    return c >= 0x80 ? !m->ascii : cls_has(C_WORD, c);
}
static int check_assert(const vm_t *m, int kind, size_t pos) {
    switch (kind) {
    case AS_BOL: return pos == 0;
    case AS_EOL: return pos == m->len;
    case AS_WORDB: return isw_before(m, pos) != isw_at(m, pos);
    case AS_NWORDB: return isw_before(m, pos) == isw_at(m, pos);
    case AS_BOW: return !isw_before(m, pos) && isw_at(m, pos);
    case AS_EOW: return isw_before(m, pos) && !isw_at(m, pos);
    }
    return 0;
}

static int vm_run(vm_t *m, int pc, size_t pos, long *slots, long target, size_t *endp) {
    size_t base = m->sp;
    const uint8_t *s = m->s; size_t len = m->len;
    for (;;) {
        if (++m->steps > STEP_LIMIT) { m->blown = 1; m->sp = base; return 0; }
        const ins_t *I = &m->prog[pc];
        int n;
        switch (I->op) {
        case I_CHAR:
            if (pos < len) { uint32_t c = dec(s, len, pos, &n); if ((I->f1 ? fold(c) : c) == I->c) { pos += n; pc++; continue; } }
            goto fail;
        case I_ANY:
            if (pos < len) { dec(s, len, pos, &n); pos += n; pc++; continue; }
            goto fail;
        case I_SET:
            if (pos < len) { uint32_t c = dec(s, len, pos, &n); if (set_match(I->set, c)) { pos += n; pc++; continue; } }
            goto fail;
        case I_SPLIT: push(m, I->y, 0, 0, pos); pc = I->x; continue;
        case I_JMP: pc = I->x; continue;
        case I_SAVE: case I_MARK: push(m, -1, I->x, slots[I->x], 0); slots[I->x] = (long)pos; pc++; continue;
        case I_CHK: if (slots[I->x] == (long)pos) goto fail; pc++; continue;
        case I_ASSERT: if (check_assert(m, I->x, pos)) { pc++; continue; } goto fail;
        case I_BACKREF: {
            long a = slots[2 * I->x], b = slots[2 * I->x + 1];
            if (a < 0 || b < a) goto fail;
            size_t l = (size_t)(b - a);
            if (pos + l > len) goto fail;
            for (size_t i = 0; i < l; i++) {
                uint32_t x = s[a + i], y = s[pos + i];
                if (I->f1 ? (fold(x) != fold(y)) : (x != y)) goto fail;
            }
            pos += l; pc++; continue;
        }
        case I_LOOK: {
            long *tmp = xmalloc((size_t)m->nslots * sizeof *tmp);
            int r = 0; size_t e;
            if (!I->f2) { memcpy(tmp, slots, (size_t)m->nslots * sizeof *tmp); r = vm_run(m, pc + 1, pos, tmp, -1, &e); }
            else {
                for (size_t p0 = pos + 1; p0-- > 0;) {
                    if (p0 < len && p0 > 0 && (s[p0] & 0xC0) == 0x80) continue;
                    memcpy(tmp, slots, (size_t)m->nslots * sizeof *tmp);
                    if (vm_run(m, pc + 1, p0, tmp, (long)pos, &e)) { r = 1; break; }
                    if (m->blown) break;
                }
            }
            free(tmp);
            if (m->blown) { m->sp = base; return 0; }
            if (r != I->f1) { pc = I->y; continue; }
            goto fail;
        }
        case I_LOOKEND: case I_MATCH:
            if (target >= 0 && (long)pos != target) goto fail;
            *endp = pos; m->sp = base; return 1;
        }
    fail:
        for (;;) {
            if (m->sp == base) return 0;
            bent_t *b = &m->stk[--m->sp];
            if (b->pc < 0) { slots[b->slot] = b->val; continue; }
            pc = b->pc; pos = b->pos;
            break;
        }
    }
}

/* -------------------------------------------------------------- API */
re_t *re_compile(const char *pat, int flavor, int icase, char *err, size_t errlen) {
    ps_t ps; memset(&ps, 0, sizeof ps);
    ps.p = pat; ps.fl = flavor == 0 ? BRE : flavor == 1 ? ERE : PERL; ps.ic = icase; ps.err = err; ps.errlen = errlen;
    anode *root = parse_alt(&ps);
    if (!ps.failed && ps.maxref > ps.ncap) seterr(&ps, "invalid back reference");
    if (!ps.failed && *ps.p && ps.fl != ERE) seterr(&ps, "unmatched ) or \\)");
    re_t *re = xcalloc(1, sizeof *re);
    re->ncap = ps.ncap; re->icase = icase; re->ascii = (ps.fl == PERL);
    re->sets = ps.sets; re->nsets = ps.nsets;
    int ok = !ps.failed;
    if (ok) {
        em_t e = { re, 2 * (ps.ncap + 1), 0, err, errlen };
        emit(&e, root);
        emit_i(&e, I_MATCH, 0, 0);
        ok = !e.failed;
        re->nslots = e.slot;
    }
    for (size_t i = 0; i < ps.nmem; i++) free(ps.mem[i]);
    free(ps.mem);
    if (!ok) { re_free(re); return NULL; }
    return re;
}

void re_free(re_t *re) {
    if (!re) return;
    for (int i = 0; i < re->nsets; i++) { free(re->sets[i]->r); free(re->sets[i]); }
    free(re->sets); free(re->p); free(re);
}

int re_search(const re_t *re, const char *str, size_t len) {
    static vm_t m;                                        /* reused stack between calls */
    static long *slots; static int scap;
    if (re->nslots > scap) { scap = re->nslots; slots = xrealloc(slots, (size_t)scap * sizeof *slots); }
    m.prog = re->p; m.s = (const uint8_t *)str; m.len = len; m.nslots = re->nslots; m.ascii = re->ascii;
    m.sp = 0; m.steps = 0; m.blown = 0;
    for (size_t start = 0;; ) {
        for (int i = 0; i < re->nslots; i++) slots[i] = -1;
        size_t e;
        if (vm_run(&m, 0, start, slots, -1, &e)) return 1;
        if (m.blown) { static int warned; if (!warned++) fsl_warn("regular expression too expensive on some path; treated as no match"); return 0; }
        if (start >= len) break;
        start++;
        while (start < len && (m.s[start] & 0xC0) == 0x80) start++;
    }
    return 0;
}
