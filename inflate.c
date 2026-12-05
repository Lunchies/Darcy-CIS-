#include "inflate.h"

struct st {
    struct inflate_io *io;
    u32 bitbuf; int bitcnt;
    u32 pos, flushed;
    int err;
};
struct huff { u16 count[16]; u16 symbol[288]; };

static u32 getbits(struct st *s, int n)
{
    while (s->bitcnt < n) {
        if (s->io->p >= s->io->e) {
            if (!s->io->refill || !s->io->refill(s->io) || s->io->p >= s->io->e) { if (!s->err) s->err = INF_TRUNC; return 0; }
        }
        s->bitbuf |= (u32)*s->io->p++ << s->bitcnt;
        s->bitcnt += 8;
    }
    u32 v = s->bitbuf & ((1u << n) - 1);
    s->bitbuf >>= n; s->bitcnt -= n;
    return v;
}

static void flush(struct st *s)
{
    u32 n = s->pos - s->flushed;
    if (!n) return;
    if (!s->err && s->io->out(s->io, s->io->win + (s->flushed & (INFLATE_WINDOW - 1)), n)) s->err = INF_STOP;
    s->flushed = s->pos;
}
static void put(struct st *s, u8 b)
{
    s->io->win[s->pos & (INFLATE_WINDOW - 1)] = b;
    s->pos++;
    if ((s->pos & 8191u) == 0) flush(s);
}

/* canonical Huffman code from code lengths; 0 = fine (complete or not), nonzero = over-subscribed */
static int build(struct huff *h, const u16 *len, int n)
{
    u16 offs[16];
    for (int i = 0; i < 16; i++) h->count[i] = 0;
    for (int i = 0; i < n; i++) h->count[len[i]]++;
    int left = 1;
    for (int l = 1; l < 16; l++) { left <<= 1; left -= h->count[l]; if (left < 0) return 1; }
    offs[1] = 0;
    for (int l = 1; l < 15; l++) offs[l + 1] = (u16)(offs[l] + h->count[l]);
    for (int i = 0; i < n; i++) if (len[i]) h->symbol[offs[len[i]]++] = (u16)i;
    return 0;
}

static int decode(struct st *s, const struct huff *h)
{
    int code = 0, first = 0, index = 0;
    for (int l = 1; l < 16; l++) {
        code |= (int)getbits(s, 1);
        if (s->err) return -1;
        int count = h->count[l];
        if (code - count < first) return h->symbol[index + (code - first)];
        index += count; first += count; first <<= 1; code <<= 1;
    }
    s->err = INF_DATA;
    return -1;
}

static const u16 lbase[29] = { 3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258 };
static const u16 lext[29]  = { 0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0 };
static const u16 dbase[30] = { 1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577 };
static const u16 dext[30]  = { 0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13 };

static void codes(struct st *s, const struct huff *lc, const struct huff *dc)
{
    for (;;) {
        int sym = decode(s, lc);
        if (s->err) return;
        if (sym < 256) put(s, (u8)sym);
        else if (sym == 256) return;
        else {
            sym -= 257;
            if (sym >= 29) { s->err = INF_DATA; return; }
            u32 len = lbase[sym] + getbits(s, lext[sym]);
            int ds = decode(s, dc);
            if (s->err) return;
            if (ds >= 30) { s->err = INF_DATA; return; }
            u32 dist = dbase[ds] + getbits(s, dext[ds]);
            if (s->err) return;
            if (dist > s->pos || dist > INFLATE_WINDOW) { s->err = INF_DATA; return; }
            while (len--) { put(s, s->io->win[(s->pos - dist) & (INFLATE_WINDOW - 1)]); if (s->err) return; }
        }
        if (s->err) return;
    }
}

static void stored(struct st *s)
{
    s->bitbuf = 0; s->bitcnt = 0;                                  /* to the byte boundary */
    u32 len = getbits(s, 16), nlen = getbits(s, 16);
    if (s->err) return;
    if ((len ^ 0xFFFFu) != nlen) { s->err = INF_DATA; return; }
    while (len--) { u32 b = getbits(s, 8); if (s->err) return; put(s, (u8)b); if (s->err) return; }
}

static void fixed(struct st *s)
{
    struct huff lc, dc; u16 len[288];
    int i = 0;
    for (; i < 144; i++) len[i] = 8;
    for (; i < 256; i++) len[i] = 9;
    for (; i < 280; i++) len[i] = 7;
    for (; i < 288; i++) len[i] = 8;
    build(&lc, len, 288);
    for (i = 0; i < 30; i++) len[i] = 5;
    build(&dc, len, 30);
    codes(s, &lc, &dc);
}

static void dynamic(struct st *s)
{
    static const u8 order[19] = { 16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15 };
    u16 len[320];
    int nlen = (int)getbits(s, 5) + 257, ndist = (int)getbits(s, 5) + 1, ncode = (int)getbits(s, 4) + 4;
    if (s->err) return;
    if (nlen > 286 || ndist > 30) { s->err = INF_DATA; return; }
    int i;
    for (i = 0; i < 19; i++) len[i] = 0;
    for (i = 0; i < ncode; i++) len[order[i]] = (u16)getbits(s, 3);
    if (s->err) return;
    struct huff lc, dc;
    if (build(&lc, len, 19)) { s->err = INF_DATA; return; }
    for (i = 0; i < nlen + ndist;) {
        int sym = decode(s, &lc);
        if (s->err) return;
        if (sym < 16) len[i++] = (u16)sym;
        else {
            int prev = 0, rep;
            if (sym == 16) { if (i == 0) { s->err = INF_DATA; return; } prev = len[i - 1]; rep = 3 + (int)getbits(s, 2); }
            else if (sym == 17) rep = 3 + (int)getbits(s, 3);
            else rep = 11 + (int)getbits(s, 7);
            if (s->err) return;
            if (i + rep > nlen + ndist) { s->err = INF_DATA; return; }
            while (rep--) len[i++] = (u16)prev;
        }
    }
    if (len[256] == 0) { s->err = INF_DATA; return; }
    if (build(&lc, len, nlen)) { s->err = INF_DATA; return; }
    if (build(&dc, len + nlen, ndist)) { s->err = INF_DATA; return; }
    codes(s, &lc, &dc);
}

int inflate_zlib(struct inflate_io *io)
{
    struct st s = { io, 0, 0, 0, 0, 0 };
    u32 cmf = getbits(&s, 8), flg = getbits(&s, 8);
    if (s.err) return s.err;
    if ((cmf & 15) != 8 || (cmf >> 4) > 7 || ((cmf << 8) | flg) % 31 || (flg & 32)) return INF_DATA;
    int last;
    do {
        last = (int)getbits(&s, 1);
        int type = (int)getbits(&s, 2);
        if (s.err) break;
        if (type == 0) stored(&s);
        else if (type == 1) fixed(&s);
        else if (type == 2) dynamic(&s);
        else s.err = INF_DATA;
    } while (!last && !s.err);
    if (!s.err) flush(&s);
    return s.err;
}
