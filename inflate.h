#ifndef DCYC_INFLATE_H
#define DCYC_INFLATE_H
#include "types.h"
/* zlib / deflate decoder (RFC 1950/1951), streaming: input comes in windows, output goes out in pieces of up to 8 KB through a callback, so
 * only a 32 KB history window is needed, whatever the size of the result. Bad data never reads or writes outside the buffers it was given. */
#define INFLATE_WINDOW 32768u
enum { INF_OK = 0, INF_DATA = 1, INF_TRUNC = 2, INF_STOP = 3 };
struct inflate_io {
    const u8 *p, *e;                                              /* the input window; may be empty at the start */
    int (*refill)(struct inflate_io *io);                          /* set p/e to the next input; 0 = there is no more */
    int (*out)(struct inflate_io *io, const u8 *data, u32 n);      /* take the output; nonzero stops with INF_STOP */
    u8 *win;                                                       /* INFLATE_WINDOW bytes of memory for the history */
    void *user;
};
int inflate_zlib(struct inflate_io *io);                           /* a zlib stream (2-byte header, deflate data, adler ignored); INF_* */
#endif
