#ifndef DCYC_FONT_H
#define DCYC_FONT_H
#include "types.h"

/* Two fonts.
 *   font_draw / font_width: Plex Sans, the interface font (Inter Regular, anti-aliased, proportional; kernel/fontdata.c, tools/mkfont.py).
 *     Scale 1 = 11 px, 2 = 22 px, 3 = the 22 px set drawn 1.5 times larger. A capital letter is FONT_H * scale pixels tall, exactly like the
 *     old 8x8 cell, so rows laid out with FONT_H still fit; lower-case descenders reach about FONT_H / 3 * scale below the cell.
 *     Letters are of different widths: never compute a text's width as characters * FONT_W, ask font_width / font_width_n.
 *     The soft edges are mixed from the colours the interface has (palette entries 0..7, and the glass colours 8..15 in glass style); on a
 *     wallpaper (palette entries above that) the edge is simply on or off.
 *   font_draw_mono: the pixel font, 8x8 cells of FONT_W x FONT_H * scale, for grids where every character must sit in its own cell
 *     (the shell, the Notes editor, the boot log, the panic screen). */
#define FONT_W 8
#define FONT_H 8

struct pf_glyph { u16 off; u8 adv; signed char xo, yo; u8 w, h; } __attribute__((packed));
extern const unsigned char pf_bits1[], pf_bits2[];
extern const struct pf_glyph pf_glyph1[95], pf_glyph2[95];

/* maxw limits the width in pixels (0 = no limit): a character that would not fit is not drawn. */
void font_draw(int x, int y, const char *s, u8 color, int scale, int maxw);
int  font_width(const char *s, int scale);
int  font_width_n(const char *s, int n, int scale);                         /* the width of the first n characters (a caret, a cut) */
void font_draw_mono(int x, int y, const char *s, u8 color, int scale, int maxw);
const unsigned char *font_mono_glyph(int ch);                                 /* the 8x8 bitmap of a printable ASCII character (8 row bytes, bit 0 = the left pixel); other codes give '?' */
void font_use_plex(int on);                                                   /* 0 = font_draw uses the pixel font too (default 1) */
#endif
