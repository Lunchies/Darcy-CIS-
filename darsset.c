#include "darsset.h"
#include "wallpaper.h"
#include "wallstore.h"
#include "gfx.h"
#include "font.h"
#include "settings.h"
#include "fs.h"
#include "bootcfg.h"
#include "bootlog.h"
#include "clockface.h"
#include "acctform.h"

static int sel, top, rows_h;                     /* rows_h: height of the area drawn last (to find the Scaling row) */
static char status[40];
static void (*restart_fn)(void);
void darsset_set_restart(void (*restart)(void)) { restart_fn = restart; }
static int (*theme_get_fn)(void);
static void (*theme_flip)(void);
void darsset_set_theme(int (*get)(void), void (*toggle)(void)) { theme_get_fn = get; theme_flip = toggle; }
static int (*clock_get)(void);
static void (*clock_next)(void);
void darsset_set_clock(int (*get)(void), void (*next)(void)) { clock_get = get; clock_next = next; }

static void scopy(char *d, const char *s, int max) { int i = 0; for (; s[i] && i < max - 1; i++) d[i] = s[i]; d[i] = 0; }
static int slen(const char *s) { int n = 0; while (s[n]) n++; return n; }
static void next_clock(void)
{
    if (!clock_next || !clock_get) return;
    clock_next();
    scopy(status, "Clock: ", 40);
    scopy(status + 7, clockface_style_name(clock_get()), 33);
}

static int rows_visible(int h)
{
    int rh = FONT_H * settings_font_scale() + 4;
    int v = (h - 9 * rh) / rh;                   /* minus the heading, the Account, Theme, Clock, Boot log, Scaling, Screen and Colours rows and the status line */
    return v < 1 ? 1 : v;
}

void darsset_init(void)
{
    sel = wall_current(); top = 0; status[0] = 0;
}

static void keep_visible(int h)
{
    int v = rows_visible(h);
    if (sel < top) top = sel;
    if (sel >= top + v) top = sel - v + 1;
    int max_top = wall_count() - v;
    if (top > max_top) top = max_top;
    if (top < 0) top = 0;
}

static void apply(void)
{
    if (wall_select(sel)) {
        wallstore_save();
        scopy(status, "Applied: ", 40);
        int n = slen(status);
        scopy(status + n, wall_name(sel), 40 - n);
    } else {
        scopy(status, wall_error() ? wall_error() : "Failed", 40);
        sel = wall_current();                    /* it fell back to Default */
    }
}

static void put_mode(char *d, int i)                                   /* "800x600" */
{
    int w = bootcfg_mode_w(i), h = bootcfg_mode_h(i), n = 0;
    char t[8]; int k = 0;
    for (int v = w; v > 0; v /= 10) t[k++] = (char)('0' + v % 10);
    while (k) d[n++] = t[--k];
    d[n++] = 'x';
    for (int v = h; v > 0; v /= 10) t[k++] = (char)('0' + v % 10);
    while (k) d[n++] = t[--k];
    d[n] = 0;
}

static int pending(void) { return bootcfg_available() && (bootcfg_next() != bootcfg_current() || bootcfg_depth_next() != bootcfg_depth_boot()); }

static void screen_text(char *d)                                       /* "800x600", "800x600 > 1024x768" (next start), "(fixed)" */
{
    int cur = bootcfg_current();
    if (cur < 0) { scopy(d, "custom", 32); return; }
    put_mode(d, cur);
    if (!bootcfg_available()) { scopy(d + slen(d), " (fixed)", 32 - slen(d)); return; }
    int nx = bootcfg_next();
    if (nx != cur) { int n = slen(d); d[n++] = ' '; d[n++] = '>'; d[n++] = ' '; put_mode(d + n, nx); }
}

static void next_screen(void)
{
    if (!bootcfg_available()) { scopy(status, gfx_is_vga16() ? "Fixed: plain VGA mode" : "Needs the hard disk image", 40); return; }
    int n = bootcfg_mode_count(), i = bootcfg_next();
    for (int k = 1; k <= n; k++) {
        int j = (i + k) % n;
        if (!bootcfg_mode_ok(j)) continue;
        if (!bootcfg_request(j)) scopy(status, "Cannot save the setting", 40);
        else if (!pending()) scopy(status, "Screen size unchanged", 40);
        else status[0] = 0;                                              /* the bottom line now offers the restart */
        return;
    }
    scopy(status, "No other size fits the RAM", 40);
}

static const char *const depth_names[3] = { "auto", "32-bit", "256" };
static void colours_text(char *d)                                      /* "32-bit (auto)", "256 colours > 32-bit" (next start), "16 colours (fixed)" */
{
    if (gfx_is_vga16()) { scopy(d, "16 colours (fixed)", 32); return; }
    scopy(d, gfx_truecolour() ? "32-bit" : "256 colours", 32);
    int n = slen(d), b = bootcfg_depth_boot(), nx = bootcfg_depth_next();
    if (!bootcfg_available()) { scopy(d + n, " (fixed)", 32 - n); return; }
    if (b == BD_AUTO) { scopy(d + n, " (auto)", 32 - n); n = slen(d); }
    if (nx != b) { d[n++] = ' '; d[n++] = '>'; d[n++] = ' '; scopy(d + n, depth_names[nx], 32 - n); }
}

static void next_colours(void)
{
    if (!bootcfg_available()) { scopy(status, gfx_is_vga16() ? "Fixed: plain VGA mode" : "Needs the hard disk image", 40); return; }
    if (!bootcfg_depth_request((bootcfg_depth_next() + 1) % 3)) scopy(status, "Cannot save the setting", 40);
    else if (!pending()) scopy(status, "Colours unchanged", 40);
    else status[0] = 0;                                                  /* the bottom line now offers the restart */
}

static void do_restart(void)
{
    if (pending() && restart_fn) restart_fn();
}

void darsset_draw(int x, int y, int w, int h)
{
    if (acctform_active()) { acctform_draw(x, y, w, h); rows_h = 0; return; }               /* the account form covers the settings */
    int fs = settings_font_scale();
    int rh = FONT_H * fs + 4, cw = FONT_W * fs;
    rows_h = h;
    keep_visible(h);
    gfx_ui_bar(x, y, w, rh);                                       /* heading */
    font_draw(x + 4, y + 2, "Wallpaper", C_BLACK, fs, w - 8);
    int v = rows_visible(h);
    for (int r = 0; r < v; r++) {
        int i = top + r;
        if (i >= wall_count()) break;
        int yy = y + (r + 1) * rh;
        int kind = wall_kind(i);
        u8 fg = (i == sel) ? C_LIGHT : C_BLACK, tg = (i == sel) ? C_FACE : C_SHADOW;
        if (i == sel) gfx_ui_select(x, yy, w, rh);
        if (i == wall_current()) font_draw(x + 4, yy + 2, "*", fg, fs, 0);        /* in use */
        font_draw(x + 4 + cw * 2, yy + 2, wall_name(i), fg, fs, w - 8 - cw * 2);
        const char *tag = kind == WK_DEFAULT ? "built in" : kind == WK_SOLID ? "colour" : "disk";
        int tw = font_width(tag, fs);
        if (4 + cw * 2 + font_width(wall_name(i), fs) + tw + 12 <= w) font_draw(x + w - 4 - tw, yy + 2, tag, tg, fs, 0);
    }
    int ay = y + h - 8 * rh;                                              /* Account row: click or A opens the account form */
    gfx_ui_bar(x, ay, w, rh);
    font_draw(x + 4, ay + 2, "Account:", C_SHADOW, fs, w - 8);
    font_draw(x + 4 + cw * 10, ay + 2, acctform_summary(), C_BLACK, fs, w - 8 - cw * 10);
    int ty = y + h - 7 * rh;                                              /* Theme row: click or T switches light / dark */
    gfx_ui_bar(x, ty, w, rh);
    font_draw(x + 4, ty + 2, "Theme:", C_SHADOW, fs, w - 8);
    font_draw(x + 4 + cw * 10, ty + 2, theme_get_fn && theme_get_fn() ? "Dark" : "Light", C_BLACK, fs, w - 8 - cw * 10);
    if (4 + cw * 10 + 5 * cw + 3 * cw + 12 <= w) font_draw(x + w - 4 - font_width("[T]", fs), ty + 2, "[T]", C_SHADOW, fs, 0);
    int ly = y + h - 6 * rh;                                               /* Clock row: click or C picks the next face of the Clock */
    gfx_ui_bar(x, ly, w, rh);
    font_draw(x + 4, ly + 2, "Clock:", C_SHADOW, fs, w - 8);
    font_draw(x + 4 + cw * 10, ly + 2, clockface_style_name(clock_get ? clock_get() : 0), C_BLACK, fs, w - 8 - cw * 10);
    if (4 + cw * 10 + 7 * cw + 3 * cw + 12 <= w) font_draw(x + w - 4 - font_width("[C]", fs), ly + 2, "[C]", C_SHADOW, fs, 0);
    int by = y + h - 5 * rh;                                               /* Boot log row: click or B switches the boot screen on / off */
    gfx_ui_bar(x, by, w, rh);
    font_draw(x + 4, by + 2, "Boot log:", C_SHADOW, fs, w - 8);
    font_draw(x + 4 + cw * 10, by + 2, bootlog_enabled() ? "On" : "Off", C_BLACK, fs, w - 8 - cw * 10);
    if (4 + cw * 10 + 3 * cw + 5 * cw + 12 <= w) font_draw(x + w - 4 - font_width("[B]", fs), by + 2, "[B]", C_SHADOW, fs, 0);
    int cy = y + h - 4 * rh;                                               /* Scaling row: click or Tab changes it */
    gfx_ui_bar(x, cy, w, rh);
    font_draw(x + 4, cy + 2, "Scaling:", C_SHADOW, fs, w - 8);
    font_draw(x + 4 + cw * 9, cy + 2, wall_mode_name(wall_mode()), C_BLACK, fs, w - 8 - cw * 9);
    if (4 + cw * 9 + 7 * cw + 6 * cw + 12 <= w) font_draw(x + w - 4 - font_width("[Tab]", fs), cy + 2, "[Tab]", C_SHADOW, fs, 0);
    int ry = y + h - 3 * rh;                                               /* Screen row: click or S changes the size for the next start */
    gfx_ui_bar(x, ry, w, rh);
    font_draw(x + 4, ry + 2, "Screen:", C_SHADOW, fs, w - 8);
    char sv[32]; screen_text(sv);
    font_draw(x + 4 + cw * 9, ry + 2, sv, bootcfg_available() ? C_BLACK : C_SHADOW, fs, w - 8 - cw * 9);
    if (4 + cw * 9 + font_width(sv, fs) + 5 * cw + 12 <= w) font_draw(x + w - 4 - font_width("[S]", fs), ry + 2, "[S]", C_SHADOW, fs, 0);
    int oy = y + h - 2 * rh;                                               /* Colours row: click or D picks auto / 32-bit / 256 colours for the next start */
    gfx_ui_bar(x, oy, w, rh);
    font_draw(x + 4, oy + 2, "Colours:", C_SHADOW, fs, w - 8);
    char ov[32]; colours_text(ov);
    font_draw(x + 4 + cw * 9, oy + 2, ov, bootcfg_available() ? C_BLACK : C_SHADOW, fs, w - 8 - cw * 9);
    if (4 + cw * 9 + font_width(ov, fs) + 5 * cw + 12 <= w) font_draw(x + w - 4 - font_width("[D]", fs), oy + 2, "[D]", C_SHADOW, fs, 0);
    int sy = y + h - rh;                                                  /* status line */
    gfx_ui_bar(x, sy, w, rh);
    const char *msg = status[0] ? status : pending() ? "Click here to restart now" : (!wall_buffer_ok() ? "Disk pictures need more RAM"
                     : (wall_count() <= 6 ? "Pictures: put .WAL in /WALL" : "Click a name to apply"));
    font_draw(x + 4, sy + 2, msg, C_BLACK, fs, w - 8);
}

static void next_mode(void)
{
    wall_set_mode((wall_mode() + 1) % WM_COUNT);
    wallstore_save();
    scopy(status, "Scaling: ", 40);
    scopy(status + 9, wall_mode_name(wall_mode()), 31);
}

static void toggle_theme(void)
{
    if (!theme_flip || !theme_get_fn) return;
    theme_flip();
    scopy(status, theme_get_fn() ? "Theme: Dark" : "Theme: Light", 40);
}

static void toggle_bootlog(void)
{
    bootlog_set_enabled(!bootlog_enabled());
    scopy(status, bootlog_enabled() ? "Boot log: On" : "Boot log: Off", 40);
}

int darsset_click(int rx, int ry)
{
    if (acctform_active()) return acctform_click(rx, ry);
    (void)rx;
    int rh = FONT_H * settings_font_scale() + 4;
    if (rows_h > 0 && ry >= rows_h - rh) { if (!pending()) return 0; do_restart(); return 1; }                /* the status line: "restart now" */
    if (ry >= rows_h - 2 * rh) { next_colours(); return 1; }                         /* the Colours row */
    if (ry >= rows_h - 3 * rh) { next_screen(); return 1; }                          /* the Screen row */
    if (ry >= rows_h - 4 * rh) { next_mode(); return 1; }                            /* the Scaling row */
    if (ry >= rows_h - 5 * rh) { toggle_bootlog(); return 1; }                       /* the Boot log row */
    if (ry >= rows_h - 6 * rh) { next_clock(); return 1; }                           /* the Clock row */
    if (ry >= rows_h - 7 * rh) { toggle_theme(); return 1; }                         /* the Theme row */
    if (ry >= rows_h - 8 * rh) { acctform_open(); return 1; }                        /* the Account row */
    int row = ry / rh - 1;
    if (ry < 0 || row < 0) return 0;
    if (row >= rows_visible(rows_h)) return 0;                            /* below the rows (the status line) */
    int i = top + row;
    if (i >= wall_count()) return 0;
    sel = i;
    apply();
    return 1;
}

int darsset_key(const struct key_event *e)
{
    if (!e->pressed) return 0;
    if (acctform_active()) return acctform_key(e);
    int n = wall_count();
    if (e->code == K_UP && sel > 0) { sel--; status[0] = 0; return 1; }
    if (e->code == K_DOWN && sel < n - 1) { sel++; status[0] = 0; return 1; }
    if (e->code == K_HOME) { sel = 0; status[0] = 0; return 1; }
    if (e->code == K_END) { sel = n - 1; status[0] = 0; return 1; }
    if (e->code == K_TAB) { next_mode(); return 1; }
    if (e->ch == 's' || e->ch == 'S') { next_screen(); return 1; }
    if (e->ch == 'd' || e->ch == 'D') { next_colours(); return 1; }
    if (e->ch == 'b' || e->ch == 'B') { toggle_bootlog(); return 1; }
    if (e->ch == 'c' || e->ch == 'C') { next_clock(); return 1; }
    if (e->ch == 't' || e->ch == 'T') { toggle_theme(); return 1; }
    if (e->ch == 'a' || e->ch == 'A') { acctform_open(); return 1; }
    if ((e->ch == 'r' || e->ch == 'R') && pending()) { do_restart(); return 1; }
    if (e->code == K_ENTER || e->code == K_KPENTER) { apply(); return 1; }
    return 0;
}
