#ifndef DCYC_GFX_H
#define DCYC_GFX_H
#include "types.h"

/* Colours are palette indices (one byte). The palette is split:
 *   0..7    the interface colours below, the same in every video mode (gfx_ui_rgb gives their RGB values);
 *   8..15   VGA 16-colour mode: the 8 colours of the wallpaper; VBE: unused, kept free for future interface colours;
 *   16..255 VBE only: the 240 colours of the wallpaper (a median cut of the picture, made by tools/mkwall.c).
 * Interface code must only use 0..7. kmain.c programs the VGA DAC from gfx_ui_rgb and the wallpaper's palette. */
enum { C_BLACK = 0, C_DARK, C_SHADOW, C_FACE, C_LIGHT, C_WINE, C_WINE_DIM, C_DESK, GFX_UI_COLORS };
extern const unsigned char gfx_ui_rgb[GFX_UI_COLORS][3];   /* black, dark, shadow, face, light, wine, wine dim, desktop */

void gfx_init(u8 *fb, u32 pitch, u32 w, u32 h);   /* linear 8-bit framebuffer (VBE) */
void gfx_init32(u8 *fb, u32 pitch, u32 w, u32 h, int rpos, int gpos, int bpos);   /* linear 32-bit true colour (VBE): pitch in bytes, the bit
                                                      position of each colour in a pixel (usually 16, 8, 0). Programs still draw with palette
                                                      indices: they go through gfx_set_pal's table when written. */
void gfx_init_vga16(void);                        /* VGA mode 12h: 640x480, 4 planes at 0xA0000 */
int  gfx_width(void);
int  gfx_height(void);
u8   gfx_getpixel(int x, int y);
void gfx_putpixel(int x, int y, u8 c);
void gfx_rect(int x, int y, int w, int h, u8 c);
void gfx_hatch(int x, int y, int w, int h, u8 c); /* diagonal stripes ((i+j)>>2)&1, relative to x,y */
void gfx_hline(int x, int y, int w, u8 c);
void gfx_vline(int x, int y, int h, u8 c);
extern const unsigned char gfx_ui_rgb_dark[GFX_UI_COLORS][3];   /* the dark theme's colours (same order) */
int  gfx_theme(void);                              /* 0 light, 1 dark */
void gfx_set_theme(int dark);                      /* the caller must program the palette again (kmain.c) */
const unsigned char *gfx_ui_colour(int i);         /* RGB of interface colour i in the theme in use */
int  gfx_is_vga16(void);                          /* 1 in VGA 16-colour mode (pixel values must stay 0..15) */
void gfx_blit_pic_at(const u8 *src, int w, int h, int dx, int dy, const u8 *lut);   /* linear modes only; clipped, dx/dy may be negative */
void gfx_blit_pic(const u8 *src, int w, int h, const u8 *lut);   /* copy a w x h picture of palette indices to (0,0), clipped to the
                                                      screen; lut (256 bytes) maps every index first, 0 = as they are */

/* Double buffering. gfx_backbuffer_init gives the library memory for one full frame (w*h bytes, 4-byte aligned) and
 * returns 1, or 0 if `bytes` is too little (then nothing changes: drawing goes straight to the screen, as before).
 * Between gfx_frame_begin and gfx_frame_end every drawing call, getpixel included, works on the back buffer; the
 * screen shows nothing of it until gfx_frame_end copies the finished frame. Without a back buffer both are no-ops. */
int  gfx_backbuffer_init(u8 *mem, u32 bytes);
int  gfx_backbuffer_active(void);
void gfx_frame_begin(void);
void gfx_frame_end(void);
void gfx_frame_abort(void);                       /* leave the frame without showing it (panic screen) */
void gfx_bevel(int x, int y, int w, int h, int raised);   /* 2-px 3D frame (glass style: rounded blue outline + inner highlight) */

/* ---- Glass style (Longhorn-like look). VBE only: it needs palette entries 8..15, which the VGA 16-colour mode gives to the wallpaper.
 * Off by default (the host tests and VGA16 see the classic look); kmain turns it on in VBE mode (config key style=classic turns it off).
 * With glass on, C_WINE / C_WINE_DIM become blue / frosted blue (gfx_ui_colour) and 8..15 are the glass colours below. */
enum { C_G_HI = 8, C_G_LIGHT, C_G_MID, C_G_DEEP, C_G_EDGE, C_G_FROST1, C_G_FROST2, C_G_SEL, GFX_GLASS_COLORS = 8 };
extern const unsigned char gfx_glass_rgb[GFX_GLASS_COLORS][3];     /* palette entries 8..15 */
extern const unsigned char gfx_glass_accent[2][3];                 /* what C_WINE and C_WINE_DIM become while glass is on */
void gfx_set_glass(int on);
int  gfx_glass(void);                                              /* 1 = glass on AND usable (not VGA16) */
/* vertical gradient through ramp[0..n-1] (top to bottom), 2x2 ordered dither between neighbours; corner > 0 cuts the corners of a
 * rounded box (radius 4) so the gradient fits inside gfx_rbox */
void gfx_vgrad(int x, int y, int w, int h, const u8 *ramp, int n, int corner);
/* pieces for programs (glass: frosted bar, blue selection, glossy button; classic: the flat face / dark / bevelled look) */
void gfx_ui_bar(int x, int y, int w, int h);          /* heading, path bar, status line (text on it: C_BLACK / C_SHADOW) */
void gfx_ui_select(int x, int y, int w, int h);       /* selected list row (text on it: C_LIGHT) */
void gfx_ui_button(int x, int y, int w, int h, int primary);   /* raised button face + bevel; primary = blue in glass */
void gfx_ui_window(int x, int y, int w, int h);       /* a dialog / login box: glass = blue rounded frame with the face-coloured body 4 px inside */
void gfx_ui_title(int x, int y, int w, int h, int classic);   /* a banner: glass = blue gradient, classic = flat `classic` colour */
void gfx_rbox(int x, int y, int w, int h, u8 c);                  /* 1-px outline with rounded corners (radius 4), w and h >= 10 */

/* ---- True colour (M25). In the 8-bit modes the functions below do nothing / return 0 (gfx_truecolour() tells which world this is). ---- */
int  gfx_truecolour(void);
u32  gfx_rgb(int r, int g, int b);                          /* a pixel from 8-bit channels */
void gfx_unrgb(u32 px, int *r, int *g, int *b);
u32  gfx_mix(u32 a, u32 b, int t, int tmax);                /* a * (1 - t/tmax) + b * t/tmax per channel */
void gfx_set_pal(int i, int r, int g, int b);               /* palette entry i = this colour (kmain calls it where the DAC was programmed) */
u32  gfx_pal_pixel(int i);                                  /* the pixel that index i is written as */
int  gfx_palette_dirty(void);                               /* 1 once after a palette change: what is on the screen has the old colours, repaint */
void gfx_rect32(int x, int y, int w, int h, u32 px);
void gfx_putpixel32(int x, int y, u32 px);
u32  gfx_getpixel32(int x, int y);
u32  gfx_raw_get(int x, int y);                             /* the stored pixel: index (8-bit modes) or real pixel (true colour) */
void gfx_raw_put(int x, int y, u32 v);
void gfx_blit_px32(const u32 *src, int w, int h);                 /* a w x h picture of native 32-bit pixels (gfx_rgb) to (0,0), clipped: true colour only, whole rows at once */
void gfx_blit_rgb(const u8 *rgb, int w, int h, int dx, int dy);   /* 24-bit RGB picture, clipped */
#endif
