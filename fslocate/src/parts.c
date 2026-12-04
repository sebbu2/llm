/* Partition tables: MBR (with extended/logical partitions), GPT (512 or 4096-byte sectors, also behind
 * a protective MBR) and Apple Partition Map. Only byte ranges are reported; the caller probes each one. */
#include "fsl.h"

static void padd(part_t **o, size_t *n, size_t *cap, uint64_t start, uint64_t size, const char *name) {
    if (!size) return;
    if (*n == *cap) { *cap = *cap ? *cap * 2 : 8; *o = xrealloc(*o, *cap * sizeof **o); }
    part_t *p = &(*o)[(*n)++];
    p->start = start; p->size = size;
    snprintf(p->name, sizeof p->name, "%s", name);
    for (char *c = p->name; *c; c++) if (*c == '/' || *c == '\\') *c = '_';
}

static int gpt_parts(blk_t *b, uint32_t ss, part_t **o, size_t *n, size_t *cap) {
    uint8_t h[512];
    if (blk_read(b, ss, h, sizeof h) || memcmp(h, "EFI PART", 8)) return 0;
    uint64_t lba = le64(h + 72);
    uint32_t cnt = le32(h + 80), esz = le32(h + 84);
    if (esz < 128 || esz > 4096 || cnt > 4096) return 0;
    uint8_t *tab = xmalloc((size_t)cnt * esz);
    if (blk_read(b, lba * ss, tab, (size_t)cnt * esz)) { free(tab); return 0; }
    for (uint32_t i = 0; i < cnt; i++) {
        const uint8_t *e = tab + (size_t)i * esz;
        int empty = 1;
        for (int k = 0; k < 16; k++) if (e[k]) empty = 0;
        uint64_t first = le64(e + 32), last = le64(e + 40);
        if (empty || last < first) continue;
        char name[80], u8[72 * 3 + 1];
        size_t L = 0; while (L < 36 && le16(e + 56 + 2 * L)) L++;
        utf16le_to_utf8(e + 56, L, u8);
        if (L) snprintf(name, sizeof name, "%.79s", u8); else snprintf(name, sizeof name, "p%u", i + 1);
        padd(o, n, cap, first * ss, (last - first + 1) * ss, name);
    }
    free(tab);
    return 1;
}

int parts_enum(blk_t *b, part_t **out, size_t *nout) {
    part_t *o = NULL; size_t n = 0, cap = 0;
    uint8_t s0[512];
    *out = NULL; *nout = 0;
    if (blk_read(b, 0, s0, sizeof s0)) return -1;
    int found = 0;
    if (s0[510] == 0x55 && s0[511] == 0xAA) {
        int gpt = 0, nreal = 0;
        for (int i = 0; i < 4; i++) {
            const uint8_t *e = s0 + 446 + 16 * i;
            unsigned type = e[4]; uint32_t sz = le32(e + 12);
            if (e[0] != 0 && e[0] != 0x80) { nreal = -1; break; }       /* not a partition table: probably a boot sector */
            if (type == 0xEE) { gpt = 1; continue; }
            if (type && sz) nreal++;
        }
        if (nreal >= 0 && (gpt || nreal)) {
            if (gpt) { found |= gpt_parts(b, 512, &o, &n, &cap) || gpt_parts(b, 4096, &o, &n, &cap); }
            for (int i = 0; i < 4; i++) {
                const uint8_t *e = s0 + 446 + 16 * i;
                unsigned type = e[4]; uint64_t st = le32(e + 8), sz = le32(e + 12);
                char nm[32];
                if (!type || !sz || type == 0xEE) continue;
                if (type == 0x05 || type == 0x0F || type == 0x85) {      /* extended: chain of EBRs, relative addressing */
                    uint64_t ebr = st; int idx = 5;
                    for (int g = 0; g < 128; g++) {
                        uint8_t eb[512];
                        if (blk_read(b, ebr * 512, eb, sizeof eb) || eb[510] != 0x55 || eb[511] != 0xAA) break;
                        uint64_t ls = le32(eb + 446 + 8), lsz = le32(eb + 446 + 12);
                        if (eb[446 + 4] && lsz) { snprintf(nm, sizeof nm, "p%d", idx++); padd(&o, &n, &cap, (ebr + ls) * 512, lsz * 512, nm); }
                        uint64_t nx = le32(eb + 462 + 8);
                        if (!eb[462 + 4] || !nx) break;
                        ebr = st + nx;
                    }
                    found = 1;
                    continue;
                }
                snprintf(nm, sizeof nm, "p%d", i + 1);
                if (!gpt) padd(&o, &n, &cap, st * 512, sz * 512, nm);
                found = 1;
            }
        }
    }
    if (!found && (gpt_parts(b, 512, &o, &n, &cap) || gpt_parts(b, 4096, &o, &n, &cap))) found = 1;
    if (!found && s0[0] == 'E' && s0[1] == 'R') {                       /* Apple Partition Map */
        unsigned bsz = (s0[2] << 8) | s0[3];
        if (bsz >= 512 && bsz <= 4096) {
            uint8_t pm[512];
            unsigned cnt = 1;
            for (unsigned i = 1; i <= cnt && i < 256; i++) {
                if (blk_read(b, (uint64_t)i * bsz, pm, sizeof pm) || pm[0] != 'P' || pm[1] != 'M') break;
                cnt = (pm[4] << 24) | (pm[5] << 16) | (pm[6] << 8) | pm[7];
                uint64_t st = ((uint64_t)pm[8] << 24) | (pm[9] << 16) | (pm[10] << 8) | pm[11];
                uint64_t sz = ((uint64_t)pm[12] << 24) | (pm[13] << 16) | (pm[14] << 8) | pm[15];
                char nm[40], ty[33];
                memcpy(ty, pm + 48, 32); ty[32] = 0;
                if (!strncmp(ty, "Apple_partition_map", 19) || !strncmp(ty, "Apple_Free", 10) || !strncmp(ty, "Apple_Driver", 12)) continue;
                snprintf(nm, sizeof nm, "%.31s", (char *)pm + 16);
                if (!nm[0]) snprintf(nm, sizeof nm, "p%u", i);
                padd(&o, &n, &cap, st * bsz, sz * bsz, nm);
                found = 1;
            }
        }
    }
    *out = o; *nout = n;
    return found ? 0 : 1;
}
