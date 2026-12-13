#ifndef OPTICAL_H
#define OPTICAL_H
#include "fsl.h"

typedef struct { char *path; uint8_t isdir; int64_t mtime; uint64_t id; int sess; } ent_t;
typedef struct { ent_t *a; size_t n, cap; } ents_t;
void ents_add(ents_t *e, const char *path, int isdir, int64_t mtime, uint64_t id, int sess);

typedef struct {
    int has_iso, has_joliet, has_rr, has_udf, has_xa;
    unsigned udf_rev;                   /* 0x0102, 0x0150, 0x0200 ... */
    char label[40], fsname[24];
    uint32_t start;                     /* first sector of the session */
} sessinfo_t;

int64_t opt_timegm(int y, int mo, int d, int h, int mi, int s);
/* UDF reader (udf.c): returns 0 when a UDF filesystem with a readable root was found in the session */
int udf_session(blk_t *v, uint32_t sess_start, uint64_t nsectors, ents_t *out, int sess, sessinfo_t *info);
#endif
