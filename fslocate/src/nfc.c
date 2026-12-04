/* Unicode NFC for names stored decomposed (HFS+ keeps NFD). BMP only; supplementary
 * characters pass through unchanged. Canonical reordering + composition, plus Hangul. */
#include "fsl.h"
#include "nfc_tables.h"

static unsigned ccc_of(uint32_t c) {
    if (c < 0x300) return 0;
    size_t lo = 0, hi = NFC_NCCC;
    while (lo < hi) { size_t m = (lo + hi) / 2; if (nfc_ccc[m][0] < c) lo = m + 1; else hi = m; }
    return (lo < NFC_NCCC && nfc_ccc[lo][0] == c) ? nfc_ccc[lo][1] : 0;
}

static uint32_t compose_pair(uint32_t a, uint32_t b) {
    if (a >= 0x1100 && a < 0x1113 && b >= 0x1161 && b < 0x1176)                 /* L + V */
        return 0xAC00 + ((a - 0x1100) * 21 + (b - 0x1161)) * 28;
    if (a >= 0xAC00 && a < 0xAC00 + 11172 && (a - 0xAC00) % 28 == 0 && b > 0x11A7 && b < 0x11C3)   /* LV + T */
        return a + (b - 0x11A7);
    if (a > 0xFFFF || b > 0xFFFF) return 0;
    size_t lo = 0, hi = NFC_NPAIRS;
    while (lo < hi) {
        size_t m = (lo + hi) / 2;
        if (nfc_pairs[m][0] < a || (nfc_pairs[m][0] == a && nfc_pairs[m][1] < b)) lo = m + 1; else hi = m;
    }
    return (lo < NFC_NPAIRS && nfc_pairs[lo][0] == a && nfc_pairs[lo][1] == b) ? nfc_pairs[lo][2] : 0;
}

/* in: n UTF-16 code units (host order); out: >= 4*n+1 bytes. '/' in the input becomes ':' (POSIX view of HFS+). */
size_t nfc_utf16_to_utf8(const uint16_t *in, size_t n, char *out) {
    uint32_t *cp = xmalloc((n + 1) * sizeof *cp);
    size_t k = 0;
    for (size_t i = 0; i < n; i++) {
        uint32_t c = in[i];
        if (c >= 0xD800 && c < 0xDC00 && i + 1 < n && in[i + 1] >= 0xDC00 && in[i + 1] < 0xE000) {
            c = 0x10000 + ((c - 0xD800) << 10) + (in[i + 1] - 0xDC00); i++;
        } else if (c >= 0xD800 && c < 0xE000) c = 0xFFFD;
        if (c == 0) c = '?'; else if (c == '/') c = ':';
        cp[k++] = c;
    }
    /* canonical ordering: stable sort of each run of combining marks by class */
    for (size_t i = 0; i < k;) {
        if (!ccc_of(cp[i])) { i++; continue; }
        size_t j = i;
        while (j < k && ccc_of(cp[j])) j++;
        for (size_t a = i + 1; a < j; a++) {
            uint32_t v = cp[a]; unsigned cv = ccc_of(v); size_t b = a;
            while (b > i && ccc_of(cp[b - 1]) > cv) { cp[b] = cp[b - 1]; b--; }
            cp[b] = v;
        }
        i = j;
    }
    /* composition */
    size_t w = 0; long starter = -1; unsigned last_ccc = 0;
    for (size_t i = 0; i < k; i++) {
        uint32_t c = cp[i]; unsigned cc = ccc_of(c);
        if (starter >= 0) {
            int blocked = (w - 1 != (size_t)starter) && (last_ccc >= cc || last_ccc == 0);
            if (!blocked) {
                uint32_t comp = compose_pair(cp[starter], c);
                if (comp) { cp[starter] = comp; continue; }
            }
        }
        cp[w++] = c;
        if (cc == 0) { starter = (long)(w - 1); last_ccc = 0; } else last_ccc = cc;
    }
    char *o = out;
    for (size_t i = 0; i < w; i++) {
        uint32_t c = cp[i];
        if (c < 0x80) *o++ = (char)c;
        else if (c < 0x800) { *o++ = (char)(0xC0 | (c >> 6)); *o++ = (char)(0x80 | (c & 63)); }
        else if (c < 0x10000) { *o++ = (char)(0xE0 | (c >> 12)); *o++ = (char)(0x80 | ((c >> 6) & 63)); *o++ = (char)(0x80 | (c & 63)); }
        else { *o++ = (char)(0xF0 | (c >> 18)); *o++ = (char)(0x80 | ((c >> 12) & 63)); *o++ = (char)(0x80 | ((c >> 6) & 63)); *o++ = (char)(0x80 | (c & 63)); }
    }
    *o = 0;
    free(cp);
    return (size_t)(o - out);
}
