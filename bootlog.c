#include <stdarg.h>
#include "bootlog.h"
#include "config.h"
#include "gfx.h"
#include "font.h"
#include "kbd.h"
#include "timer.h"

extern const char *const logo_lines[];       /* build/logo.c, made from assets/logo.txt */
extern const int logo_lines_count;
#define logo_count logo_lines_count

#define MAXL 48
#define LINE_MAX 60
#define LINE_MS 70                           /* the pause between lines (so that they can be read) */
#define MIN_MS 1500                          /* the screen stays at least this long */

static char text[MAXL][LINE_MAX + 1]; static u8 stat[MAXL];
static int nlines, shown, active, enabled = 1, skipped;
static u32 t_begin;

/* ---------- layout ---------- */
static int cell(void) { return gfx_width() >= 1024 ? 16 : 8; }
static int fscale(void) { return cell() / 8; }
static int logo_cols(void) { int m = 0; for (int i = 0; i < logo_count; i++) { int n = 0; while (logo_lines[i][n]) n++; if (n > m) m = n; } return m; }
static int logo_x(void) { return gfx_width() - (logo_cols() + 3) * cell(); }
static int has_logo(void) { return logo_x() >= gfx_width() / 2 && (logo_count + 4) * cell() <= gfx_height(); }
static int logo_y(void) { return (gfx_height() - (logo_count + 3) * cell()) / 2; }

static int reveal_rows;                      /* how many rows of the logo are drawn so far */

static void draw_logo(int rows)
{
    if (!has_logo()) return;
    int x = logo_x(), y = logo_y(), c = cell();
    for (int r = 0; r < logo_count; r++) {
        gfx_rect(x, y + r * c, logo_cols() * c, c, C_BLACK);
        if (r >= rows) continue;
        font_draw_mono(x, y + r * c, logo_lines[r], C_WINE_DIM, fscale(), 0);
    }
    int ty = y + (logo_count + 1) * c;
    font_draw_mono(x, ty, "darcy!", C_LIGHT, fscale(), 0);
    font_draw_mono(x, ty + c, "DarCycle", C_SHADOW, fscale(), 0);
}

static void draw_lines(void)
{
    int c = 8, fsc = 1, x0 = c, w = (has_logo() ? logo_x() : gfx_width()) - 2 * c;     /* the log keeps the small font: a bigger one would cut the lines */
    int rows = (gfx_height() - 2 * c) / c, maxch = w / c;
    int first = shown > rows ? shown - rows : 0;
    gfx_rect(x0, c, w, gfx_height() - 2 * c, C_BLACK);
    for (int i = first; i < shown; i++) {                         /* bottom-anchored: a new line pushes the others up */
        int y = gfx_height() - c - (shown - i) * c;
        static const char *const tag[] = { "OK", "--", "WW", "!!" };
        static const u8 col[] = { C_LIGHT, C_SHADOW, C_WINE_DIM, C_WINE_DIM };
        font_draw_mono(x0, y, "[", C_SHADOW, fsc, 0);
        font_draw_mono(x0 + c * 2, y, tag[stat[i]], col[stat[i]], fsc, 0);
        font_draw_mono(x0 + c * 4, y, "]", C_SHADOW, fsc, 0);
        char buf[LINE_MAX + 1]; int n = 0;
        int avail = maxch - 6;
        for (; text[i][n] && n < avail && n < LINE_MAX; n++) buf[n] = text[i][n];
        if (text[i][n] && n >= 3) { buf[n - 1] = buf[n - 2] = buf[n - 3] = '.'; }       /* too long: cut with ... */
        buf[n] = 0;
        font_draw_mono(x0 + c * 6, y, buf, stat[i] == BL_INFO ? C_SHADOW : C_FACE, fsc, 0);
    }
}

void bootlog_draw(void)
{
    gfx_rect(0, 0, gfx_width(), gfx_height(), C_BLACK);
    draw_logo(reveal_rows);
    draw_lines();
}
void bootlog_reset(void) { nlines = shown = active = skipped = 0; enabled = 1; reveal_rows = 0; }

/* ---------- waiting ---------- */
static void pause_ms(u32 ms)
{
    u32 end = timer_ticks() + ms * TIMER_HZ / 1000;
    while (!skipped && (int)(end - timer_ticks()) > 0) {
        struct key_event e;
        if (kbd_get_event(&e) && e.pressed) { skipped = 1; break; }
#ifdef __i386__
        __asm__ volatile("sti; hlt");
#endif
    }
}

static int total_expected(void) { return 12; }               /* about how many lines a normal boot has: the logo is drawn in proportion */

static void show_one(void)
{
    shown++;
    int target = (int)((long)logo_count * shown / total_expected());
    if (target > logo_count) target = logo_count;
    if (target > reveal_rows) { reveal_rows = target; draw_logo(reveal_rows); }
    draw_lines();
}

void bootlog_line(int st, const char *s)
{
    if (nlines >= MAXL) return;
    int n = 0; for (; s[n] && n < LINE_MAX; n++) text[nlines][n] = s[n];
    text[nlines][n] = 0; stat[nlines] = (u8)st; nlines++;
    if (active && enabled) { show_one(); pause_ms(skipped ? 0 : LINE_MS); }
}

void bootlog_printf(int st, const char *f, ...)
{
    char buf[LINE_MAX + 1]; int k = 0;
    va_list ap; va_start(ap, f);
    for (; *f && k < LINE_MAX; f++) {
        if (*f != '%') { buf[k++] = *f; continue; }
        f++;
        if (*f == 'd') {
            int v = va_arg(ap, int); u32 n = v < 0 ? (u32)-v : (u32)v; char d[11]; int dn = 0;
            if (v < 0 && k < LINE_MAX) buf[k++] = '-';
            if (!n) d[dn++] = '0';
            for (; n; n /= 10) d[dn++] = (char)('0' + n % 10);
            while (dn && k < LINE_MAX) buf[k++] = d[--dn];
        } else if (*f == 's') {
            const char *s = va_arg(ap, const char *);
            for (; s && *s && k < LINE_MAX; s++) buf[k++] = *s;
        } else if (*f == '%') buf[k++] = '%';
        else if (!*f) break;
    }
    va_end(ap);
    buf[k] = 0;
    bootlog_line(st, buf);
}

void bootlog_begin(int on)
{
    enabled = on; active = 1; t_begin = timer_ticks();
    if (!enabled) return;
    gfx_rect(0, 0, gfx_width(), gfx_height(), C_BLACK);
    draw_logo(0);
    int have = nlines; shown = 0;
    for (int i = 0; i < have && !skipped; i++) { show_one(); pause_ms(LINE_MS); }
    if (skipped) { shown = nlines; draw_lines(); }
}

void bootlog_finish(void)
{
    if (!enabled) return;
    u32 end = t_begin + MIN_MS * TIMER_HZ / 1000;
    while (!skipped && (int)(end - timer_ticks()) > 0) {
        u32 el = timer_ticks() - t_begin;                          /* the logo finishes drawing itself while we wait */
        int target = (int)((long)logo_count * el / (MIN_MS * TIMER_HZ / 1000));
        if (target > reveal_rows && target <= logo_count) { reveal_rows = target; draw_logo(reveal_rows); }
        pause_ms(20);
    }
    reveal_rows = logo_count; draw_logo(reveal_rows);
    gfx_rect(0, 0, gfx_width(), gfx_height(), C_BLACK);
}

/* ---------- the setting ---------- */
int bootlog_enabled(void) { return enabled; }
int bootlog_count(void) { return nlines; }
const char *bootlog_text(int i) { return (i >= 0 && i < nlines) ? text[i] : ""; }
int bootlog_status(int i) { return (i >= 0 && i < nlines) ? stat[i] : BL_INFO; }
int bootlog_load_setting(void)
{
    char v[CFG_VAL];
    enabled = !(cfg_get("bootlog", v, sizeof v) && v[0] == 'o' && v[1] == 'f');      /* "off" */
    return enabled;
}
void bootlog_set_enabled(int on) { enabled = on; cfg_set("bootlog", on ? "on" : "off"); }
