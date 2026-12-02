#include "fsl.h"

uint32_t scan_add_n(scan_t *s, const char *name, size_t len, uint32_t parent, uint32_t flags, int64_t mtime) {
    if (s->cnt == s->cap) {
        s->cap = s->cap ? s->cap * 2 : 4096;
        s->n = xrealloc(s->n, s->cap * sizeof *s->n);
    }
    node_t *n = &s->n[s->cnt];
    n->name = xmalloc(len + 1);
    memcpy(n->name, name, len);
    n->name[len] = 0;
    for (size_t i = 0; i < len; i++) if (n->name[i] == '/') n->name[i] = '?';
    n->parent = parent;
    n->flags = flags;
    n->mtime = mtime;
    return (uint32_t)s->cnt++;
}

uint32_t scan_add(scan_t *s, const char *name, uint32_t parent, uint32_t flags, int64_t mtime) {
    return scan_add_n(s, name, strlen(name), parent, flags, mtime);
}

void scan_reserve(scan_t *s, size_t count) {
    if (count > 0xFFFFFFF0u) die("filesystem too large (%zu records)", count);
    if (count > s->cap) {
        s->n = xrealloc(s->n, count * sizeof *s->n);
        s->cap = count;
    }
    memset(s->n, 0, count * sizeof *s->n);
    s->cnt = count;
}

void scan_clear(scan_t *s) {
    for (size_t i = 0; i < s->cnt; i++) free(s->n[i].name);
    free(s->n);
    memset(s, 0, sizeof *s);
}

static node_t *g_nodes;
static int cmp_idx(const void *a, const void *b) {
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    int c = strcmp(g_nodes[x].name, g_nodes[y].name);
    if (c) return c;
    return x < y ? -1 : x > y;
}

typedef struct { uint32_t node; uint32_t pos; size_t rec; } frame_t;

static int valid_child(const scan_t *s, size_t i) {
    const node_t *n = &s->n[i];
    if (!(n->flags & N_USED) || i == s->root || !n->name || !n->name[0]) return 0;
    if (n->parent >= s->cnt) return 0;
    return (s->n[n->parent].flags & (N_USED | N_DIR)) == (N_USED | N_DIR);
}

static int dup_prev(const scan_t *s, const uint32_t *ord, size_t pos, size_t begin) {
    if (pos <= begin) return 0;
    const node_t *a = &s->n[ord[pos - 1]], *b = &s->n[ord[pos]];
    return !strcmp(a->name, b->name) && ((a->flags ^ b->flags) & N_DIR) == 0;
}

/* Turn the node forest into mlocate-style directory records, depth first
 * from the root. Nodes unreachable from the root (orphans) are dropped. */
void scan_emit(scan_t *s, const char *mount, db_t *out) {
    size_t N = s->cnt;
    if (s->root >= N || !(s->n[s->root].flags & N_DIR)) { fsl_warn("no root directory found"); return; }

    uint32_t *start = xcalloc(N + 1, sizeof *start);
    size_t total = 0;
    for (size_t i = 0; i < N; i++)
        if (valid_child(s, i)) { start[s->n[i].parent + 1]++; total++; }
    for (size_t p = 0; p < N; p++) start[p + 1] += start[p];
    uint32_t *ord = xmalloc((total ? total : 1) * sizeof *ord);
    for (size_t i = 0; i < N; i++)
        if (valid_child(s, i)) ord[start[s->n[i].parent]++] = (uint32_t)i;
    /* now segment of p is [p ? start[p-1] : 0, start[p]) */
    g_nodes = s->n;
    for (size_t p = 0; p < N; p++) {
        size_t b = p ? start[p - 1] : 0, e = start[p];
        if (e - b > 1) qsort(ord + b, e - b, sizeof *ord, cmp_idx);
    }
#define SEG_B(p) ((p) ? start[(p) - 1] : 0)
#define SEG_E(p) (start[(p)])

    frame_t *st = NULL; size_t sp = 0, scap = 0;
    size_t base_cnt = out->cnt;

    #define MAKE_REC(NODE, PATH, RECVAR) do {                                         \
        buf_t eb = {0};                                                               \
        size_t b_ = SEG_B(NODE), e_ = SEG_E(NODE);                                    \
        for (size_t k_ = b_; k_ < e_; k_++) {                                         \
            if (dup_prev(s, ord, k_, b_)) continue;                                   \
            const node_t *c_ = &s->n[ord[k_]];                                        \
            buf_putc(&eb, (c_->flags & N_DIR) ? 1 : 0);                               \
            buf_put(&eb, c_->name, strlen(c_->name) + 1);                             \
        }                                                                             \
        dirrec_t *r_ = db_add(out);                                                   \
        r_->path = (PATH);                                                            \
        r_->sec = s->n[NODE].mtime > 0 ? (uint64_t)s->n[NODE].mtime : 0;             \
        r_->ents = eb.p; r_->len = eb.len; r_->fresh = 1;                             \
        (RECVAR) = out->cnt - 1;                                                      \
    } while (0)

    size_t r0;
    MAKE_REC(s->root, path_norm(mount), r0);
    st = xmalloc(64 * sizeof *st); scap = 64;
    st[sp++] = (frame_t){ s->root, (uint32_t)SEG_B(s->root), r0 };
    while (sp) {
        frame_t *f = &st[sp - 1];
        size_t e = SEG_E(f->node), b = SEG_B(f->node);
        int pushed = 0;
        while (f->pos < e) {
            uint32_t pos = f->pos++;
            uint32_t c = ord[pos];
            if (!(s->n[c].flags & N_DIR) || dup_prev(s, ord, pos, b)) continue;
            char *cp = path_join(out->d[f->rec].path, s->n[c].name);
            size_t r;
            MAKE_REC(c, cp, r);
            if (sp == scap) { scap *= 2; st = xrealloc(st, scap * sizeof *st); }
            st[sp++] = (frame_t){ c, (uint32_t)SEG_B(c), r };
            pushed = 1;
            break;
        }
        if (!pushed) sp--;
    }
    VLOG("  %zu directories emitted for %s\n", out->cnt - base_cnt, mount);
    free(st); free(ord); free(start);
}
