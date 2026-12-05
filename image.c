#include "image.h"

void *img_alloc(struct img_arena *a, u32 n)
{
    n = (n + 15u) & ~15u;
    if (n < 16 && n) n = 16;
    if (n > a->left) return 0;
    void *r = a->p; a->p += n; a->left -= n;
    return r;
}

int img_looks_like(const u8 *h, u32 n)
{
    if (n >= 8 && h[0] == 0x89 && h[1] == 'P' && h[2] == 'N' && h[3] == 'G' && h[4] == 13 && h[5] == 10 && h[6] == 26 && h[7] == 10) return IMG_PNG;
    if (n >= 3 && h[0] == 0xFF && h[1] == 0xD8 && h[2] == 0xFF) return IMG_JPEG;
    return IMG_NONE;
}

const char *img_probe(const u8 *f, u32 n, struct img_info *info)
{
    info->fmt = IMG_NONE; info->w = info->h = 0;
    switch (img_looks_like(f, n)) {
    case IMG_PNG:  return png_probe(f, n, info);
    case IMG_JPEG: return jpeg_probe(f, n, info);
    }
    return "Not a PNG or JPEG picture";
}
u32 img_work_need(const struct img_info *info) { return info->fmt == IMG_PNG ? png_work_need(info) : jpeg_work_need(info); }
const char *img_decode(const u8 *f, u32 n, const struct img_info *info, struct img_arena *a, struct img_sink *sink)
{
    if (info->fmt == IMG_PNG) return png_decode(f, n, info, a, sink);
    if (info->fmt == IMG_JPEG) return jpeg_decode(f, n, info, a, sink);
    return "Not a PNG or JPEG picture";
}
