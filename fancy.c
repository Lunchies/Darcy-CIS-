#include "fancy.h"
#include "gfx.h"
#include "font.h"

static u32 rnd_state;
static u32 rnd(void) { rnd_state = rnd_state * 1103515245u + 12345u; return (rnd_state >> 16) & 0x7FFF; }
static const signed char bounce[16] = { 0, -3, -6, -8, -9, -8, -6, -3, 0, 2, 3, 2, 0, -1, 0, 0 };

int fx_scale(void) { return gfx_width() >= 1024 ? 2 : 1; }
void fx_panel(int *x, int *y, int *w, int *h)
{
    int s = fx_scale(); *w = 440 * s; *h = 300 * s;
    if (*w > gfx_width() - 16) *w = gfx_width() - 16;
    if (*h > gfx_height() - 16) *h = gfx_height() - 16;
    *x = (gfx_width() - *w) / 2; *y = (gfx_height() - *h) / 2;
}
int fx_body_y(void) { int x, y, w, h; fx_panel(&x, &y, &w, &h); return y + 76 * fx_scale(); }
int fx_bounce(u32 t, int i) { return bounce[((t / 4) + 15 - (u32)i * 2) & 15] * fx_scale(); }

void fx_text(int x, int y, const char *s, u8 c, int sc) { font_draw(x, y, s, c, sc, 0); }
void fx_ctext(int cx, int y, const char *s, u8 c, int sc) { fx_text(cx - font_width(s, sc) / 2, y, s, c, sc); }

void fx_background(void)
{
    gfx_rect(0, 0, gfx_width(), gfx_height(), C_DESK);
    gfx_hatch(0, 0, gfx_width(), gfx_height(), C_FACE);
}

static void sparkles(int px, int py, int pw, int ph, u32 t, int n)
{
    for (int i = 0; i < n; i++) {
        rnd_state = (u32)i * 7919u + 13;
        int bx = (int)(rnd() % (u32)pw), by = (int)(rnd() % (u32)ph), sp = 1 + (int)(rnd() % 3);
        int x = px + (bx + (int)(t / (u32)(6 / sp + 1))) % pw, y = py + (by + (int)((t / 10) * (u32)sp)) % (ph - 2);
        gfx_rect(x, y, 2, 2, (i & 1) ? C_WINE_DIM : C_FACE);
    }
}

void fx_window(u32 t)
{
    int px, py, pw, ph, s = fx_scale(); fx_panel(&px, &py, &pw, &ph);
    if (!gfx_glass()) gfx_rect(px + 6, py + 6, pw, ph, C_DARK);
    gfx_ui_window(px, py, pw, ph);
    gfx_ui_title(px + 4, py + 4, pw - 8, 64 * s, C_DARK);
    sparkles(px + 4, py + 4, pw - 8, 64 * s, t, 18);
    const char *w = "darcy!";
    int bx = px + pw / 2 - font_width(w, 4 * s) / 2, by = py + 14 * s;
    for (int i = 0; w[i]; i++) {
        char one[2] = { w[i], 0 };
        fx_text(bx + font_width_n(w, i, 4 * s), by + fx_bounce(t, i), one, i == 5 ? (gfx_glass() ? C_G_HI : C_WINE_DIM) : C_LIGHT, 4 * s);
    }
}

void fx_button_place(struct fx_btn *b, int i, int n, const char *label, int id, int on)
{
    int px, py, pw, ph; fx_panel(&px, &py, &pw, &ph);
    int s = fx_scale(), bw = (pw - 24 * s - (n - 1) * 8 * s) / n, bh = 22 * s;
    b->x = px + 12 * s + i * (bw + 8 * s); b->y = py + ph - bh - 12 * s; b->w = bw; b->h = bh;
    b->label = label; b->id = id; b->on = on;
}
void fx_button(const struct fx_btn *b, int focus)
{
    if (b->on) gfx_ui_button(b->x, b->y, b->w, b->h, 0);
    else { gfx_rect(b->x, b->y, b->w, b->h, C_SHADOW); gfx_bevel(b->x, b->y, b->w, b->h, 0); }
    int s = fx_scale(), tw = font_width(b->label, s);
    fx_text(b->x + (b->w - tw) / 2, b->y + (b->h - 8 * s) / 2, b->label, b->on ? C_BLACK : C_DARK, s);
    if (focus && b->on) { gfx_rect(b->x + 3, b->y + 3, b->w - 6, 1, C_WINE); gfx_rect(b->x + 3, b->y + b->h - 4, b->w - 6, 1, C_WINE); }
}
int fx_button_hit(const struct fx_btn *b, int x, int y) { return x >= b->x && x < b->x + b->w && y >= b->y && y < b->y + b->h; }

void fx_face(int x, int y, int sz, int blink)
{
    gfx_rect(x, y, sz, sz, C_WINE); gfx_rect(x + 1, y + 1, sz - 2, 1, C_WINE_DIM);
    int e = sz / 5 + 1, ey = y + sz / 3;
    if (blink) { gfx_rect(x + sz / 4, ey + e / 2, e, 1, C_LIGHT); gfx_rect(x + sz - sz / 4 - e, ey + e / 2, e, 1, C_LIGHT); }
    else { gfx_rect(x + sz / 4, ey, e, e, C_LIGHT); gfx_rect(x + sz - sz / 4 - e, ey, e, e, C_LIGHT); }
    gfx_rect(x + sz / 3, y + sz - sz / 4, sz / 3, 1, C_LIGHT);
}

void fx_confetti(u32 t, int y0, int y1)               /* falls inside the panel, skipping the band y0..y1 (where something else is drawn) */
{
    static const u8 cc[4] = { C_WINE, C_WINE_DIM, C_LIGHT, C_DARK };
    int px, py, pw, ph, s = fx_scale(); fx_panel(&px, &py, &pw, &ph);
    for (int i = 0; i < 40; i++) {
        rnd_state = (u32)i * 104729u + 7;
        int x = px + 6 + (int)(rnd() % (u32)(pw - 12)), sp = 1 + (int)(rnd() % 3), r0 = (int)(rnd() % (u32)ph);
        int y = py + 4 + (r0 + (int)(t / 3) * sp) % (ph - 8);
        if (y > y0 && y < y1) continue;
        gfx_rect(x, y, 3 * s, 3 * s, cc[i & 3]);
    }
}

const char *fx_size_text(u32 sec, char *b)
{
    u32 mb = sec / 2048; int n = 0, k = 0; char t[12];
    int gb = mb >= 10240; u32 v = gb ? (mb + 512) / 1024 : mb;
    if (!v) t[k++] = '0';
    for (; v; v /= 10) t[k++] = (char)('0' + v % 10);
    while (k) b[n++] = t[--k];
    b[n++] = ' '; b[n++] = gb ? 'G' : 'M'; b[n++] = 'B'; b[n] = 0;
    return b;
}
