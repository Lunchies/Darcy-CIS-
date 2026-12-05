#include "imgconv.h"
#include "wallpaper.h"

/* ---------- shrinking sink ---------- */
struct shrink {
    u8 *out; int ow, oh, k;
    u32 *sum;                           /* 3 * ow sums of the k source rows being collected */
    int w;                              /* source width */
};

static void shrink_row(void *u, int y, const u8 *rgb)
{
    struct shrink *s = u;
    int oy = y / s->k;
    if (oy >= s->oh) return;
    if (s->k == 1) { u8 *o = s->out + (u32)oy * (u32)s->ow * 3u; for (int i = 0; i < s->ow * 3; i++) o[i] = rgb[i]; return; }
    if (y % s->k == 0) for (int i = 0; i < s->ow * 3; i++) s->sum[i] = 0;
    for (int x = 0; x < s->ow; x++) {
        u32 r = 0, g = 0, b = 0;
        const u8 *p = rgb + x * s->k * 3;
        for (int j = 0; j < s->k; j++, p += 3) { r += p[0]; g += p[1]; b += p[2]; }
        s->sum[x * 3] += r; s->sum[x * 3 + 1] += g; s->sum[x * 3 + 2] += b;
    }
    if (y % s->k == s->k - 1) {
        u32 d = (u32)(s->k * s->k), h = d / 2;
        u8 *o = s->out + (u32)oy * (u32)s->ow * 3u;
        for (int i = 0; i < s->ow * 3; i++) o[i] = (u8)((s->sum[i] + h) / d);
    }
}

/* decode into out (ow*oh*3 bytes) shrunk by k; the arena holds the decoder's memory and the sums */
static const char *decode_shrunk(const u8 *file, u32 fsize, const struct img_info *info, int k, u8 *out, struct img_arena *ar)
{
    struct shrink s;
    s.out = out; s.ow = info->w / k; s.oh = info->h / k; s.k = k; s.w = info->w; s.sum = 0;
    if (k > 1) { s.sum = img_alloc(ar, (u32)s.ow * 3u * 4u); if (!s.sum) return "Not enough memory for this picture"; }
    struct img_sink sk = { shrink_row, &s };
    return img_decode(file, fsize, info, ar, &sk);
}

static u32 sink_need(int ow, int k) { return k > 1 ? (u32)ow * 12u + 32u : 0; }

/* ---------- the palette maker ---------- */
#define NBINS 32768
#define VBE_N 240
#define VGA_N 8
struct qbox { int lo, hi; };

u32 imgconv_quant_scratch(int w) { return NBINS * 4u + NBINS * 2u + NBINS + 4096u + 16u * (u32)(w + 8); }

static u32 isqrt(u32 v)
{
    u32 r = 0, bit = 1u << 30;
    while (bit > v) bit >>= 2;
    while (bit) { if (v >= r + bit) { v -= r + bit; r = (r >> 1) + bit; } else r >>= 1; bit >>= 2; }
    return r;
}

static u32 *hist; static u16 *items; static int nitems;
static int sortch;
static int chan_of(u16 bin, int ch) { return ch == 0 ? (bin >> 10) & 31 : ch == 1 ? (bin >> 5) & 31 : bin & 31; }

static void sort_range(int lo, int hi, int ch)         /* shell sort of items[lo..hi) by one channel */
{
    int n = hi - lo;
    for (int gap = n / 2; gap > 0; gap /= 2)
        for (int i = lo + gap; i < hi; i++) {
            u16 t = items[i]; int c = chan_of(t, ch), j = i;
            while (j - gap >= lo && chan_of(items[j - gap], ch) > c) { items[j] = items[j - gap]; j -= gap; }
            items[j] = t;
        }
    (void)sortch;
}

static int expand5(int v) { return (v << 3) | (v >> 2); }

static void median_cut(int n, u8 pal[][3], int sqrt_weight)
{
    struct qbox bx[VBE_N];
    int nb = 1; bx[0].lo = 0; bx[0].hi = nitems;
    while (nb < n) {
        int pick = -1; u32 bestscore = 0, bestch = 0;
        for (int i = 0; i < nb; i++) {
            if (bx[i].hi - bx[i].lo < 2) continue;
            int mn[3] = { 31, 31, 31 }, mx[3] = { 0, 0, 0 }; u32 cnt = 0;
            for (int j = bx[i].lo; j < bx[i].hi; j++) {
                u16 b = items[j]; cnt += hist[b];
                for (int c = 0; c < 3; c++) { int v = chan_of(b, c); if (v < mn[c]) mn[c] = v; if (v > mx[c]) mx[c] = v; }
            }
            int best = 0;
            for (int c = 1; c < 3; c++) if (mx[c] - mn[c] > mx[best] - mn[best]) best = c;
            u32 range = (u32)(mx[best] - mn[best]) * 8u;
            u32 score = range * (sqrt_weight ? (cnt > 1 ? isqrt(cnt) : 1) : (cnt ? cnt : 1));
            if (range && (pick < 0 || score > bestscore)) { bestscore = score; pick = i; bestch = (u32)best; }
        }
        if (pick < 0) break;
        sort_range(bx[pick].lo, bx[pick].hi, (int)bestch);
        u32 total = 0; for (int j = bx[pick].lo; j < bx[pick].hi; j++) total += hist[items[j]];
        u32 acc = 0; int mid = bx[pick].lo;
        for (int j = bx[pick].lo; j < bx[pick].hi - 1; j++) { acc += hist[items[j]]; mid = j + 1; if (acc * 2 >= total) break; }
        bx[nb].lo = mid; bx[nb].hi = bx[pick].hi; bx[pick].hi = mid; nb++;
    }
    for (int i = 0; i < n; i++) {
        if (i >= nb) { for (int c = 0; c < 3; c++) pal[i][c] = pal[i ? i - 1 : 0][c]; continue; }
        u32 s[3] = { 0, 0, 0 }, cnt = 0;
        for (int j = bx[i].lo; j < bx[i].hi; j++) {
            u16 b = items[j]; u32 h = hist[b];
            for (int c = 0; c < 3; c++) s[c] += (u32)expand5(chan_of(b, c)) * h;
            cnt += h;
        }
        for (int c = 0; c < 3; c++) pal[i][c] = (u8)(cnt ? (s[c] + cnt / 2) / cnt : 0);
    }
}

static int nearest(const u8 pal[][3], int n, int r, int g, int b)
{
    int best = 0, bd = 1 << 30;
    for (int i = 0; i < n; i++) {
        int dr = r - pal[i][0], dg = g - pal[i][1], db = b - pal[i][2];
        int d = 2 * dr * dr + 4 * dg * dg + 3 * db * db;
        if (d < bd) { bd = d; best = i; }
    }
    return best;
}

void imgconv_quantize(const u8 *rgb, int w, int h, u8 *scratch, u32 scratch_bytes, int ncol, int first, u8 *idx, u8 *palout, u8 *lut, u8 *vpalout)
{
    (void)scratch_bytes;
    hist = (u32 *)scratch; items = (u16 *)(scratch + NBINS * 4u);
    u8 *cache = scratch + NBINS * 4u + NBINS * 2u;
    short *err = (short *)(cache + NBINS);                          /* two rows of w+2 entries x 3 */
    for (int i = 0; i < NBINS; i++) { hist[i] = 0; cache[i] = 0; }
    u32 npix = (u32)w * (u32)h;
    for (u32 i = 0; i < npix; i++) hist[((rgb[i * 3] >> 3) << 10) | ((rgb[i * 3 + 1] >> 3) << 5) | (rgb[i * 3 + 2] >> 3)]++;
    nitems = 0;
    for (int i = 0; i < NBINS; i++) if (hist[i]) items[nitems++] = (u16)i;
    int distinct = nitems;

    u8 vpal[VBE_N][3], gpal[VGA_N][3];
    median_cut(ncol, vpal, 1);
    if (lut) median_cut(VGA_N, gpal, 0);
    for (int i = 0; i < ncol; i++) { palout[i * 3] = vpal[i][0]; palout[i * 3 + 1] = vpal[i][1]; palout[i * 3 + 2] = vpal[i][2]; }

    if (distinct <= 2048) {                                        /* flat picture: plain nearest colour looks best */
        for (u32 i = 0; i < npix; i++) {
            int bin = ((rgb[i * 3] >> 3) << 10) | ((rgb[i * 3 + 1] >> 3) << 5) | (rgb[i * 3 + 2] >> 3);
            if (!cache[bin]) cache[bin] = (u8)(1 + nearest(vpal, ncol, rgb[i * 3], rgb[i * 3 + 1], rgb[i * 3 + 2]));
            idx[i] = (u8)(first + cache[bin] - 1);
        }
    } else {                                                       /* a photo: Floyd-Steinberg */
        int stride = w + 2;
        for (int i = 0; i < 2 * stride * 3; i++) err[i] = 0;
#define ERR(r, x, k) err[((r) * stride + (x)) * 3 + (k)]
        for (int y = 0; y < h; y++) {
            int cur = y & 1, nxt = cur ^ 1;
            for (int i = 0; i < stride * 3; i++) err[nxt * stride * 3 + i] = 0;
            for (int x = 0; x < w; x++) {
                int c[3];
                for (int k = 0; k < 3; k++) { c[k] = rgb[((u32)y * (u32)w + (u32)x) * 3 + (u32)k] + ERR(cur, x + 1, k) / 16; c[k] = c[k] < 0 ? 0 : c[k] > 255 ? 255 : c[k]; }
                int bin = ((c[0] >> 3) << 10) | ((c[1] >> 3) << 5) | (c[2] >> 3);
                if (!cache[bin]) cache[bin] = (u8)(1 + nearest(vpal, ncol, c[0], c[1], c[2]));
                int nidx = cache[bin] - 1;
                idx[(u32)y * (u32)w + (u32)x] = (u8)(first + nidx);
                for (int k = 0; k < 3; k++) {
                    int e = c[k] - vpal[nidx][k];
                    ERR(cur, x + 2, k) += (short)(e * 7);
                    ERR(nxt, x, k) += (short)(e * 3); ERR(nxt, x + 1, k) += (short)(e * 5); ERR(nxt, x + 2, k) += (short)(e * 1);
                }
            }
        }
    }
    if (!lut) return;
    for (int i = 0; i < 16; i++) lut[i] = (u8)i;
    for (int i = 0; i < 256 - 16; i++) lut[16 + i] = 0;
    for (int i = 0; i < VBE_N; i++) {
        int g = nearest(gpal, VGA_N, vpal[i][0], vpal[i][1], vpal[i][2]);
        int dg = 2 * (vpal[i][0] - gpal[g][0]) * (vpal[i][0] - gpal[g][0]) + 4 * (vpal[i][1] - gpal[g][1]) * (vpal[i][1] - gpal[g][1]) + 3 * (vpal[i][2] - gpal[g][2]) * (vpal[i][2] - gpal[g][2]);
        int db = 2 * vpal[i][0] * vpal[i][0] + 4 * vpal[i][1] * vpal[i][1] + 3 * vpal[i][2] * vpal[i][2];
        lut[WALL_FIRST + i] = (u8)(db < dg ? 0 : WALL_VGA_FIRST + g);
    }
    for (int i = 0; i < VGA_N; i++) { vpalout[i * 3] = gpal[i][0]; vpalout[i * 3 + 1] = gpal[i][1]; vpalout[i * 3 + 2] = gpal[i][2]; }
}

/* ---------- planning ---------- */
static u32 al(u32 v) { return (v + 15u) & ~15u; }

const char *imgconv_wal(u8 *area, u32 area_bytes, u32 file_off, u32 fsize, u32 *wal_bytes)
{
    const u8 *file = area + file_off;
    if (file_off > area_bytes || area_bytes - file_off < fsize) return "Cannot read this file";
    struct img_info info;
    const char *e = img_probe(file, fsize, &info);
    if (e) return e;
    u32 dec_need = img_work_need(&info);
    int k;
    for (k = 1; k <= 64; k++) {
        int ow = info.w / k, oh = info.h / k;
        if (ow < WALL_MIN_DIM || oh < WALL_MIN_DIM) {
            if (k == 1) return "Picture is smaller than 64x64";
            k = 65; break;
        }
        if (ow > WALL_MAX_DIM || oh > WALL_MAX_DIM || (u32)ow * (u32)oh > IMGCONV_WAL_MAXPIX) continue;
        u32 blob = al(WALL_HDR_BYTES + (u32)ow * (u32)oh + WALL_COLORS * 3 + 256 + WALL_VGA_COLORS * 3), rgb = al((u32)ow * (u32)oh * 3u);
        u32 work = dec_need + sink_need(ow, k) + 64; if (work < imgconv_quant_scratch(ow)) work = imgconv_quant_scratch(ow);
        if ((unsigned long long)blob + rgb + work <= file_off) break;
    }
    if (k > 64) return "Picture is too big for the memory";
    int ow = info.w / k, oh = info.h / k;
    u32 blob = al(WALL_HDR_BYTES + (u32)ow * (u32)oh + WALL_COLORS * 3 + 256 + WALL_VGA_COLORS * 3);
    u8 *rgb = area + blob;
    struct img_arena ar = { rgb + al((u32)ow * (u32)oh * 3u), file_off - blob - al((u32)ow * (u32)oh * 3u) };
    e = decode_shrunk(file, fsize, &info, k, rgb, &ar);
    if (e) return e;
    u8 *idx = area + WALL_HDR_BYTES;
    u8 *pal = idx + (u32)ow * (u32)oh, *lut = pal + WALL_COLORS * 3, *vpal = lut + 256;
    u8 *scratch = rgb + al((u32)ow * (u32)oh * 3u);
    imgconv_quantize(rgb, ow, oh, scratch, file_off - blob - al((u32)ow * (u32)oh * 3u), VBE_N, WALL_FIRST, idx, pal, lut, vpal);
    area[0] = 'D'; area[1] = 'W'; area[2] = 'A'; area[3] = 'L';
    area[4] = (u8)(ow & 255); area[5] = (u8)(ow >> 8); area[6] = (u8)(oh & 255); area[7] = (u8)(oh >> 8);
    *wal_bytes = WALL_HDR_BYTES + (u32)ow * (u32)oh + WALL_COLORS * 3 + 256 + WALL_VGA_COLORS * 3;
    return 0;
}

const char *imgconv_rgb(const u8 *file, u32 fsize, u8 *mem, u32 mem_bytes, u32 maxpix, int *w, int *h)
{
    struct img_info info;
    const char *e = img_probe(file, fsize, &info);
    if (e) return e;
    u32 dec_need = img_work_need(&info);
    int k;
    for (k = 1; k <= 64; k++) {
        int ow = info.w / k, oh = info.h / k;
        if (ow < 1 || oh < 1) { k = 65; break; }
        if ((u32)ow * (u32)oh > maxpix) continue;
        u32 rgb = al((u32)ow * (u32)oh * 3u);
        if ((unsigned long long)rgb + dec_need + sink_need(ow, k) + 64 <= mem_bytes) break;
    }
    if (k > 64) return "Picture is too big for the memory";
    int ow = info.w / k, oh = info.h / k;
    u32 rgb = al((u32)ow * (u32)oh * 3u);
    struct img_arena ar = { mem + rgb, mem_bytes - rgb };
    e = decode_shrunk(file, fsize, &info, k, mem, &ar);
    if (e) return e;
    *w = ow; *h = oh;
    return 0;
}
