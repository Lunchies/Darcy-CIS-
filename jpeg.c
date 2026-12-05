/* JPEG: baseline and extended-sequential (SOF0/SOF1), 8 bits, Huffman, 1 or 3 components, any sampling up to 4x4, restart markers.
 * Progressive, arithmetic-coded, 12-bit and CMYK files are refused with a message. Integer arithmetic only: the IDCT is two passes of
 * a fixed-point cosine matrix (12 bits), the colour conversion 16-bit fixed point. */
#include "image.h"

static const u8 zigzag[64] = {
     0, 1, 8,16, 9, 2, 3,10, 17,24,32,25,18,11, 4, 5, 12,19,26,33,40,48,41,34, 27,20,13, 6, 7,14,21,28,
    35,42,49,56,57,50,43,36, 29,22,15,23,30,37,44,51, 58,59,52,45,38,31,39,46, 53,60,61,54,47,55,62,63 };
static const s16 cosm[8][8] = {
 {1448,1448,1448,1448,1448,1448,1448,1448}, {2009,1703,1138,400,-400,-1138,-1703,-2009}, {1892,784,-784,-1892,-1892,-784,784,1892},
 {1703,-400,-2009,-1138,1138,2009,400,-1703}, {1448,-1448,-1448,1448,1448,-1448,-1448,1448}, {1138,-2009,400,1703,-1703,-400,2009,-1138},
 {784,-1892,1892,-784,-784,1892,-1892,784}, {400,-1138,1703,-2009,2009,-1703,1138,-400} };

struct huff { int present; s32 maxcode[18]; s32 mincode[17]; u16 valptr[17]; u8 vals[256]; };
struct comp { int id, h, v, tq, td, ta, dcpred; u8 *buf; u32 stride; };
struct jhdr {
    int w, h, nc, hmax, vmax, dri, adobe_rgb;
    struct comp c[3];
    u16 q[4][64]; int qok[4];
    struct huff dc[4], ac[4];
    u32 scan;                        /* offset of the entropy-coded data, 0 = not found yet */
};

static u32 rd16(const u8 *p) { return ((u32)p[0] << 8) | p[1]; }

static const char *build(struct huff *t, const u8 *counts, const u8 *syms, int nsyms)
{
    int code = 0, k = 0;
    for (int l = 1; l <= 16; l++) {
        t->valptr[l] = (u16)k; t->mincode[l] = code;
        code += counts[l - 1]; k += counts[l - 1];
        if (code > (1 << l)) return "Damaged JPEG";
        t->maxcode[l] = counts[l - 1] ? code - 1 : -1;
        code <<= 1;
    }
    t->maxcode[17] = 0x7FFFFFFF;
    for (int i = 0; i < nsyms; i++) t->vals[i] = syms[i];
    t->present = 1;
    return 0;
}

/* reads the markers up to the first SOS; fills h. 0 = ok */
static const char *parse(const u8 *f, u32 n, struct jhdr *H)
{
    u32 p = 2;
    int sof = 0;
    H->scan = 0; H->dri = 0; H->adobe_rgb = 0;
    for (int i = 0; i < 4; i++) { H->qok[i] = 0; H->dc[i].present = H->ac[i].present = 0; }
    for (;;) {
        while (p < n && f[p] != 0xFF) p++;                                  /* be lenient about garbage between segments */
        while (p < n && f[p] == 0xFF) p++;
        if (p >= n) return "Damaged JPEG";
        int m = f[p++];
        if (m == 0 || m == 1 || (m >= 0xD0 && m <= 0xD7)) continue;          /* no length */
        if (m == 0xD8) continue;
        if (m == 0xD9) return "Damaged JPEG";                                /* EOI before any image data */
        if (p + 2 > n) return "Damaged JPEG";
        u32 len = rd16(f + p);
        if (len < 2 || p + len > n) return "Damaged JPEG";
        const u8 *d = f + p + 2; u32 dl = len - 2;
        switch (m) {
        case 0xC0: case 0xC1: {
            if (sof) return "Damaged JPEG";
            if (dl < 6 || d[0] != 8) return "This kind of JPEG is not supported";
            H->h = (int)rd16(d + 1); H->w = (int)rd16(d + 3); H->nc = d[5];
            if (H->w < 1 || H->h < 1) return "Damaged JPEG";
            if (H->w > IMG_MAX_DIM || H->h > IMG_MAX_DIM) return "Picture is too big";
            if (H->nc != 1 && H->nc != 3) return "This kind of JPEG is not supported";
            if (dl < 6u + 3u * (u32)H->nc) return "Damaged JPEG";
            H->hmax = H->vmax = 1;
            for (int i = 0; i < H->nc; i++) {
                struct comp *c = &H->c[i];
                c->id = d[6 + i * 3]; c->h = d[7 + i * 3] >> 4; c->v = d[7 + i * 3] & 15; c->tq = d[8 + i * 3];
                if (c->h < 1 || c->h > 4 || c->v < 1 || c->v > 4 || c->tq > 3) return "Damaged JPEG";
                if (c->h > H->hmax) H->hmax = c->h;
                if (c->v > H->vmax) H->vmax = c->v;
                c->dcpred = 0; c->buf = 0;
            }
            for (int i = 0; i < H->nc; i++) if (H->hmax % H->c[i].h || H->vmax % H->c[i].v) return "This kind of JPEG is not supported";
            sof = 1;
            break; }
        case 0xC2: case 0xC3: case 0xC5: case 0xC6: case 0xC7: case 0xC9: case 0xCA: case 0xCB: case 0xCD: case 0xCE: case 0xCF:
            return m == 0xC2 ? "Progressive JPEG is not supported" : "This kind of JPEG is not supported";
        case 0xC4: {
            u32 o = 0;
            while (o + 17 <= dl) {
                int tc = d[o] >> 4, th = d[o] & 15;
                if (tc > 1 || th > 3) return "Damaged JPEG";
                int total = 0;
                for (int i = 0; i < 16; i++) total += d[o + 1 + i];
                if (total > 256 || o + 17 + (u32)total > dl) return "Damaged JPEG";
                const char *e = build(tc ? &H->ac[th] : &H->dc[th], d + o + 1, d + o + 17, total);
                if (e) return e;
                o += 17 + (u32)total;
            }
            break; }
        case 0xDB: {
            u32 o = 0;
            while (o < dl) {
                int pq = d[o] >> 4, tq = d[o] & 15;
                if (pq > 1 || tq > 3) return "Damaged JPEG";
                u32 sz = pq ? 128u : 64u;
                if (o + 1 + sz > dl) return "Damaged JPEG";
                for (int i = 0; i < 64; i++) H->q[tq][i] = pq ? (u16)rd16(d + o + 1 + i * 2) : d[o + 1 + i];
                H->qok[tq] = 1;
                o += 1 + sz;
            }
            break; }
        case 0xDD:
            if (dl < 2) return "Damaged JPEG";
            H->dri = (int)rd16(d);
            break;
        case 0xEE:
            if (dl >= 12 && d[0] == 'A' && d[1] == 'd' && d[2] == 'o' && d[3] == 'b' && d[4] == 'e' && d[11] == 0) H->adobe_rgb = 1;
            break;
        case 0xDA: {
            if (!sof) return "Damaged JPEG";
            if (dl < 1 || d[0] != H->nc) return "This kind of JPEG is not supported";     /* several scans: not baseline sequential */
            if (dl < 1u + 2u * (u32)H->nc + 3u) return "Damaged JPEG";
            for (int i = 0; i < H->nc; i++) {
                int id = d[1 + i * 2], t = d[2 + i * 2], k;
                for (k = 0; k < H->nc && H->c[k].id != id; k++) {}
                if (k == H->nc) return "Damaged JPEG";
                H->c[k].td = t >> 4; H->c[k].ta = t & 15;
                if (H->c[k].td > 3 || H->c[k].ta > 3) return "Damaged JPEG";
            }
            H->scan = p + len;
            return 0; }
        }
        p += len;
    }
}

static struct jhdr H;                       /* (large: not on the stack; the probe and the decoder share it: one picture at a time) */

const char *jpeg_probe(const u8 *f, u32 n, struct img_info *info)
{
    const char *e = parse(f, n, &H);
    if (e) return e;
    info->fmt = IMG_JPEG; info->w = H.w; info->h = H.h;
    return 0;
}

u32 jpeg_work_need(const struct img_info *info)
{
    return 24u * ((u32)info->w + 32u) + (u32)info->w * 3u + 1024u;          /* the usual 4:2:0 case; others may need more and say so */
}

struct br { const u8 *p, *e; u32 buf; int cnt, over, marker; };

static void fill(struct br *b)
{
    while (b->cnt <= 24) {
        u32 v = 0;
        if (b->marker || b->p >= b->e) { b->over++; }
        else {
            v = *b->p++;
            if (v == 0xFF) {
                if (b->p >= b->e) { v = 0; b->over++; b->marker = 1; }
                else if (*b->p == 0) b->p++;
                else { b->p--; v = 0; b->marker = 1; b->over++; }
            }
        }
        b->buf |= v << (24 - b->cnt);
        b->cnt += 8;
    }
}
static int getbit(struct br *b)
{
    if (b->cnt == 0) fill(b);
    int r = (int)(b->buf >> 31);
    b->buf <<= 1; b->cnt--;
    return r;
}
static int getbits(struct br *b, int n)
{
    int v = 0;
    while (n--) v = (v << 1) | getbit(b);
    return v;
}
static int hdecode(struct br *b, const struct huff *t)
{
    s32 code = 0;
    for (int l = 1; l <= 16; l++) {
        code = (code << 1) | getbit(b);
        if (t->maxcode[l] >= 0 && code <= t->maxcode[l]) {
            int idx = t->valptr[l] + (int)(code - t->mincode[l]);
            return (idx >= 0 && idx < 256) ? t->vals[idx] : 0;
        }
    }
    b->over += 100;                                   /* no such code: the stream is damaged */
    return 0;
}
static int extend(int v, int t) { return v < (1 << (t - 1)) ? v - (1 << t) + 1 : v; }

static void idct(const s32 *F, u8 *out, u32 stride, int last)      /* F: 8x8 dequantised coefficients, row v, column u */
{
    s32 tmp[64];
    if (last == 0) {                                              /* only the DC term */
        s32 v = (s32)(((s32)F[0] * 1448 + (1 << 11)) >> 12);
        v = (v * 1448 + (1 << 11)) >> 12;
        v += 128; if (v < 0) v = 0; if (v > 255) v = 255;
        for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) out[y * stride + x] = (u8)v;
        return;
    }
    for (int v = 0; v < 8; v++) {                                 /* rows: tmp[v][x] = sum_u M[u][x] F[v][u] */
        const s32 *r = F + v * 8;
        if (!(r[1] | r[2] | r[3] | r[4] | r[5] | r[6] | r[7])) {
            s32 t = (r[0] * 1448 + 2048) >> 12;
            for (int x = 0; x < 8; x++) tmp[v * 8 + x] = t;
            continue;
        }
        for (int x = 0; x < 8; x++) {
            s32 s = 0;
            for (int u = 0; u < 8; u++) s += cosm[u][x] * r[u];
            tmp[v * 8 + x] = (s + 2048) >> 12;
        }
    }
    for (int x = 0; x < 8; x++)                                   /* columns: out[y][x] = sum_v M[v][y] tmp[v][x] */
        for (int y = 0; y < 8; y++) {
            s32 s = 1 << 11;
            for (int v = 0; v < 8; v++) s += cosm[v][y] * tmp[v * 8 + x];
            s = (s >> 12) + 128;
            out[y * stride + x] = (u8)(s < 0 ? 0 : s > 255 ? 255 : s);
        }
}

static u8 clamp8(int v) { return (u8)(v < 0 ? 0 : v > 255 ? 255 : v); }

const char *jpeg_decode(const u8 *f, u32 n, const struct img_info *info, struct img_arena *a, struct img_sink *sink)
{
    const char *e = parse(f, n, &H);
    if (e) return e;
    if (H.w != info->w || H.h != info->h) return "Damaged JPEG";
    if (!H.scan) return "Damaged JPEG";
    int nc = H.nc;
    for (int i = 0; i < nc; i++) {
        struct comp *c = &H.c[i];
        if (!H.qok[c->tq] || !H.dc[c->td].present || !H.ac[c->ta].present) return "Damaged JPEG";
    }
    int mw = 8 * H.hmax, mh = 8 * H.vmax;
    int mx_n = (H.w + mw - 1) / mw, my_n = (H.h + mh - 1) / mh;
    for (int i = 0; i < nc; i++) {
        struct comp *c = &H.c[i];
        c->stride = (u32)mx_n * (u32)c->h * 8u;
        c->buf = img_alloc(a, c->stride * (u32)c->v * 8u);
        if (!c->buf) return "Not enough memory for this picture";
        c->dcpred = 0;
    }
    u8 *rgb = img_alloc(a, (u32)H.w * 3u);
    if (!rgb) return "Not enough memory for this picture";

    struct br b = { f + H.scan, f + n, 0, 0, 0, 0 };
    int mcu = 0;
    s32 F[64];
    for (int my = 0; my < my_n; my++) {
        for (int mx = 0; mx < mx_n; mx++, mcu++) {
            if (H.dri && mcu && mcu % H.dri == 0) {                           /* restart: byte-align, find FF Dn, reset the predictors */
                b.cnt = 0; b.buf = 0;
                if (b.marker || b.p < b.e) {
                    while (b.p + 1 < b.e && !(b.p[0] == 0xFF && b.p[1] >= 0xD0 && b.p[1] <= 0xD7)) {
                        if (b.p[0] == 0xFF && b.p[1] != 0 && b.p[1] != 0xFF) break;      /* some other marker: stop */
                        b.p++;
                    }
                    if (b.p + 1 < b.e && b.p[0] == 0xFF && b.p[1] >= 0xD0 && b.p[1] <= 0xD7) b.p += 2;
                    else return "Damaged JPEG";
                } else return "Damaged JPEG";
                b.marker = 0; b.over = 0;
                for (int i = 0; i < nc; i++) H.c[i].dcpred = 0;
            }
            for (int ci = 0; ci < nc; ci++) {
                struct comp *c = &H.c[ci];
                const u16 *q = H.q[c->tq];
                for (int by = 0; by < c->v; by++)
                    for (int bx = 0; bx < c->h; bx++) {
                        for (int i = 0; i < 64; i++) F[i] = 0;
                        int t = hdecode(&b, &H.dc[c->td]);
                        if (t > 15) t = 15;
                        int diff = t ? extend(getbits(&b, t), t) : 0;
                        c->dcpred += diff;
                        int v0 = c->dcpred * q[0];
                        F[0] = v0 < -16383 ? -16383 : v0 > 16383 ? 16383 : v0;
                        int k = 1, last = 0;
                        while (k < 64) {
                            int rs = hdecode(&b, &H.ac[c->ta]), r = rs >> 4, s = rs & 15;
                            if (s == 0) { if (r == 15) { k += 16; continue; } break; }
                            k += r;
                            if (k > 63) break;
                            int vv = extend(getbits(&b, s), s) * (int)q[k];
                            F[zigzag[k]] = vv < -16383 ? -16383 : vv > 16383 ? 16383 : vv;
                            last = k++;
                            if (b.over > 400) break;
                        }
                        if (b.over > 400) return "Damaged JPEG";
                        u8 *dst = c->buf + (u32)(by * 8) * c->stride + (u32)((mx * c->h + bx) * 8);
                        idct(F, dst, c->stride, last);
                    }
            }
        }
        /* one MCU row is in the buffers: make its pixel rows */
        for (int y = 0; y < mh; y++) {
            int gy = my * mh + y;
            if (gy >= H.h) break;
            if (nc == 1) {
                const u8 *s = H.c[0].buf + (u32)y * H.c[0].stride;
                for (int x = 0; x < H.w; x++) rgb[x * 3] = rgb[x * 3 + 1] = rgb[x * 3 + 2] = s[x];
            } else {
                const u8 *s[3]; int rx[3];
                for (int i = 0; i < 3; i++) { s[i] = H.c[i].buf + (u32)(y * H.c[i].v / H.vmax) * H.c[i].stride; rx[i] = H.hmax / H.c[i].h; }
                int cx[3] = { 0, 0, 0 }, ph[3] = { 0, 0, 0 };
                for (int x = 0; x < H.w; x++) {
                    int Y = s[0][cx[0]], Cb = s[1][cx[1]] - 128, Cr = s[2][cx[2]] - 128;
                    if (H.adobe_rgb) { rgb[x * 3] = (u8)Y; rgb[x * 3 + 1] = (u8)(Cb + 128); rgb[x * 3 + 2] = (u8)(Cr + 128); }
                    else {
                        rgb[x * 3]     = clamp8(Y + ((91881 * Cr + 32768) >> 16));
                        rgb[x * 3 + 1] = clamp8(Y + ((-22554 * Cb - 46802 * Cr + 32768) >> 16));
                        rgb[x * 3 + 2] = clamp8(Y + ((116130 * Cb + 32768) >> 16));
                    }
                    for (int i = 0; i < 3; i++) if (++ph[i] == rx[i]) { ph[i] = 0; cx[i]++; }
                }
            }
            sink->row(sink->user, gy, rgb);
        }
    }
    return 0;
}
