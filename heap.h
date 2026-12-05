#ifndef DCYC_HEAP_H
#define DCYC_HEAP_H
#include "types.h"
/* The kernel heap (M28): one region of memory above 1 MB (kmain carves it out of the high memory) handed out in 16-byte aligned blocks.
 * First fit over a list of blocks kept in address order; a freed block is joined with its free neighbours. Every block has a small header with
 * a check word, so a double free, a free of something that is not a block, or a block whose header was overwritten is found (heap_check, and
 * kfree refuses it) instead of silently breaking the list. Nothing here touches memory outside [base, base+size). */
void  heap_init(void *base, u32 size);          /* a fresh, empty heap (size 0: no heap, every kmalloc fails) */
void *kmalloc(u32 n);                           /* 0 if there is no room (n == 0 also gives 0) */
void *kcalloc(u32 n);                           /* the same, zeroed */
int   kfree(void *p);                           /* 1 = freed; 0 = refused (0, not a block, already free, header damaged); kfree(0) is 0 and harmless */
u32   heap_total(void);                         /* bytes in the region */
u32   heap_free(void);                          /* bytes in free blocks (headers excluded) */
u32   heap_largest(void);                       /* the largest block kmalloc could give now */
u32   heap_blocks(void);                        /* blocks in use */
int   heap_check(void);                         /* 1 = the whole list is consistent (sizes add up, check words fine, no two free blocks side by side) */
#endif
