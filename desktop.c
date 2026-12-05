#include "gfx.h"
#include "desktop.h"
#include "font.h"
#include "settings.h"
#include "tiles.h"
#include "programs.h"
#include "wallpaper.h"
#include "clockface.h"
#include "notes.h"
#include "ide.h"
#include "calc.h"
#include "games.h"
#include "statusbar.h"

#define CTX_GAP 6                        /* the separator before Darsset and before Turn Off */

/* Glass style (gfx_glass(): VBE, see gfx.h): blue gradient frames, rounded corners, light menus with a blue selection. */
static const u8 ramp_focus[3] = { C_G_LIGHT, C_G_MID, C_G_DEEP };      /* frame of the focused tile, window titles */
static const u8 ramp_frost[2] = { C_G_FROST1, C_G_FROST2 };            /* frame of the other tiles */
static const u8 ramp_sel[2]   = { C_G_SEL, C_G_DEEP };                 /* selected menu row */
static const u8 ramp_btn[2]   = { C_LIGHT, C_FACE };                   /* button face: glossy top */
static const u8 flat_light[1] = { C_LIGHT };

/* the body of a menu or dialog: a rounded box with the glass outline */
static void glass_panel(int x, int y, int w, int h, const u8 *fill)
{
    gfx_vgrad(x, y, w, h, fill, 1, 1);
    gfx_rbox(x, y, w, h, C_G_EDGE);
}
/* the selected row of a menu */
static void glass_select(int x, int y, int w, int h)
{
    gfx_vgrad(x, y, w, h, ramp_sel, 2, 0);
    gfx_rbox(x, y, w, h, C_G_EDGE);
}

static int ctx_open = 0, ctx_sel = 0, ctx_px = 0, ctx_py = 0;

/* ---------- Notes text (the editor itself is notes.c) ---------- */

int  desktop_notes_key(const struct key_event *e) { return notes_key(e); }
void desktop_notes_set(const char *text, int len) { notes_set(text, len); }
int  desktop_notes_get(char *dst, int max) { return notes_get(dst, max); }

static int title_is(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }

struct view { const char *title; void (*draw)(int, int, int, int); };
static struct view views[4];
static int nviews;

void desktop_set_view(const char *title, void (*draw)(int, int, int, int))
{
    for (int i = 0; i < nviews; i++) if (title_is(views[i].title, title)) { views[i].draw = draw; return; }
    if (nviews < 4) { views[nviews].title = title; views[nviews].draw = draw; nviews++; }
}

/* ---------- small helpers ---------- */

static u32 clk_now_ms;                                  /* the clock animations' time base (desktop_set_now) */

void desktop_set_clock(int day, int month, int hour, int min)
{
    clockface_set_time(day, month, hour, min, clk_now_ms);
}

/* The Clock program: the face (digital, analog, text, balls) is chosen per Clock window; there is only one window for now,
 * so one style. A tile too small for the style shows the digital face (clockface.c). */
static int clk_style = CLK_DIGITAL;
void desktop_set_now(unsigned ms) { clk_now_ms = ms; notes_set_now(ms); ide_set_now(ms); }
int  desktop_clock_style(void) { return clk_style; }
void desktop_set_clock_style(int style) { if (style >= 0 && style < CLK_STYLES) clk_style = style; }
int  desktop_clock_animating(void) { return clockface_animating(clk_now_ms); }

static void clock_draw(int x, int y, int w, int h)
{
    clockface_draw(clk_style, x, y, w, h, clk_now_ms);
}

/* ---------- right-click menu: the "Darcy!" header, three groups (a submenu with their programs), Darsset, Turn Off, Reboot ---------- */

#define SETUP_LABEL "Darsset"
#define CTX_TITLE "Darcy!"
#define CTX_DELAY_MS 250                 /* the pointer must rest on another row this long before an open submenu gives way to it (so a diagonal move to the submenu works) */
static int ctx_sub = -1, ctx_ssel = -1;                 /* the open group (-1 none) and the selected row in its submenu */
static int ctx_pend = -1, ctx_pend_t = 0;               /* a row the pointer is resting on, waiting for CTX_DELAY_MS */
static int ctx_ng(void) { return program_group_count(); }
static int ctx_n(void) { return ctx_ng() + 3; }
static int ctx_setup(void) { return ctx_ng(); }
static int ctx_is_group(int i) { return i >= 0 && i < ctx_ng(); }
int desktop_ctx_sub_program(void)                      /* program index of the selected submenu row, -1 if none */
{
    return ctx_sub >= 0 ? program_group_member(ctx_sub, ctx_ssel) : -1;
}
int  desktop_ctx_group_count(void) { return ctx_ng(); }
int  desktop_ctx_sub(void)          { return ctx_sub; }
int  desktop_ctx_sub_selected(void) { return ctx_ssel; }
static const char *ctx_label(int i)
{
    if (ctx_is_group(i)) return program_group_name(i);
    if (i == ctx_setup()) return SETUP_LABEL;
    return i == ctx_setup() + 1 ? "Turn Off" : "Reboot";
}
static int ctx_hdr_h(int ih) { return ih + 2; }
static int ctx_item_y(int i, int y, int ih) { return y + 3 + ctx_hdr_h(ih) + i * ih + (i >= ctx_setup() ? CTX_GAP : 0) + (i >= ctx_setup() + 1 ? CTX_GAP : 0); }

static void ctx_geom(int *x, int *y, int *w, int *h, int *ih)
{
    int fs = settings_font_scale();
    int maxw = font_width(CTX_TITLE, fs);
    for (int i = 0; i < ctx_n(); i++) {
        int tw = font_width(ctx_label(i), fs);
        if (tw > maxw) maxw = tw;
    }
    *ih = FONT_H * fs + 8;
    *w = maxw + 32;                                      /* room for the arrow of a group / the "open" marker */
    *h = ctx_hdr_h(*ih) + ctx_n() * *ih + 2 * CTX_GAP + 6;
    *x = ctx_px; *y = ctx_py;
    if (*x + *w > gfx_width())  *x = gfx_width() - *w;
    if (*y + *h > gfx_height()) *y = gfx_height() - *h;
    if (*x < 0) *x = 0;
    if (*y < 0) *y = 0;
}

/* the submenu of the open group: beside its row (right of the menu, or left when there is no room), inside the screen */
static int ctx_sub_geom(int *x, int *y, int *w, int *h)
{
    if (ctx_sub < 0) return 0;
    int fs = settings_font_scale(), mx, my, mw, mh, ih;
    ctx_geom(&mx, &my, &mw, &mh, &ih);
    int n = program_group_size(ctx_sub), maxw = 0;
    for (int k = 0; k < n; k++) { int tw = font_width(program_get(program_group_member(ctx_sub, k))->title, fs); if (tw > maxw) maxw = tw; }
    *w = maxw + 32; *h = n * ih + 6;
    *x = mx + mw - 2;
    if (*x + *w > gfx_width()) *x = mx - *w + 2;
    *y = ctx_item_y(ctx_sub, my, ih) - 3;
    if (*y + *h > gfx_height()) *y = gfx_height() - *h;
    if (*y < 0) *y = 0;
    if (*x < 0) *x = 0;
    return 1;
}

static void ctx_reset(void) { ctx_sub = -1; ctx_ssel = -1; ctx_pend = -1; }
void desktop_ctx_open(int px, int py) { ctx_open = 1; ctx_sel = 0; ctx_px = px; ctx_py = py; ctx_reset(); }
void desktop_ctx_close(void)          { ctx_open = 0; ctx_reset(); }
int  desktop_ctx_is_open(void)        { return ctx_open; }
int  desktop_ctx_selected(void)       { return ctx_sel; }
void desktop_ctx_open_sub(int g)      { if (ctx_open && ctx_is_group(g) && program_group_size(g) > 0) { ctx_sel = g; ctx_sub = g; ctx_ssel = 0; ctx_pend = -1; } }
void desktop_ctx_close_sub(void)      { ctx_sub = -1; ctx_ssel = -1; ctx_pend = -1; }
void desktop_ctx_select(int i)        { if (i >= 0 && i < ctx_n()) { if (i != ctx_sel) desktop_ctx_close_sub(); ctx_sel = i; } }
void desktop_ctx_move(int dir)        { int n = ctx_n(); desktop_ctx_close_sub(); ctx_sel = (ctx_sel + dir + n) % n; }
void desktop_ctx_sub_move(int dir)    { int n = ctx_sub >= 0 ? program_group_size(ctx_sub) : 0; if (n) ctx_ssel = (ctx_ssel + dir + n) % n; }
void desktop_ctx_point(int *x, int *y){ *x = ctx_px; *y = ctx_py; }
int  desktop_ctx_count(void)          { return ctx_n(); }
int  desktop_ctx_setup_item(void)     { return ctx_setup(); }
int  desktop_ctx_turn_off_item(void)  { return ctx_setup() + 1; }
int  desktop_ctx_reboot_item(void)    { return ctx_setup() + 2; }

int desktop_hit_ctx_item(int px, int py)               /* a row of the main list (not the header, not the submenu) */
{
    if (!ctx_open) return -1;
    int x, y, w, h, ih;
    ctx_geom(&x, &y, &w, &h, &ih);
    if (px < x + 3 || px >= x + w - 3) return -1;
    for (int i = 0; i < ctx_n(); i++) {
        int iy = ctx_item_y(i, y, ih);
        if (py >= iy && py < iy + ih) return i;
    }
    return -1;
}
int desktop_hit_ctx_sub(int px, int py)                /* a row of the open submenu, -1 elsewhere */
{
    int x, y, w, h, ih, mx, my, mw, mh;
    if (!ctx_open || !ctx_sub_geom(&x, &y, &w, &h)) return -1;
    ctx_geom(&mx, &my, &mw, &mh, &ih);
    if (px < x + 3 || px >= x + w - 3) return -1;
    int n = program_group_size(ctx_sub);
    for (int k = 0; k < n; k++) { int iy = y + 3 + k * ih; if (py >= iy && py < iy + ih) return k; }
    return -1;
}
int desktop_ctx_hit_panel(int px, int py)              /* 1 when (px,py) is on the menu or its submenu at all (header and gaps included) */
{
    int x, y, w, h, ih;
    if (!ctx_open) return 0;
    ctx_geom(&x, &y, &w, &h, &ih);
    if (px >= x && px < x + w && py >= y && py < y + h) return 1;
    if (ctx_sub_geom(&x, &y, &w, &h) && px >= x && px < x + w && py >= y && py < y + h) return 1;
    return 0;
}

/* The pointer at (px,py): selects the row under it. A group row opens its submenu; the submenu rows follow the pointer. While a submenu is
 * open another main row is taken only after the pointer has rested on it for CTX_DELAY_MS (desktop_ctx_tick finishes the move). 1 = redraw. */
int desktop_ctx_hover(int px, int py, unsigned now)
{
    if (!ctx_open) return 0;
    int sr = desktop_hit_ctx_sub(px, py), it = desktop_hit_ctx_item(px, py), redraw = 0;
    if (sr >= 0) { ctx_pend = -1; if (sr != ctx_ssel) { ctx_ssel = sr; redraw = 1; } return redraw; }
    if (it < 0) { ctx_pend = -1; return 0; }
    if (it == ctx_sel && (ctx_sub >= 0 || !ctx_is_group(it))) { ctx_pend = -1; return 0; }
    if (ctx_sub >= 0 && it != ctx_sel) {                                   /* another row while a submenu is open: wait a moment */
        if (ctx_pend != it) { ctx_pend = it; ctx_pend_t = (int)now; }
        return desktop_ctx_tick(now);
    }
    ctx_pend = -1;
    desktop_ctx_select(it);
    if (ctx_is_group(it)) desktop_ctx_open_sub(it);
    return 1;
}
int desktop_ctx_tick(unsigned now)                     /* the waiting move of desktop_ctx_hover, once its time is up; 1 = redraw */
{
    if (!ctx_open || ctx_pend < 0 || (int)now - ctx_pend_t < CTX_DELAY_MS) return 0;
    int it = ctx_pend; ctx_pend = -1;
    desktop_ctx_select(it);
    if (ctx_is_group(it)) desktop_ctx_open_sub(it);
    return 1;
}

static void ctx_panel(int x, int y, int w, int h)
{
    if (gfx_glass()) glass_panel(x, y, w, h, flat_light);
    else { gfx_rect(x, y, w, h, C_FACE); gfx_bevel(x, y, w, h, 1); }
}
static void ctx_row(int x, int iy, int w, int ih, const char *label, int sel, int fs)
{
    u8 fg = sel ? C_LIGHT : C_BLACK;
    if (sel) { if (gfx_glass()) glass_select(x + 3, iy, w - 6, ih); else gfx_rect(x + 3, iy, w - 6, ih, C_DARK); }
    font_draw(x + 8, iy + 4, label, fg, fs, 0);
}

static void ctx_draw(void)
{
    int fs = settings_font_scale();
    int x, y, w, h, ih;
    ctx_geom(&x, &y, &w, &h, &ih);
    int glass = gfx_glass();
    ctx_panel(x, y, w, h);
    if (glass) gfx_vgrad(x + 3, y + 3, w - 6, ctx_hdr_h(ih), ramp_focus, 3, 0);          /* the "Darcy!" header: blue, not selectable */
    else gfx_rect(x + 3, y + 3, w - 6, ctx_hdr_h(ih), C_WINE);
    font_draw(x + 8, y + 3 + (ctx_hdr_h(ih) - FONT_H * fs) / 2, CTX_TITLE, C_LIGHT, fs, 0);
    for (int i = 0; i < ctx_n(); i++) {
        int iy = ctx_item_y(i, y, ih);
        if (i == ctx_setup() || i == ctx_setup() + 1) {   /* separators before Darsset and before Turn Off */
            gfx_hline(x + 4, iy - CTX_GAP / 2 - 1, w - 8, glass ? C_G_FROST2 : C_SHADOW);
            gfx_hline(x + 4, iy - CTX_GAP / 2, w - 8, glass ? C_G_FROST1 : C_LIGHT);
        }
        ctx_row(x, iy, w, ih, ctx_label(i), i == ctx_sel, fs);
        u8 fg = (i == ctx_sel) ? C_LIGHT : C_BLACK;
        if (ctx_is_group(i)) {                                           /* the arrow: a submenu follows */
            int ax = x + w - 14, ay = iy + ih / 2 - 3;
            for (int k = 0; k < 4; k++) gfx_rect(ax + k, ay + k, 1, 7 - 2 * k, fg);
        } else if (i == ctx_setup() && tiles_find("Darsset") >= 0)
            font_draw(x + w - 8 - FONT_W * fs, iy + 4, "*", fg, fs, 0);   /* already open */
    }
    int sx, sy, sw, sh;
    if (ctx_sub_geom(&sx, &sy, &sw, &sh)) {
        ctx_panel(sx, sy, sw, sh);
        int n = program_group_size(ctx_sub);
        for (int k = 0; k < n; k++) {
            int p = program_group_member(ctx_sub, k), iy = sy + 3 + k * ih;
            ctx_row(sx, iy, sw, ih, program_get(p)->title, k == ctx_ssel, fs);
            if (program_is_open(p)) font_draw(sx + sw - 8 - FONT_W * fs, iy + 4, "*", k == ctx_ssel ? C_LIGHT : C_BLACK, fs, 0);
        }
    }
}

/* ---------- program menu (right-click on a program): name, Move, Change Size, Reset Size, Close Program ---------- */

static int pctx_open = 0, pctx_tile = -1, pctx_sel = 0, pctx_px = 0, pctx_py = 0;
static int pctx_items[PCTX_MAX], pctx_n, pctx_extras;       /* the rows (PCTX_* ids); the first pctx_extras belong to the program (Notes) */
static const char *pctx_text(int id)
{
    static const char *const l[PCTX_MAX] = { "Move", "Change Size", "Reset Size", "Close Program", "Save as text...", "Clean all", "Start New", "Full Screen" };
    if (id == PCTX_FULL && desktop_fullscreen_tile() >= 0) return "Exit Full Screen";
    return (id >= 0 && id < PCTX_MAX) ? l[id] : "";
}

static const char *pctx_name(void)
{
    const struct tile *t = tiles_get(pctx_tile);
    return t ? t->title : "";
}

static void pctx_build(void)
{
    pctx_n = 0; pctx_extras = 0;
    if (title_is(pctx_name(), "Notes")) { pctx_items[pctx_n++] = PCTX_SAVEAS; pctx_items[pctx_n++] = PCTX_CLEAN; pctx_items[pctx_n++] = PCTX_NEW; pctx_extras = 3; }
    if (desktop_fullscreen_tile() >= 0) {                /* full screen: moving and resizing make no sense, only the way out */
        pctx_items[pctx_n++] = PCTX_FULL; pctx_items[pctx_n++] = PCTX_CLOSE;
        return;
    }
    pctx_items[pctx_n++] = PCTX_MOVE; pctx_items[pctx_n++] = PCTX_SIZE; pctx_items[pctx_n++] = PCTX_RESET;
    pctx_items[pctx_n++] = PCTX_FULL; pctx_items[pctx_n++] = PCTX_CLOSE;
}
static int pctx_pos(int id) { for (int i = 0; i < pctx_n; i++) if (pctx_items[i] == id) return i; return -1; }

/* rows: 0 = name header, then the items (row = position + 1); a separator sits before the standard items when the program has its own,
 * and before Close Program (the last item) */
static int pctx_row_y(int row, int y, int ih)
{
    return y + 3 + row * ih + (pctx_extras && row > pctx_extras ? CTX_GAP : 0) + (row >= pctx_n ? CTX_GAP : 0);
}

static void pctx_geom(int *x, int *y, int *w, int *h, int *ih)
{
    int fs = settings_font_scale();
    int maxw = font_width(pctx_name(), fs);
    for (int i = 0; i < pctx_n; i++) {
        int tw = font_width(pctx_text(pctx_items[i]), fs);
        if (tw > maxw) maxw = tw;
    }
    *ih = FONT_H * fs + 8;
    *w = maxw + 24;
    *h = (pctx_n + 1) * *ih + CTX_GAP * (pctx_extras ? 2 : 1) + 6;
    *x = pctx_px; *y = pctx_py;
    if (*x + *w > gfx_width())  *x = gfx_width() - *w;
    if (*y + *h > gfx_height()) *y = gfx_height() - *h;
    if (*x < 0) *x = 0;
    if (*y < 0) *y = 0;
}

void desktop_pctx_open(int tile, int px, int py)
{
    if (!tiles_get(tile)) return;
    pctx_open = 1; pctx_tile = tile; pctx_sel = PCTX_MOVE; pctx_px = px; pctx_py = py;
    pctx_build();
    if (pctx_pos(pctx_sel) < 0) pctx_sel = pctx_items[pctx_extras];      /* full screen: Move is not there, start on the first standard item */
}
void desktop_pctx_close(void)   { pctx_open = 0; }
int  desktop_pctx_is_open(void) { return pctx_open; }
int  desktop_pctx_tile(void)    { return pctx_tile; }
int  desktop_pctx_selected(void){ return pctx_sel; }
void desktop_pctx_select(int id){ if (pctx_pos(id) >= 0) pctx_sel = id; }
void desktop_pctx_move(int dir) { if (pctx_n <= 0) return; int p = pctx_pos(pctx_sel); if (p < 0) p = 0; pctx_sel = pctx_items[(p + dir + pctx_n) % pctx_n]; }

int desktop_hit_pctx_item(int px, int py)
{
    if (!pctx_open) return -1;
    int x, y, w, h, ih;
    pctx_geom(&x, &y, &w, &h, &ih);
    if (px < x + 3 || px >= x + w - 3) return -1;
    for (int i = 0; i < pctx_n; i++) {
        int iy = pctx_row_y(i + 1, y, ih);
        if (py >= iy && py < iy + ih) return pctx_items[i];
    }
    return -1;
}

static void pctx_draw(void)
{
    int fs = settings_font_scale();
    int x, y, w, h, ih;
    pctx_geom(&x, &y, &w, &h, &ih);
    int glass = gfx_glass();
    if (glass) {
        glass_panel(x, y, w, h, flat_light);
        gfx_vgrad(x + 3, y + 3, w - 6, ih, ramp_focus, 3, 0);       /* the program's name on glass */
        gfx_hline(x + 4, y + 4, w - 8, C_G_HI);
    } else {
        gfx_rect(x, y, w, h, C_FACE);
        gfx_bevel(x, y, w, h, 1);
        gfx_rect(x + 3, y + 3, w - 6, ih, C_WINE);                   /* the program's name, not selectable */
    }
    font_draw(x + 8, y + 3 + 4, pctx_name(), C_LIGHT, fs, w - 16);
    for (int i = 0; i < pctx_n; i++) {
        int iy = pctx_row_y(i + 1, y, ih);
        if (i == pctx_n - 1 || (pctx_extras && i == pctx_extras)) {
            gfx_hline(x + 4, iy - CTX_GAP / 2 - 1, w - 8, glass ? C_G_FROST2 : C_SHADOW);
            gfx_hline(x + 4, iy - CTX_GAP / 2, w - 8, glass ? C_G_FROST1 : C_LIGHT);
        }
        int id = pctx_items[i];
        u8 fg = (id == pctx_sel) ? C_LIGHT : C_BLACK;
        if (id == pctx_sel) { if (glass) glass_select(x + 3, iy, w - 6, ih); else gfx_rect(x + 3, iy, w - 6, ih, C_DARK); }
        font_draw(x + 8, iy + 4, pctx_text(id), fg, fs, 0);
    }
}

/* ---------- tiles ---------- */

/* One tile: no title bar. A thin border carries the focus colour (wine red when focused, dim wine otherwise),
 * the program fills the rest, and the corner grip resizes. */
static void tile_draw(int idx)
{
    const struct tile *t = tiles_get(idx);
    const char *title = t->title;
    int x = t->x, y = t->y, w = t->w, h = t->h;
    int foc = tiles_focus() == idx, glass = gfx_glass();
    int full = idx == desktop_fullscreen_tile();           /* full screen: no frame, no grip, no bevel, the program gets every pixel */
    if (full) { /* nothing around the client area */ }
    else if (glass) {                                     /* a gradient frame with rounded corners, a light line under the top edge */
        gfx_vgrad(x, y, w, h, foc ? ramp_focus : ramp_frost, foc ? 3 : 2, 1);
        gfx_rbox(x, y, w, h, C_G_EDGE);
        if (foc) gfx_hline(x + 3, y + 1, w - 6, C_G_HI);
    } else gfx_rect(x, y, w, h, foc ? C_WINE : C_WINE_DIM);
    int cx, cy, cw, ch;
    desktop_tile_client(idx, &cx, &cy, &cw, &ch);
    gfx_rect(cx, cy, cw, ch, C_LIGHT);
    if (!full) gfx_bevel(cx - 1, cy - 1, cw + 2, ch + 2, 0);       /* sunken client area */
    if (title_is(title, "Notes")) notes_draw(cx, cy, cw, ch, tiles_focus() == idx);
    else if (title_is(title, "Pcodixed")) ide_draw(cx, cy, cw, ch, tiles_focus() == idx);
    else if (title_is(title, "Clock")) clock_draw(cx, cy, cw, ch);
    else if (title_is(title, "Calc")) calc_draw(cx, cy, cw, ch);
    else if (title_is(title, "TicTacToe")) ttt_draw(cx, cy, cw, ch);
    else if (title_is(title, "Miner")) miner_draw(cx, cy, cw, ch);
    else for (int i = 0; i < nviews; i++) if (title_is(views[i].title, title) && views[i].draw) views[i].draw(cx, cy, cw, ch);

    if (full) return;
    /* resize grip in the bottom-right corner (on a small face-coloured square so the dots stay readable; on glass the dots sit on the frame) */
    if (!glass) gfx_rect(x + w - 13, y + h - 13, 9, 9, C_FACE);
    for (int j = 0; j < 4; j++)
        for (int i = 0; i < 4; i++)
            if (i + j >= 3 && ((i + j) & 1)) {
                gfx_putpixel(x + w - 12 + i * 2,     y + h - 12 + j * 2,     glass ? C_G_EDGE : C_SHADOW);
                gfx_putpixel(x + w - 12 + i * 2 + 1, y + h - 12 + j * 2 + 1, glass ? C_G_HI : C_LIGHT);
            }
}

/* ---------- full screen ---------- */

static const char *fs_title = 0;                       /* the full-screen program, by title (tile indexes shift when a tile closes) */

int desktop_fullscreen_tile(void)
{
    if (!fs_title) return -1;
    int i = tiles_find(fs_title);
    if (i < 0) fs_title = 0;                            /* the program was closed: the mode ends with it */
    return i;
}
void desktop_fullscreen_exit(void) { fs_title = 0; }
void desktop_fullscreen_toggle(int tile)
{
    const struct tile *t = tiles_get(tile);
    if (!t) return;
    if (desktop_fullscreen_tile() == tile) fs_title = 0;
    else { fs_title = t->title; tiles_set_focus(tile); }
}

void desktop_tile_client(int idx, int *x, int *y, int *w, int *h)
{
    const struct tile *t = tiles_get(idx);
    if (!t) { *x = *y = *w = *h = 0; return; }
    if (idx == desktop_fullscreen_tile()) { *x = 0; *y = 0; *w = gfx_width(); *h = gfx_height(); return; }
    *x = t->x + tiles_border();
    *y = t->y + tiles_border();
    *w = t->w - 2 * tiles_border();
    *h = t->h - 2 * tiles_border();
}

/* Target rectangle while a tile is being moved/resized. Hatched = locked (the place is taken). */
static void ghost_draw(void)
{
    int x, y, w, h, valid;
    if (!tiles_ghost(&x, &y, &w, &h, &valid)) return;
    if (!valid) gfx_hatch(x, y, w, h, C_DARK);
    gfx_bevel(x, y, w, h, valid);                         /* raised frame = free, sunken = locked */
    gfx_rect(x, y, w, 1, C_BLACK); gfx_rect(x, y + h - 1, w, 1, C_BLACK);
    gfx_rect(x, y, 1, h, C_BLACK); gfx_rect(x + w - 1, y, 1, h, C_BLACK);
}

/* ---------- message box ---------- */

static int dlg_kind, dlg_secs;
static const char *dlg_l1 = "", *dlg_l2 = "";

void desktop_dialog(int kind, const char *l1, const char *l2, int secs) { dlg_kind = kind; dlg_l1 = l1; dlg_l2 = l2; dlg_secs = secs; }
void desktop_dialog_secs(int secs) { dlg_secs = secs; }
void desktop_dialog_close(void)    { dlg_kind = DLG_NONE; }
int  desktop_dialog_kind(void)     { return dlg_kind; }

static int dlg_text_w(const char *t, int fs) { return font_width(t, fs); }

/* box, then the two buttons (b1 left or alone, b2 right); all in pixels */
static void dlg_geom(int *x, int *y, int *w, int *h, int *b1x, int *b2x, int *by, int *bw, int *bh)
{
    int fs = settings_font_scale(), cw = FONT_W * fs, rh = FONT_H * fs + 6;
    int tw = dlg_text_w(dlg_l1, fs), t2 = dlg_text_w(dlg_l2, fs), t3 = 20 * cw;
    if (t2 > tw) tw = t2;
    if (dlg_kind == DLG_CONFIRM && t3 > tw) tw = t3;
    *bw = 9 * cw; *bh = rh + 4;
    *w = tw + 4 * cw; if (*w < 2 * *bw + 6 * cw) *w = 2 * *bw + 6 * cw;
    *h = 5 * rh + *bh + 16;
    if (*w > gfx_width()) *w = gfx_width();
    *x = (gfx_width() - *w) / 2; *y = (gfx_height() - *h) / 2;
    if (*x < 0) *x = 0;
    if (*y < 0) *y = 0;
    *by = *y + *h - *bh - 8;
    if (dlg_kind == DLG_CONFIRM) { *b1x = *x + *w / 2 - *bw - 8; *b2x = *x + *w / 2 + 8; }
    else { *b1x = *x + (*w - *bw) / 2; *b2x = -1; }
}

int desktop_dialog_hit(int px, int py)
{
    if (!dlg_kind) return 0;
    int x, y, w, h, b1, b2, by, bw, bh;
    dlg_geom(&x, &y, &w, &h, &b1, &b2, &by, &bw, &bh);
    if (py < by || py >= by + bh) return 0;
    if (px >= b1 && px < b1 + bw) return 1;
    if (b2 >= 0 && px >= b2 && px < b2 + bw) return 2;
    return 0;
}

static void dlg_button(int x, int y, int w, int h, const char *t, int fs)
{
    if (gfx_glass()) {                                    /* a glossy button: light top, face-coloured bottom */
        gfx_vgrad(x + 2, y + 2, w - 4, h - 4, ramp_btn, 2, 0);
        gfx_bevel(x, y, w, h, 1);
    } else {
        gfx_rect(x, y, w, h, C_FACE);
        gfx_bevel(x, y, w, h, 1);
    }
    font_draw(x + (w - font_width(t, fs)) / 2, y + (h - FONT_H * fs) / 2, t, C_BLACK, fs, 0);
}

static void dlg_draw(void)
{
    int fs = settings_font_scale(), rh = FONT_H * fs + 6;
    int x, y, w, h, b1, b2, by, bw, bh;
    dlg_geom(&x, &y, &w, &h, &b1, &b2, &by, &bw, &bh);
    if (gfx_glass()) {                                    /* glass frame with the title on it, the text area as a face-coloured panel */
        gfx_vgrad(x, y, w, h, ramp_focus, 3, 1);
        gfx_rbox(x, y, w, h, C_G_EDGE);
        gfx_hline(x + 3, y + 1, w - 6, C_G_HI);
        gfx_rect(x + 4, y + 4 + rh, w - 8, h - 8 - rh, C_FACE);
        gfx_bevel(x + 3, y + 3 + rh, w - 6, h - 6 - rh, 0);
    } else {
        gfx_rect(x, y, w, h, C_FACE);
        gfx_bevel(x, y, w, h, 1);
        gfx_rect(x + 3, y + 3, w - 6, rh, C_WINE);                          /* a title strip in the system's accent colour */
    }
    font_draw(x + 8, y + 3 + (rh - FONT_H * fs) / 2, dlg_kind == DLG_CONFIRM ? "Screen size" : "Darsset", C_LIGHT, fs, w - 16);
    font_draw(x + 12, y + 8 + 2 * rh - rh / 2, dlg_l1, C_BLACK, fs, w - 24);
    font_draw(x + 12, y + 8 + 3 * rh - rh / 2, dlg_l2, C_BLACK, fs, w - 24);
    if (dlg_kind == DLG_CONFIRM) {
        char t[24] = "Reverting in ";
        int n = 13, v = dlg_secs < 0 ? 0 : dlg_secs;
        if (v >= 100) t[n++] = (char)('0' + v / 100 % 10);
        if (v >= 10) t[n++] = (char)('0' + v / 10 % 10);
        t[n++] = (char)('0' + v % 10); t[n++] = ' '; t[n++] = 's'; t[n] = 0;
        font_draw(x + 12, y + 8 + 4 * rh - rh / 2, t, C_SHADOW, fs, w - 24);
        dlg_button(b1, by, bw, bh, "Keep", fs);
        dlg_button(b2, by, bw, bh, "Revert", fs);
    } else {
        dlg_button(b1, by, bw, bh, "OK", fs);
    }
}

/* ---------- whole screen ---------- */

void desktop_draw(void)
{
    int fsi = desktop_fullscreen_tile();
    if (fsi >= 0) tile_draw(fsi);                         /* full screen: only that program (it covers the wallpaper and the other tiles) */
    else {
        wall_draw();                                      /* the wallpaper: a picture or a plain colour (wallpaper.c) */
        for (int i = 0; i < tiles_count(); i++) tile_draw(i);
        statusbar_draw();                                 /* the small plate: USB, battery, keyboard layout (M32); hidden in full screen */
        ghost_draw();
    }

    if (ctx_open) ctx_draw();
    if (pctx_open) pctx_draw();
    if (dlg_kind) dlg_draw();
}

void desktop_safe_screen(void)
{
    int fs = settings_font_scale();
    const char *a = "It is now safe to turn off";
    const char *b = "your computer.";
    int sw = gfx_width(), sh = gfx_height();
    int ty = sh / 2 - FONT_H * fs - 4;
    gfx_rect(0, 0, sw, sh, C_BLACK);
    font_draw((sw - font_width(a, fs)) / 2, ty, a, C_LIGHT, fs, 0);
    font_draw((sw - font_width(b, fs)) / 2, ty + FONT_H * fs + 8, b, C_LIGHT, fs, 0);
}
