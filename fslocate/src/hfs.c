/* HFS+ / HFSX (incl. HFS+ embedded in an HFS wrapper) and classic HFS.
 * Written from Apple TN1150 / Inside Macintosh: volume header -> catalog
 * B-tree -> walk the leaf chain; records give (parent CNID, name, CNID).
 * Journal is not replayed (a warning is printed if it holds transactions). */
#include "fsl.h"

static uint16_t h16(const uint8_t *p) { return (uint16_t)((p[0] << 8) | p[1]); }
static uint32_t h32(const uint8_t *p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3]; }
static uint64_t h64(const uint8_t *p) { return ((uint64_t)h32(p) << 32) | h32(p + 4); }

typedef struct { uint32_t start, count; } hext_t;
typedef struct {
    blk_t *b; uint64_t base; uint32_t bs;
    hext_t *e; size_t n, cap;
} hfork_t;

static void fork_add(hfork_t *f, uint32_t start, uint32_t count) {
    if (!count) return;
    if (f->n == f->cap) { f->cap = f->cap ? f->cap * 2 : 16; f->e = xrealloc(f->e, f->cap * sizeof *f->e); }
    f->e[f->n++] = (hext_t){ start, count };
}

static int fork_read(const hfork_t *f, uint64_t off, uint8_t *dst, size_t n) {
    uint64_t lo = 0;
    for (size_t i = 0; i < f->n && n; i++) {
        uint64_t len = (uint64_t)f->e[i].count * f->bs;
        if (off < lo + len) {
            uint64_t in = off - lo;
            size_t take = (len - in) < n ? (size_t)(len - in) : n;
            if (blk_read(f->b, f->base + (uint64_t)f->e[i].start * f->bs + in, dst, take)) return -1;
            off += take; dst += take; n -= take;
        }
        lo += len;
    }
    return n ? -1 : 0;
}

typedef void (*rec_cb)(void *ctx, const uint8_t *rec, unsigned len);

static int bt_leaves(const hfork_t *f, rec_cb cb, void *ctx) {
    uint8_t hdr[64];
    if (fork_read(f, 0, hdr, sizeof hdr)) return -1;
    unsigned ns = h16(hdr + 32);
    uint32_t node = h32(hdr + 24), total = h32(hdr + 36);
    if (ns < 512 || ns > 65536 || (ns & (ns - 1))) return -1;
    uint8_t *buf = xmalloc(ns);
    for (uint32_t cnt = 0; node && cnt <= total; cnt++) {
        if (fork_read(f, (uint64_t)node * ns, buf, ns) || (int8_t)buf[8] != -1) break;
        unsigned nrec = h16(buf + 10);
        uint32_t next = h32(buf);
        if (14 + 2 * (nrec + 1) > ns) break;
        for (unsigned i = 0; i < nrec; i++) {
            unsigned off = h16(buf + ns - 2 * (i + 1)), end = h16(buf + ns - 2 * (i + 2));
            if (off < 14 || end <= off || end > ns - 2 * (nrec + 1)) continue;
            cb(ctx, buf + off, end - off);
        }
        node = next;
    }
    free(buf);
    return 0;
}

/* ---- extents overflow (only needed when the catalog has > 8 extents) ---- */
typedef struct { hfork_t *out; uint32_t fileid; } ovctx_t;
static void cb_overflow(void *c, const uint8_t *rec, unsigned len) {
    ovctx_t *o = c;
    if (len < 12 + 64) return;
    unsigned kl = h16(rec);
    if (kl != 10 || rec[2] != 0 || h32(rec + 4) != o->fileid) return;
    for (int i = 0; i < 8; i++) fork_add(o->out, h32(rec + 12 + 8 * i), h32(rec + 16 + 8 * i));
}

/* ---- text ---- */
static const uint16_t macroman[128] = {
    0xC4,0xC5,0xC7,0xC9,0xD1,0xD6,0xDC,0xE1,0xE0,0xE2,0xE4,0xE3,0xE5,0xE7,0xE9,0xE8,
    0xEA,0xEB,0xED,0xEC,0xEE,0xEF,0xF1,0xF3,0xF2,0xF4,0xF6,0xF5,0xFA,0xF9,0xFB,0xFC,
    0x2020,0xB0,0xA2,0xA3,0xA7,0x2022,0xB6,0xDF,0xAE,0xA9,0x2122,0xB4,0xA8,0x2260,0xC6,0xD8,
    0x221E,0xB1,0x2264,0x2265,0xA5,0xB5,0x2202,0x2211,0x220F,0x3C0,0x222B,0xAA,0xBA,0x3A9,0xE6,0xF8,
    0xBF,0xA1,0xAC,0x221A,0x192,0x2248,0x2206,0xAB,0xBB,0x2026,0xA0,0xC0,0xC3,0xD5,0x152,0x153,
    0x2013,0x2014,0x201C,0x201D,0x2018,0x2019,0xF7,0x25CA,0xFF,0x178,0x2044,0x20AC,0x2039,0x203A,0xFB01,0xFB02,
    0x2021,0xB7,0x201A,0x201E,0x2030,0xC2,0xCA,0xC1,0xCB,0xC8,0xCD,0xCE,0xCF,0xCC,0xD3,0xD4,
    0xF8FF,0xD2,0xDA,0xDB,0xD9,0x131,0x2C6,0x2DC,0xAF,0x2D8,0x2D9,0x2DA,0xB8,0x2DD,0x2DB,0x2C7 };

static size_t macroman_to_utf8(const uint8_t *s, size_t n, char *o0) {
    char *o = o0;
    for (size_t i = 0; i < n; i++) {
        uint32_t c = s[i];
        if (c >= 0x80) c = macroman[c - 0x80];
        else if (c == '/') c = ':';       /* POSIX view of an on-disk '/' */
        else if (c == 0) c = '?';
        if (c < 0x80) *o++ = (char)c;
        else if (c < 0x800) { *o++ = (char)(0xC0 | (c >> 6)); *o++ = (char)(0x80 | (c & 63)); }
        else { *o++ = (char)(0xE0 | (c >> 12)); *o++ = (char)(0x80 | ((c >> 6) & 63)); *o++ = (char)(0x80 | (c & 63)); }
    }
    *o = 0;
    return (size_t)(o - o0);
}

typedef struct { uint32_t cnid, node; } imap_t;
typedef struct {
    scan_t *s; int classic;
    imap_t *im; size_t nim, cap;
    int64_t root_mtime;
} cat_t;

#define HFS_EPOCH 2082844800ll

static void cb_cat(void *c, const uint8_t *rec, unsigned len) {
    cat_t *ct = c;
    unsigned nl, doff;
    uint32_t parent;
    const uint8_t *name;
    if (ct->classic) {
        if (len < 7) return;
        unsigned kl = rec[0];
        parent = h32(rec + 2); nl = rec[6]; name = rec + 7;
        if (7 + nl > len) return;
        doff = (1 + kl + 1) & ~1u;
    } else {
        if (len < 8) return;
        unsigned kl = h16(rec);
        parent = h32(rec + 2); nl = h16(rec + 6); name = rec + 8;
        if (8 + 2 * nl > len) return;
        doff = (2 + kl + 1) & ~1u;
    }
    if (doff + 2 > len) return;
    const uint8_t *d = rec + doff;
    unsigned dlen = len - doff;
    int isdir; uint32_t cnid = 0; uint32_t md;
    if (ct->classic) {
        if (d[0] == 1 && dlen >= 18) { isdir = 1; cnid = h32(d + 6); md = h32(d + 14); }
        else if (d[0] == 2 && dlen >= 52) { isdir = 0; md = h32(d + 48); }
        else return;
    } else {
        unsigned t = h16(d);
        if (t == 1 && dlen >= 32) { isdir = 1; cnid = h32(d + 8); md = h32(d + 16); }
        else if (t == 2 && dlen >= 32) { isdir = 0; md = h32(d + 16); }
        else return;
    }
    int64_t mt = md > HFS_EPOCH ? (int64_t)md - HFS_EPOCH : 0;
    if (parent == 1) { if (isdir && cnid == 2) ct->root_mtime = mt; return; }
    if (!nl) return;

    char *u8 = xmalloc((size_t)nl * 3 + 1);
    if (ct->classic) macroman_to_utf8(name, nl, u8);
    else {
        if (isdir && nl >= 4 && !h16(name) && !h16(name + 2)) { free(u8); return; }          /* "\0\0\0\0HFS+ Private Data" */
        uint16_t *u16 = xmalloc((size_t)nl * 2 + 2);
        for (unsigned i = 0; i < nl; i++) u16[i] = h16(name + 2 * i);
        free(u8);
        u8 = xmalloc((size_t)nl * 4 + 1);
        nfc_utf16_to_utf8(u16, nl, u8);                       /* HFS+ stores NFD; paths are searched as NFC */
        free(u16);
        if (isdir && !strncmp(u8, ".HFS+ Private Directory Data", 28)) { free(u8); return; }
    }
    uint32_t id = scan_add(ct->s, u8, parent, N_USED | (isdir ? N_DIR : 0), isdir ? mt : 0);
    free(u8);
    if (isdir) {
        if (ct->nim == ct->cap) { ct->cap = ct->cap ? ct->cap * 2 : 256; ct->im = xrealloc(ct->im, ct->cap * sizeof *ct->im); }
        ct->im[ct->nim++] = (imap_t){ cnid, id };
    }
}

static int im_cmp(const void *a, const void *b) {
    const imap_t *x = a, *y = b;
    return x->cnid < y->cnid ? -1 : x->cnid > y->cnid;
}

int hfs_scan(blk_t *b, scan_t *s) {
    uint8_t h[1024];
    if (blk_read(b, 1024, h, sizeof h)) return 1;
    uint16_t sig = h16(h);
    uint64_t base = 0;
    int classic = 0;
    if (sig == 0x4244) {                                        /* 'BD': HFS MDB */
        if (h16(h + 124) == 0x482B) {                           /* wrapped HFS+ */
            base = (uint64_t)h16(h + 28) * 512 + (uint64_t)h16(h + 126) * h32(h + 20);
            if (blk_read(b, base + 1024, h, sizeof h)) return -1;
            sig = h16(h);
        } else classic = 1;
    }
    hfork_t cat; memset(&cat, 0, sizeof cat);
    cat.b = b;
    cat_t ct; memset(&ct, 0, sizeof ct);
    ct.s = s; ct.classic = classic;

    if (classic) {
        cat.bs = h32(h + 20);
        if (!cat.bs || cat.bs % 512) return -1;
        cat.base = (uint64_t)h16(h + 28) * 512;
        uint32_t csize = h32(h + 146);
        uint64_t sum = 0;
        for (int i = 0; i < 3; i++) { fork_add(&cat, h16(h + 150 + 4 * i), h16(h + 152 + 4 * i)); sum += (uint64_t)h16(h + 152 + 4 * i) * cat.bs; }
        if (sum < csize) fsl_warn("hfs: catalog continues in the extents overflow file, result will be incomplete");
        VLOG("  HFS (classic): allocation block %u B\n", cat.bs);
    } else {
        if (sig != 0x482B && sig != 0x4858) return 1;
        unsigned ver = h16(h + 2);
        if (ver != 4 && ver != 5) return 1;
        cat.bs = h32(h + 40);
        if (cat.bs < 512 || cat.bs > (1u << 20) || (cat.bs & (cat.bs - 1))) return -1;
        cat.base = base;
        uint32_t want = h32(h + 272 + 12);
        uint64_t have = 0;
        for (int i = 0; i < 8; i++) { uint32_t st = h32(h + 272 + 16 + 8 * i), cn = h32(h + 272 + 20 + 8 * i); fork_add(&cat, st, cn); have += cn; }
        if (have < want) {                                      /* fragmented catalog: consult the extents overflow file */
            hfork_t ext; memset(&ext, 0, sizeof ext);
            ext.b = b; ext.base = base; ext.bs = cat.bs;
            for (int i = 0; i < 8; i++) fork_add(&ext, h32(h + 192 + 16 + 8 * i), h32(h + 192 + 20 + 8 * i));
            ovctx_t ov = { &cat, 4 };
            bt_leaves(&ext, cb_overflow, &ov);
            free(ext.e);
        }
        VLOG("  %s: block %u B, %u blocks%s\n", sig == 0x4858 ? "HFSX" : "HFS+", cat.bs, h32(h + 44),
             (h32(h + 4) & 0x2000) ? ", journaled" : "");
        if (h32(h + 4) & 0x2000) {                              /* warn if the journal still holds transactions */
            uint8_t jib[52], jh[32];
            uint32_t jb = h32(h + 12);
            if (!blk_read(b, base + (uint64_t)jb * cat.bs, jib, sizeof jib) && (h32(jib) & 1)) {
                uint64_t joff = h64(jib + 36);
                if (!blk_read(b, base + joff, jh, sizeof jh) && h32(jh) == 0x4a4e4c78 && h64(jh + 8) != h64(jh + 16))
                    fsl_warn("hfs: journal has unreplayed transactions; result may miss recent changes");
            }
        }
    }
    blk_set_chunk(b, 64 * 1024);
    if (!cat.n) { free(cat.e); return -1; }

    s->root = scan_add(s, "", 0, N_USED | N_DIR, 0);
    ct.im = xmalloc(256 * sizeof *ct.im); ct.cap = 256;
    ct.im[ct.nim++] = (imap_t){ 2, s->root };
    int rc = bt_leaves(&cat, cb_cat, &ct);
    free(cat.e);
    if (rc) { free(ct.im); return -1; }

    qsort(ct.im, ct.nim, sizeof *ct.im, im_cmp);
    for (size_t i = 0; i < s->cnt; i++) {
        if (i == s->root) continue;
        imap_t key = { s->n[i].parent, 0 };
        const imap_t *hit = bsearch(&key, ct.im, ct.nim, sizeof *ct.im, im_cmp);
        s->n[i].parent = hit ? hit->node : 0xFFFFFFFFu;
    }
    s->n[s->root].mtime = ct.root_mtime;
    free(ct.im);
    return 0;
}
