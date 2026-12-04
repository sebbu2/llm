/* FAT12/16/32 and exFAT, parsed directly from the raw volume (read-only).
 * FAT has no flat file table, so directories are read cluster by cluster
 * straight from the device - the OS directory API is never used. */
#include "fsl.h"

/* FAT short names are stored in the OEM code page; CP437 is the default one */
static const uint16_t cp437_hi[128] = {
    0x00C7, 0x00FC, 0x00E9, 0x00E2, 0x00E4, 0x00E0, 0x00E5, 0x00E7, 0x00EA, 0x00EB, 0x00E8, 0x00EF, 0x00EE, 0x00EC, 0x00C4, 0x00C5, 0x00C9, 0x00E6, 0x00C6, 0x00F4, 0x00F6, 0x00F2, 0x00FB, 0x00F9, 0x00FF, 0x00D6, 0x00DC, 0x00A2, 0x00A3, 0x00A5, 0x20A7, 0x0192, 0x00E1, 0x00ED, 0x00F3, 0x00FA, 0x00F1, 0x00D1, 0x00AA, 0x00BA, 0x00BF, 0x2310, 0x00AC, 0x00BD, 0x00BC, 0x00A1, 0x00AB, 0x00BB, 0x2591, 0x2592, 0x2593, 0x2502, 0x2524, 0x2561, 0x2562, 0x2556, 0x2555, 0x2563, 0x2551, 0x2557, 0x255D, 0x255C, 0x255B, 0x2510, 0x2514, 0x2534, 0x252C, 0x251C, 0x2500, 0x253C, 0x255E, 0x255F, 0x255A, 0x2554, 0x2569, 0x2566, 0x2560, 0x2550, 0x256C, 0x2567, 0x2568, 0x2564, 0x2565, 0x2559, 0x2558, 0x2552, 0x2553, 0x256B, 0x256A, 0x2518, 0x250C, 0x2588, 0x2584, 0x258C, 0x2590, 0x2580, 0x03B1, 0x00DF, 0x0393, 0x03C0, 0x03A3, 0x03C3, 0x00B5, 0x03C4, 0x03A6, 0x0398, 0x03A9, 0x03B4, 0x221E, 0x03C6, 0x03B5, 0x2229, 0x2261, 0x00B1, 0x2265, 0x2264, 0x2320, 0x2321, 0x00F7, 0x2248, 0x00B0, 0x2219, 0x00B7, 0x221A, 0x207F, 0x00B2, 0x25A0, 0x00A0 };

static size_t cp437_to_utf8(const uint8_t *s, size_t n, char *o0) {
    char *o = o0;
    for (size_t i = 0; i < n; i++) {
        uint32_t c = s[i] >= 0x80 ? cp437_hi[s[i] - 0x80] : s[i];
        if (!c || c == '/') c = '?';
        if (c < 0x80) *o++ = (char)c;
        else if (c < 0x800) { *o++ = (char)(0xC0 | (c >> 6)); *o++ = (char)(0x80 | (c & 63)); }
        else { *o++ = (char)(0xE0 | (c >> 12)); *o++ = (char)(0x80 | ((c >> 6) & 63)); *o++ = (char)(0x80 | (c & 63)); }
    }
    *o = 0;
    return (size_t)(o - o0);
}

typedef struct {
    blk_t *b;
    int type;                      /* 12, 16, 32, 64 (= exFAT) */
    uint64_t csz, fat_off, data_off, root_off;
    uint32_t root_size, root_cl, ncl;
} fat_t;

static uint32_t fat_next(fat_t *f, uint32_t cl) {
    uint8_t t[4];
    uint32_t v;
    switch (f->type) {
    case 12:
        if (blk_read(f->b, f->fat_off + cl + cl / 2, t, 2)) return 0;
        v = le16(t); v = (cl & 1) ? v >> 4 : v & 0xFFF;
        if (v >= 0xFF7) return 0;
        break;
    case 16:
        if (blk_read(f->b, f->fat_off + (uint64_t)cl * 2, t, 2)) return 0;
        v = le16(t);
        if (v >= 0xFFF7) return 0;
        break;
    case 32:
        if (blk_read(f->b, f->fat_off + (uint64_t)cl * 4, t, 4)) return 0;
        v = le32(t) & 0x0FFFFFFFu;
        if (v >= 0x0FFFFFF7u) return 0;
        break;
    default:
        if (blk_read(f->b, f->fat_off + (uint64_t)cl * 4, t, 4)) return 0;
        v = le32(t);
        if (v >= 0xFFFFFFF7u) return 0;
    }
    return (v < 2 || v >= f->ncl + 2) ? 0 : v;
}

static int read_dir(fat_t *f, uint32_t first, int contig, uint64_t len, buf_t *out) {
    out->len = 0;
    if (first == 0 && f->type < 32) {                 /* FAT12/16 fixed root directory */
        buf_reserve(out, f->root_size);
        if (blk_read(f->b, f->root_off, out->p, f->root_size)) return -1;
        out->len = f->root_size;
        return 0;
    }
    uint32_t cl = first, guard = 0;
    while (cl >= 2 && cl < f->ncl + 2 && guard++ <= f->ncl) {
        if (out->len + f->csz > (64u << 20)) break;   /* sanity cap: 64 MiB per directory */
        buf_reserve(out, (size_t)f->csz);
        if (blk_read(f->b, f->data_off + (uint64_t)(cl - 2) * f->csz, out->p + out->len, (size_t)f->csz)) break;
        out->len += (size_t)f->csz;
        if (contig) { if (out->len >= len) break; cl++; }
        else cl = fat_next(f, cl);
    }
    return out->len ? 0 : -1;
}

typedef struct { uint32_t node, cl; uint64_t len; int contig; } dstk_t;

static uint8_t lfn_sum(const uint8_t *n11) {
    uint8_t s = 0;
    for (int i = 0; i < 11; i++) s = (uint8_t)(((s >> 1) | (s << 7)) + n11[i]);
    return s;
}

static void parse_fat_dir(const buf_t *d, uint32_t node, scan_t *s, fat_t *f,
                          dstk_t **stk, size_t *sp, size_t *scap, uint8_t *seen) {
    uint8_t lfn[20 * 26];
    int lfn_ok = 0, lfn_n = 0;
    uint8_t lfn_chk = 0;
    char name[1024];
    for (size_t off = 0; off + 32 <= d->len; off += 32) {
        const uint8_t *e = d->p + off;
        if (e[0] == 0x00) break;
        if (e[0] == 0xE5) { lfn_ok = 0; continue; }
        uint8_t attr = e[0x0B];
        if ((attr & 0x3F) == 0x0F) {                  /* long-name fragment */
            unsigned idx = e[0] & 0x1F;
            if (idx < 1 || idx > 20) { lfn_ok = 0; continue; }
            if (e[0] & 0x40) { memset(lfn, 0xFF, sizeof lfn); lfn_ok = 1; lfn_n = (int)idx; lfn_chk = e[0x0D]; }
            else if (!lfn_ok || e[0x0D] != lfn_chk) { lfn_ok = 0; continue; }
            uint8_t *o = lfn + (idx - 1) * 26;
            memcpy(o, e + 1, 10); memcpy(o + 10, e + 0x0E, 12); memcpy(o + 22, e + 0x1C, 4);
            continue;
        }
        if (attr & 0x08) { lfn_ok = 0; continue; }    /* volume label */
        if (e[0] == '.') { lfn_ok = 0; continue; }    /* . and .. */

        if (lfn_ok && lfn_sum(e) == lfn_chk) {
            size_t n = 0;
            while (n < (size_t)lfn_n * 13 && le16(lfn + 2 * n) != 0 && le16(lfn + 2 * n) != 0xFFFF) n++;
            utf16le_to_utf8(lfn, n, name);
        } else {
            uint8_t raw[13]; int k = 0;
            uint8_t base[8], ext[3];
            memcpy(base, e, 8); memcpy(ext, e + 8, 3);
            if (base[0] == 0x05) base[0] = 0xE5;
            int bl = 8, el = 3;
            while (bl && base[bl - 1] == ' ') bl--;
            while (el && ext[el - 1] == ' ') el--;
            uint8_t nt = e[0x0C];
            uint8_t tmp[16];
            for (int i = 0; i < bl; i++) { uint8_t c = base[i]; if ((nt & 0x08) && c >= 'A' && c <= 'Z') c += 32; tmp[k++] = c; }
            if (el) { tmp[k++] = '.'; for (int i = 0; i < el; i++) { uint8_t c = ext[i]; if ((nt & 0x10) && c >= 'A' && c <= 'Z') c += 32; tmp[k++] = c; } }
            memcpy(raw, tmp, (size_t)k);
            cp437_to_utf8(raw, (size_t)k, name);
        }
        lfn_ok = 0;
        int isdir = (attr & 0x10) != 0;
        uint32_t cl = le16(e + 0x1A);
        if (f->type == 32) cl |= (uint32_t)le16(e + 0x14) << 16;
        int64_t mt = dos_to_unix(le16(e + 0x18), le16(e + 0x16));
        uint32_t id = scan_add(s, name, node, N_USED | (isdir ? N_DIR : 0), mt);
        if (isdir && cl >= 2 && cl < f->ncl + 2 && !(seen[cl >> 3] & (1u << (cl & 7)))) {
            seen[cl >> 3] |= (uint8_t)(1u << (cl & 7));
            if (*sp == *scap) { *scap *= 2; *stk = xrealloc(*stk, *scap * sizeof **stk); }
            (*stk)[(*sp)++] = (dstk_t){ id, cl, 0, 0 };
        }
    }
}

static void parse_exfat_dir(const buf_t *d, uint32_t node, scan_t *s, fat_t *f,
                            dstk_t **stk, size_t *sp, size_t *scap, uint8_t *seen) {
    char name[256 * 3 + 4];
    uint8_t u16[255 * 2 + 2];
    size_t off = 0;
    while (off + 32 <= d->len) {
        const uint8_t *e = d->p + off;
        if (e[0] == 0x00) break;
        if (e[0] != 0x85) { off += 32; continue; }
        unsigned cnt = e[1];
        if (cnt < 2 || off + 32 * (size_t)(cnt + 1) > d->len) break;
        const uint8_t *st = e + 32;
        if (st[0] != 0xC0) { off += 32; continue; }
        {   /* SetChecksum over the whole entry set, skipping its own two bytes */
            uint16_t cs = 0;
            for (size_t i = 0; i < 32 * (size_t)(cnt + 1); i++) {
                if (i == 2 || i == 3) continue;
                cs = (uint16_t)(((cs << 15) | (cs >> 1)) + e[i]);
            }
            if (cs != le16(e + 2)) { off += 32 * (size_t)(cnt + 1); continue; }     /* stale or damaged set */
        }
        unsigned attrs = le16(e + 4);
        int64_t mt = dos_to_unix(le16(e + 0x0E), le16(e + 0x0C));
        unsigned nlen = st[3];
        int nofat = (st[1] & 2) != 0;
        uint32_t first = le32(st + 0x14);
        uint64_t dlen = le64(st + 0x18);
        size_t got = 0;
        for (unsigned i = 2; i <= cnt && got < nlen; i++) {
            const uint8_t *ne = e + 32 * i;
            if (ne[0] != 0xC1) break;
            size_t take = nlen - got < 15 ? nlen - got : 15;
            memcpy(u16 + got * 2, ne + 2, take * 2);
            got += take;
        }
        utf16le_to_utf8(u16, got, name);
        int isdir = (attrs & 0x10) != 0;
        uint32_t id = scan_add(s, name, node, N_USED | (isdir ? N_DIR : 0), mt);
        if (isdir && first >= 2 && first < f->ncl + 2 && !(seen[first >> 3] & (1u << (first & 7)))) {
            seen[first >> 3] |= (uint8_t)(1u << (first & 7));
            if (*sp == *scap) { *scap *= 2; *stk = xrealloc(*stk, *scap * sizeof **stk); }
            (*stk)[(*sp)++] = (dstk_t){ id, first, dlen, nofat };
        }
        off += 32 * (size_t)(cnt + 1);
    }
}

int fat_scan(blk_t *b, scan_t *s) {
    uint8_t bs[512];
    if (blk_read(b, 0, bs, sizeof bs)) return -1;
    if (bs[510] != 0x55 || bs[511] != 0xAA) return 1;

    fat_t f; memset(&f, 0, sizeof f); f.b = b;
    if (!memcmp(bs + 3, "EXFAT   ", 8)) {
        unsigned bsh = bs[0x6C], ssh = bs[0x6D];
        if (bsh < 9 || bsh > 12 || bsh + ssh > 25) return -1;
        uint64_t bps = 1ull << bsh;
        f.csz = bps << ssh;
        f.fat_off = le32(bs + 0x50) * bps;
        f.data_off = le32(bs + 0x58) * bps;
        f.ncl = le32(bs + 0x5C);
        f.root_cl = le32(bs + 0x60);
        f.type = 64;
    } else {
        if (bs[0] != 0xEB && bs[0] != 0xE9) return 1;
        uint32_t bps = le16(bs + 0x0B), spc = bs[0x0D], res = le16(bs + 0x0E), nf = bs[0x10];
        uint32_t rent = le16(bs + 0x11);
        uint32_t tot = le16(bs + 0x13) ? le16(bs + 0x13) : le32(bs + 0x20);
        uint32_t fsz = le16(bs + 0x16) ? le16(bs + 0x16) : le32(bs + 0x24);
        if (bps < 512 || bps > 4096 || (bps & (bps - 1)) || !spc || (spc & (spc - 1)) || spc > 128 ||
            !res || nf < 1 || nf > 2 || !fsz || !tot) return 1;
        uint32_t rsec = (rent * 32 + bps - 1) / bps;
        uint64_t dstart = (uint64_t)res + (uint64_t)nf * fsz + rsec;
        if (dstart >= tot) return 1;
        f.ncl = (uint32_t)((tot - dstart) / spc);
        f.type = le16(bs + 0x16) == 0 ? 32 : (f.ncl < 4085 ? 12 : 16);
        if (f.type == 32 && rent != 0) return 1;
        if (f.type == 16 && rent == 0) return 1;
        f.csz = (uint64_t)bps * spc;
        f.fat_off = (uint64_t)res * bps;
        f.root_off = ((uint64_t)res + (uint64_t)nf * fsz) * bps;
        f.root_size = rsec * bps;
        f.data_off = dstart * bps;
        f.root_cl = f.type == 32 ? le32(bs + 0x2C) : 0;
        if (f.type == 32 && (f.root_cl < 2 || f.root_cl >= f.ncl + 2)) return 1;
    }
    VLOG("  %s: cluster %llu B, %u clusters\n", f.type == 64 ? "exFAT" : f.type == 32 ? "FAT32" : f.type == 16 ? "FAT16" : "FAT12",
         (unsigned long long)f.csz, f.ncl);
    blk_set_chunk(b, 32 * 1024);

    uint8_t *seen = xcalloc(f.ncl / 8 + 8, 1);
    uint32_t root = scan_add(s, "", 0, N_USED | N_DIR, 0);
    s->root = root;
    size_t scap = 256, sp = 0;
    dstk_t *stk = xmalloc(scap * sizeof *stk);
    stk[sp++] = (dstk_t){ root, f.root_cl, 0, 0 };
    if (f.root_cl >= 2) seen[f.root_cl >> 3] |= (uint8_t)(1u << (f.root_cl & 7));
    buf_t d = {0};
    while (sp) {
        dstk_t cur = stk[--sp];
        if (read_dir(&f, cur.cl, cur.contig, cur.len, &d)) continue;
        if (f.type == 64) parse_exfat_dir(&d, cur.node, s, &f, &stk, &sp, &scap, seen);
        else parse_fat_dir(&d, cur.node, s, &f, &stk, &sp, &scap, seen);
    }
    free(d.p); free(stk); free(seen);
    return 0;
}
