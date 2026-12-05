#include "statusbar.h"
#include "gfx.h"
#include "font.h"
#include "types.h"

static int px, py;                       /* top-left corner of the plate */
static int placed;                       /* 0 until statusbar_place: no plate, no reserved area (host tests of the bare desktop) */
static int usb_n;
static int batt_pct = SB_BATT_NONE, batt_chg;
static char layout[4] = "EN";
static int dirty = 1;

void statusbar_place(int screen_w, int screen_h)
{
    (void)screen_h;
    px = screen_w - SB_W - SB_MARGIN;
    if (px < 0) px = 0;
    py = SB_MARGIN;
    placed = 1;
}

void statusbar_rect(int *x, int *y, int *w, int *h) { *x = px; *y = py; *w = placed ? SB_W : 0; *h = placed ? SB_H : 0; }

void statusbar_set_usb(int devices)
{
    if (devices < 0) devices = 0;
    if (devices > 99) devices = 99;
    if (devices != usb_n) { usb_n = devices; dirty = 1; }
}

void statusbar_set_battery(int percent, int charging)
{
    if (percent < 0) { percent = SB_BATT_NONE; charging = 0; }
    if (percent > 100) percent = 100;
    charging = charging ? 1 : 0;
    if (percent != batt_pct || charging != batt_chg) { batt_pct = percent; batt_chg = charging; dirty = 1; }
}

void statusbar_set_layout(const char *name)
{
    char n[4]; int i = 0;
    while (name && name[i] && i < 3) { n[i] = name[i]; i++; }
    n[i] = 0;
    for (i = 0; i < 4; i++) if (n[i] != layout[i]) { dirty = 1; break; }
    for (i = 0; i < 4; i++) layout[i] = n[i];
    layout[3] = 0;
}

int statusbar_changed(void) { int d = dirty; dirty = 0; return d; }

static void itoa_small(int v, char *out)       /* 0..999 */
{
    int n = 0;
    if (v >= 100) out[n++] = (char)('0' + v / 100 % 10);
    if (v >= 10)  out[n++] = (char)('0' + v / 10 % 10);
    out[n++] = (char)('0' + v % 10);
    out[n] = 0;
}

/* a USB plug, 13 x 8: the metal tip (an outline with two contacts) and the body */
static void icon_usb(int x, int y)
{
    gfx_hline(x, y + 1, 6, C_BLACK);  gfx_hline(x, y + 6, 6, C_BLACK);
    gfx_vline(x, y + 1, 6, C_BLACK);
    gfx_putpixel(x + 2, y + 3, C_SHADOW); gfx_putpixel(x + 2, y + 4, C_SHADOW);
    gfx_putpixel(x + 4, y + 3, C_SHADOW); gfx_putpixel(x + 4, y + 4, C_SHADOW);
    gfx_rect(x + 6, y, 7, 8, C_BLACK);
}

/* a battery, 18 x 9: outline, a nub on the right, the charge as a bar inside (14 px = 100 %); a small bolt while charging */
static void icon_battery(int x, int y, int pct, int charging)
{
    gfx_hline(x, y, 16, C_BLACK);  gfx_hline(x, y + 8, 16, C_BLACK);
    gfx_vline(x, y, 9, C_BLACK);   gfx_vline(x + 15, y, 9, C_BLACK);
    gfx_rect(x + 16, y + 2, 2, 5, C_BLACK);
    if (pct > 0) {
        int fw = (pct * 14 + 50) / 100;                   /* the inside is 14 px wide */
        if (fw < 1) fw = 1;
        gfx_rect(x + 1, y + 1, fw, 7, pct <= 15 ? C_WINE : C_SHADOW);   /* low: the accent colour */
    }
    if (charging) {                                  /* the bolt, light on the bar (or on the plate when it is empty) */
        gfx_putpixel(x + 8, y + 2, C_LIGHT); gfx_putpixel(x + 7, y + 3, C_LIGHT); gfx_putpixel(x + 6, y + 4, C_LIGHT);
        gfx_hline(x + 6, y + 4, 4, C_LIGHT);
        gfx_putpixel(x + 9, y + 5, C_LIGHT); gfx_putpixel(x + 8, y + 6, C_LIGHT);
    }
}

void statusbar_draw(void)
{
    int x = px, y = py, ty = y + (SB_H - FONT_H) / 2 - 1;
    char num[8];

    if (!placed) return;
    gfx_ui_bar(x, y, SB_W, SB_H);

    icon_usb(x + 8, y + (SB_H - 8) / 2);                                     /* slot 1: USB */
    itoa_small(usb_n, num);
    font_draw(x + 25, ty, num, C_BLACK, 1, 0);
    gfx_vline(x + 41, y + 5, SB_H - 10, C_SHADOW);

    icon_battery(x + 48, y + (SB_H - 9) / 2, batt_pct, batt_chg);             /* slot 2: battery */
    if (batt_pct == SB_BATT_NONE) {
        font_draw(x + 71, ty, "n/a", C_SHADOW, 1, 0);
    } else {
        itoa_small(batt_pct, num);
        int n = 0; while (num[n]) n++;
        num[n++] = '%'; num[n] = 0;
        font_draw(x + 71, ty, num, C_BLACK, 1, 0);
    }
    gfx_vline(x + 104, y + 5, SB_H - 10, C_SHADOW);

    font_draw(x + 104 + (SB_W - 104 - font_width(layout, 1)) / 2, ty, layout, C_BLACK, 1, 0);   /* slot 3: keyboard layout */
}
