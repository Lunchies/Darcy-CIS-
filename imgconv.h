#ifndef DCYC_IMGCONV_H
#define DCYC_IMGCONV_H
#include "types.h"
#include "image.h"
/* From a PNG / JPEG file in memory to what the screen can show.
 *   imgconv_wal: a ready .WAL (see wallpaper.h: "DWAL" header, 8-bit indices, 240-colour palette made by median cut, VGA lookup)
 *   imgconv_rgb: just the pixels (RGB), for the picture viewer
 * A big picture is shrunk by a whole factor (box average) while it is decoded, so only the small result is ever kept; the factor is chosen from
 * the memory given. Nothing is allocated: the caller gives one block of memory and everything lives inside it. */
#define IMGCONV_WAL_MAXPIX 1500000u                 /* pixels of the picture kept for a wallpaper */

/* area[0..) gets the .WAL; the file must lie at area + file_off .. area + file_off + fsize (the end of the block is the best place).
 * 0 = ok and *wal_bytes is its size (= what wall_wal_parse expects); else a message. */
const char *imgconv_wal(u8 *area, u32 area_bytes, u32 file_off, u32 fsize, u32 *wal_bytes);

/* mem: [RGB of the result][work space]; the result is at mem, *w x *h pixels, never more than maxpix. Needs memory for the pixels + the decoder. */
const char *imgconv_rgb(const u8 *file, u32 fsize, u8 *mem, u32 mem_bytes, u32 maxpix, int *w, int *h);
u32 imgconv_quant_scratch(int w);                   /* what the palette maker needs besides the pixels, for a picture w wide */

/* the palette maker on its own: rgb is w*h pixels; writes idx (w*h bytes: first .. first+ncol-1), pal (ncol*3) and, if lut is not 0, the VGA lookup (256) and
 * vpal (8*3). ncol <= 240. scratch: imgconv_quant_scratch(w) bytes. */
void imgconv_quantize(const u8 *rgb, int w, int h, u8 *scratch, u32 scratch_bytes, int ncol, int first, u8 *idx, u8 *pal, u8 *lut, u8 *vpal);
#endif
