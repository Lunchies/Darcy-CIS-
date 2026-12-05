#ifndef DCYC_FANCY_H
#define DCYC_FANCY_H
#include "types.h"
/* The playful full-screen look shared by the installer (setup.c) and the first-start questions (oobe.c): a centred panel on a
 * striped background, a header band with the bouncing "darcy!" logo, buttons, the little wine-coloured face, confetti. UI colours only. */
struct fx_btn { int x, y, w, h; const char *label; int id; int on; };

int  fx_scale(void);                                          /* 1, or 2 on screens of 1024 pixels and more */
void fx_panel(int *x, int *y, int *w, int *h);
void fx_background(void);                                     /* the stripes (the first-start questions draw the wallpaper instead) */
void fx_window(u32 t);                                        /* panel + header band with the animated logo; t = ticks since the screen began */
int  fx_body_y(void);                                         /* y of the first line below the header */
void fx_text(int x, int y, const char *s, u8 color, int scale);
void fx_ctext(int cx, int y, const char *s, u8 color, int scale);
void fx_button_place(struct fx_btn *b, int i, int n, const char *label, int id, int on);   /* the i-th of n buttons along the panel's bottom */
void fx_button(const struct fx_btn *b, int focus);
int  fx_button_hit(const struct fx_btn *b, int x, int y);
void fx_face(int x, int y, int size, int blink);
void fx_confetti(u32 t, int clear_y0, int clear_y1);
int  fx_bounce(u32 t, int i);                                 /* vertical offset (pixels) of letter/object i */
const char *fx_size_text(u32 sectors, char *buf);             /* "466 GB" */
#endif
