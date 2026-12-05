#ifndef DCYC_IMAGE_H
#define DCYC_IMAGE_H
#include "types.h"
/* PNG and JPEG decoding (integer arithmetic only, no FPU, no malloc). A picture arrives as a file in memory and leaves as rows of
 * 8-bit RGB (3 bytes per pixel, top to bottom) handed to a sink. Everything the decoders need besides the output is taken from a
 * caller-given arena, so how much memory a decode costs is known before it starts (img_work_need).
 * These decoders read files that anybody can put on the disk, so they trust nothing: every length, index and size is checked and
 * a damaged file gives an error text, never a write or read outside the buffers (tests/image_fuzz.c runs them under ASan). */
enum { IMG_NONE = 0, IMG_PNG, IMG_JPEG };
#define IMG_MAX_DIM 8192                       /* the largest width or height of a picture we accept */

struct img_info { int fmt, w, h; };
struct img_arena { u8 *p; u32 left; };
struct img_sink { void (*row)(void *user, int y, const u8 *rgb); void *user; };

void *img_alloc(struct img_arena *a, u32 n);                         /* 16-byte aligned, 0 if the arena is too small */
const char *img_probe(const u8 *f, u32 n, struct img_info *info);    /* 0 = a picture we can decode; else why not */
u32  img_work_need(const struct img_info *info);                     /* arena bytes the decoder needs (not counting the sink) */
const char *img_decode(const u8 *f, u32 n, const struct img_info *info, struct img_arena *a, struct img_sink *sink);   /* 0 = ok */
int  img_looks_like(const u8 *head, u32 n);                          /* IMG_PNG / IMG_JPEG from the first bytes, else IMG_NONE */

/* the format decoders */
const char *png_probe(const u8 *f, u32 n, struct img_info *info);
u32  png_work_need(const struct img_info *info);
const char *png_decode(const u8 *f, u32 n, const struct img_info *info, struct img_arena *a, struct img_sink *sink);
const char *jpeg_probe(const u8 *f, u32 n, struct img_info *info);
u32  jpeg_work_need(const struct img_info *info);
const char *jpeg_decode(const u8 *f, u32 n, const struct img_info *info, struct img_arena *a, struct img_sink *sink);
#endif
