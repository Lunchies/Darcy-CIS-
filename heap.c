#include "heap.h"

/* block = header (16 bytes) + payload; payload sizes are multiples of 16. The blocks tile the region exactly, so the next block of b is b + 16 + b->size. */
struct blk { u32 size; u32 magic; u32 state; u32 pad; };
#define HDR   16u
#define M_USED 0x55534544u          /* "USED" */
#define M_FREE 0x46524545u          /* "FREE" */
#define MINPAY 16u

static u8 *base_p;
static u32 total;                   /* the region, in bytes, a multiple of 16 */

static u32 round16(u32 n) { return (n + 15u) & ~15u; }
static struct blk *next_of(struct blk *b) { u8 *n = (u8 *)b + HDR + b->size; return n >= base_p + total ? 0 : (struct blk *)n; }
static int sane(const struct blk *b)           /* a header that still says what it should and stays inside the region */
{
    if (!b || (u8 *)b < base_p || (u8 *)b + HDR > base_p + total) return 0;
    if (b->magic != (b->state == M_USED ? M_USED : M_FREE) || (b->state != M_USED && b->state != M_FREE)) return 0;
    if (b->size % 16u || (u8 *)b + HDR + b->size > base_p + total) return 0;
    return 1;
}

void heap_init(void *base, u32 size)
{
    u32 lost = (u32)((0u - (unsigned long)base) & 15u);               /* align the start (pointer arithmetic: this also runs on a 64-bit host) */
    base_p = (u8 *)base + lost;
    total = size > lost ? (size - lost) & ~15u : 0;
    if (total < HDR + MINPAY) { total = 0; return; }
    struct blk *b = (struct blk *)base_p;
    b->size = total - HDR; b->magic = M_FREE; b->state = M_FREE; b->pad = 0;
}

void *kmalloc(u32 n)
{
    if (!total || n == 0 || n > total) return 0;
    n = round16(n);
    for (struct blk *b = (struct blk *)base_p; b; b = next_of(b)) {
        if (!sane(b)) return 0;                                       /* the list is damaged: hand out nothing */
        if (b->state != M_FREE || b->size < n) continue;
        if (b->size >= n + HDR + MINPAY) {                            /* split: the rest stays free */
            struct blk *r = (struct blk *)((u8 *)b + HDR + n);
            r->size = b->size - n - HDR; r->magic = M_FREE; r->state = M_FREE; r->pad = 0;
            b->size = n;
        }
        b->state = M_USED; b->magic = M_USED;
        return (u8 *)b + HDR;
    }
    return 0;
}

void *kcalloc(u32 n)
{
    u8 *p = kmalloc(n);
    if (p) { u32 m = round16(n); for (u32 i = 0; i < m; i++) p[i] = 0; }
    return p;
}

int kfree(void *p)
{
    if (!p || !total) return 0;
    u8 *q = p;
    if (q < base_p + HDR || q >= base_p + total || ((u32)(unsigned long)q & 15u)) return 0;
    struct blk *b = (struct blk *)(q - HDR), *prev = 0;
    /* walk from the start: only a pointer that is exactly a block start counts (and the walk finds the neighbour to join with) */
    struct blk *w = (struct blk *)base_p;
    while (w && w != b) { if (!sane(w)) return 0; prev = w; w = next_of(w); }
    if (!w || !sane(b) || b->state != M_USED) return 0;               /* not a block / a double free / a damaged header */
    b->state = M_FREE; b->magic = M_FREE;
    struct blk *nx = next_of(b);
    if (nx && sane(nx) && nx->state == M_FREE) { b->size += HDR + nx->size; nx->magic = 0; }
    if (prev && sane(prev) && prev->state == M_FREE) { prev->size += HDR + b->size; b->magic = 0; }
    return 1;
}

u32 heap_total(void) { return total; }
u32 heap_free(void)
{
    u32 f = 0;
    if (total) for (struct blk *b = (struct blk *)base_p; b && sane(b); b = next_of(b)) if (b->state == M_FREE) f += b->size;
    return f;
}
u32 heap_largest(void)
{
    u32 m = 0;
    if (total) for (struct blk *b = (struct blk *)base_p; b && sane(b); b = next_of(b)) if (b->state == M_FREE && b->size > m) m = b->size;
    return m;
}
u32 heap_blocks(void)
{
    u32 n = 0;
    if (total) for (struct blk *b = (struct blk *)base_p; b && sane(b); b = next_of(b)) if (b->state == M_USED) n++;
    return n;
}
int heap_check(void)
{
    if (!total) return 1;
    u32 sum = 0; int prev_free = 0;
    for (struct blk *b = (struct blk *)base_p; b; b = next_of(b)) {
        if (!sane(b)) return 0;
        if (b->state == M_FREE && prev_free) return 0;                /* two free blocks side by side: they should have been joined */
        prev_free = b->state == M_FREE;
        sum += HDR + b->size;
    }
    return sum == total;
}
