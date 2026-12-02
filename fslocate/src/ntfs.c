/* NTFS: read $MFT straight from the volume and rebuild the tree from the
 * $FILE_NAME attributes (name + parent record number). Nothing is written. */
#include "fsl.h"

typedef struct { uint64_t vcn, len; int64_t lcn; } run_t;   /* lcn < 0: sparse */

static int64_t ft2unix(uint64_t ft) {
    if (!ft) return 0;
    int64_t s = (int64_t)(ft / 10000000ull) - 11644473600ll;
    return s > 0 ? s : 0;
}

static int fixup(uint8_t *rec, size_t recsz) {
    if (memcmp(rec, "FILE", 4)) return -1;
    uint16_t uo = le16(rec + 4), uc = le16(rec + 6);
    if (uc < 2 || (size_t)uo + (size_t)uc * 2 > recsz || (size_t)(uc - 1) * 512 > recsz) return -1;
    uint16_t usn = le16(rec + uo);
    for (size_t i = 1; i < uc; i++) {
        size_t pos = i * 512 - 2;
        if (le16(rec + pos) != usn) return -1;
        rec[pos] = rec[uo + 2 * i];
        rec[pos + 1] = rec[uo + 2 * i + 1];
    }
    return 0;
}

static int parse_runs(const uint8_t *p, const uint8_t *end, run_t **out, size_t *nr) {
    uint64_t vcn = 0; int64_t lcn = 0;
    size_t cap = 0, n = 0; run_t *r = NULL;
    while (p < end && *p) {
        unsigned ls = *p & 15, os = *p >> 4;
        p++;
        if (ls == 0 || ls > 8 || os > 8 || p + ls + os > end) break;
        uint64_t len = 0;
        for (unsigned i = 0; i < ls; i++) len |= (uint64_t)p[i] << (8 * i);
        p += ls;
        int sparse = (os == 0);
        if (!sparse) {
            uint64_t u = 0;
            for (unsigned i = 0; i < os; i++) u |= (uint64_t)p[i] << (8 * i);
            if (os < 8 && (p[os - 1] & 0x80)) u |= ~0ull << (8 * os);
            lcn += (int64_t)u;
            p += os;
        }
        if (n == cap) { cap = cap ? cap * 2 : 16; r = xrealloc(r, cap * sizeof *r); }
        r[n].vcn = vcn; r[n].len = len; r[n].lcn = sparse ? -1 : lcn;
        n++; vcn += len;
    }
    *out = r; *nr = n;
    return n ? 0 : -1;
}

static int stream_read(blk_t *b, const run_t *r, size_t nr, uint64_t csz, uint64_t off,
                       uint8_t *dst, size_t len, size_t *hint) {
    while (len) {
        uint64_t vc = off / csz;
        size_t i = *hint;
        if (i >= nr || vc < r[i].vcn) i = 0;
        while (i < nr && vc >= r[i].vcn + r[i].len) i++;
        if (i >= nr) return -1;
        *hint = i;
        uint64_t in_run = off - r[i].vcn * csz;
        uint64_t avail = r[i].len * csz - in_run;
        size_t take = len < avail ? len : (size_t)avail;
        if (r[i].lcn < 0) memset(dst, 0, take);
        else if (blk_read(b, (uint64_t)r[i].lcn * csz + in_run, dst, take)) return -1;
        off += take; dst += take; len -= take;
    }
    return 0;
}

typedef struct { char name[768]; uint32_t parent; uint8_t ns; int64_t mt; } fname_t;

static void parse_record(scan_t *s, const uint8_t *rec, size_t recsz, uint32_t recno) {
    uint16_t flags = le16(rec + 0x16);
    if (!(flags & 1)) return;                         /* not in use */
    if (le64(rec + 0x20) & 0xFFFFFFFFFFFFull) return; /* extension record */
    if (recno < 16 && recno != 5) return;             /* NTFS metafiles ($MFT, $Bitmap ...) */
    size_t used = le32(rec + 0x18);
    if (used > recsz) used = recsz;
    size_t off = le16(rec + 0x14);

    fname_t names[8];
    int nn = 0;
    int64_t si_mtime = -1;
    while (off + 24 <= used) {
        uint32_t type = le32(rec + off);
        if (type == 0xFFFFFFFFu) break;
        uint32_t len = le32(rec + off + 4);
        if (len < 24 || off + len > used) break;
        if (!rec[off + 8]) {                          /* resident */
            uint32_t vlen = le32(rec + off + 0x10);
            uint32_t voff = le16(rec + off + 0x14);
            if ((uint64_t)voff + vlen <= len) {
                const uint8_t *v = rec + off + voff;
                if (type == 0x10 && vlen >= 0x10) si_mtime = ft2unix(le64(v + 8));
                else if (type == 0x30 && vlen >= 0x42 && nn < 8) {
                    unsigned nlen = v[0x40];
                    if (0x42 + nlen * 2 <= vlen && nlen > 0) {
                        fname_t *f = &names[nn++];
                        f->parent = (uint32_t)(le64(v) & 0xFFFFFFFFFFFFull);
                        f->ns = v[0x41];
                        f->mt = ft2unix(le64(v + 0x10));
                        utf16le_to_utf8(v + 0x42, nlen, f->name);
                    }
                }
            }
        }
        off += len;
    }
    if (!nn) return;

    int prim = -1;
    for (int i = 0; i < nn; i++) if (names[i].ns != 2) { prim = i; break; }
    if (prim < 0) prim = 0;                           /* DOS-only name: better than nothing */

    uint32_t fl = N_USED | ((flags & 2) ? N_DIR : 0);
    if (recno >= s->cnt) return;
    node_t *nd = &s->n[recno];
    nd->name = xstrdup(names[prim].name);
    nd->parent = names[prim].parent;
    nd->flags = fl;
    nd->mtime = si_mtime >= 0 ? si_mtime : names[prim].mt;
    int64_t mt = nd->mtime;

    /* hard links: further non-DOS names in another place become extra file nodes */
    for (int i = 0; i < nn; i++) {
        if (i == prim || names[i].ns == 2) continue;
        int dup = 0;
        for (int j = 0; j < i && !dup; j++)
            if (j == prim || names[j].ns != 2)
                dup = names[j].parent == names[i].parent && !strcmp(names[j].name, names[i].name);
        if (dup || (names[i].parent == names[prim].parent && !strcmp(names[i].name, names[prim].name))) continue;
        scan_add(s, names[i].name, names[i].parent, N_USED, mt);
    }
}

int ntfs_scan(blk_t *b, scan_t *s) {
    uint8_t bs[512];
    if (blk_read(b, 0, bs, sizeof bs)) return -1;
    if (memcmp(bs + 3, "NTFS    ", 8)) return 1;

    uint64_t bps = le16(bs + 0x0B);
    uint64_t spc = bs[0x0D];
    if (spc > 0x80) spc = 1ull << (256 - spc);
    if (!bps || !spc) return -1;
    uint64_t csz = bps * spc;
    int8_t cpr = (int8_t)bs[0x40];
    uint64_t recsz = cpr > 0 ? (uint64_t)cpr * csz : (1ull << (-cpr));
    if (recsz < 512 || recsz > 65536) return -1;
    uint64_t mft_off = le64(bs + 0x30) * csz;

    blk_set_chunk(b, 1u << 20);
    uint8_t *rec = xmalloc(recsz);
    if (blk_read(b, mft_off, rec, recsz) || fixup(rec, recsz)) {
        fsl_warn("NTFS: cannot read $MFT record 0");
        free(rec); return -1;
    }

    /* find the unnamed non-resident $DATA of $MFT: where every record lives */
    run_t *runs = NULL; size_t nruns = 0; uint64_t dsize = 0;
    size_t off = le16(rec + 0x14), used = le32(rec + 0x18);
    if (used > recsz) used = recsz;
    while (off + 24 <= used) {
        uint32_t type = le32(rec + off), len = le32(rec + off + 4);
        if (type == 0xFFFFFFFFu || len < 24 || off + len > used) break;
        if (type == 0x80 && rec[off + 8] && rec[off + 9] == 0) {
            uint32_t ro = le16(rec + off + 0x20);
            dsize = le64(rec + off + 0x30);
            if (ro < len && parse_runs(rec + off + ro, rec + off + len, &runs, &nruns) == 0) break;
        }
        off += len;
    }
    free(rec);
    if (!runs || !dsize) { fsl_warn("NTFS: $MFT data runs not found"); free(runs); return -1; }

    uint64_t nrec = dsize / recsz;
    VLOG("  NTFS: cluster %llu B, record %llu B, %llu MFT records, %zu runs\n",
         (unsigned long long)csz, (unsigned long long)recsz, (unsigned long long)nrec, nruns);
    scan_reserve(s, (size_t)nrec);
    s->root = 5;

    const size_t BATCH = 4096;
    uint8_t *buf = xmalloc(BATCH * recsz);
    size_t hint = 0;
    int warned = 0;
    for (uint64_t r = 0; r < nrec; r += BATCH) {
        size_t cnt = (nrec - r) < BATCH ? (size_t)(nrec - r) : BATCH;
        if (stream_read(b, runs, nruns, csz, r * recsz, buf, cnt * recsz, &hint)) {
            if (!warned++) fsl_warn("NTFS: unreadable part of the MFT (records %llu..), skipped", (unsigned long long)r);
            continue;
        }
        for (size_t i = 0; i < cnt; i++) {
            uint8_t *p = buf + i * recsz;
            if (fixup(p, recsz) == 0) parse_record(s, p, recsz, (uint32_t)(r + i));
        }
    }
    free(buf); free(runs);
    return 0;
}
