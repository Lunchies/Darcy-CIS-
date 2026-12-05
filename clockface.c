#include "clockface.h"
#include "gfx.h"
#include "font.h"

static int cur_day = 1, cur_mon = 1, cur_hour = 0, cur_min = 0;
static int old_hour = 0, old_min = 0;
static u32 changed_at;
static int have_time;

void clockface_set_time(int day, int month, int hour, int min, u32 now_ms)
{
    cur_day = day; cur_mon = month;
    if (!have_time) { have_time = 1; cur_hour = old_hour = hour; cur_min = old_min = min; changed_at = now_ms - 100000u; return; }
    if (hour != cur_hour || min != cur_min) {
        old_hour = cur_hour; old_min = cur_min;
        cur_hour = hour; cur_min = min;
        changed_at = now_ms;
    }
}

int clockface_animating(u32 now_ms) { return have_time && now_ms - changed_at <= CLK_ANIM_MS + CLK_STEP_MS; }

/* animation progress 0..256 (eased out); 256 = finished */
static int progress(u32 now_ms)
{
    u32 e = now_ms - changed_at;
    if (e >= CLK_ANIM_MS) return 256;
    int p = (int)(e * 256u / CLK_ANIM_MS);
    int q = 256 - p;
    return 256 - q * q / 256;
}

const char *clockface_style_name(int s)
{
    static const char *const n[CLK_STYLES] = { "digital", "analog", "text", "balls", "segments" };
    return (s >= 0 && s < CLK_STYLES) ? n[s] : n[0];
}
int clockface_style_from_name(const char *name)
{
    for (int s = 0; s < CLK_STYLES; s++) {
        const char *a = clockface_style_name(s), *b = name;
        while (*a && *a == *b) { a++; b++; }
        if (!*a && !*b) return s;
    }
    return -1;
}
int clockface_next(int s) { return (s + 1) % CLK_STYLES; }

/* ---------- small drawing helpers (palette indices 0..7 only) ---------- */

static int isqrt(int v) { int r = 0; while ((r + 1) * (r + 1) <= v) r++; return r; }

static void disc(int cx, int cy, int r, u8 c)
{
    if (r < 0) return;
    for (int dy = -r; dy <= r; dy++) {
        int dx = isqrt(r * r + r - dy * dy);               /* +r: a rounder small disc */
        gfx_hline(cx - dx, cy + dy, 2 * dx + 1, c);
    }
}

static void line(int x0, int y0, int x1, int y1, int t, u8 c)
{
    int dx = x1 > x0 ? x1 - x0 : x0 - x1, dy = y1 > y0 ? y0 - y1 : y1 - y0;     /* dy <= 0 */
    int sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        gfx_rect(x0 - t / 2, y0 - t / 2, t, t, c);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static const short sin_tab[91] = {
    0,17,35,52,70,87,105,122,139,156,174,191,208,225,242,259,276,292,309,326,342,358,375,391,407,423,438,454,469,485,500,
    515,530,545,559,574,588,602,616,629,643,656,669,682,695,707,719,731,743,755,766,777,788,799,809,819,829,839,848,857,866,
    875,883,891,899,906,914,921,927,934,940,946,951,956,961,966,970,974,978,982,985,988,990,993,995,996,998,999,999,1000,1000 };

static int sin1k(int deg)                              /* sine of an angle in degrees, times 1000 */
{
    deg %= 360; if (deg < 0) deg += 360;
    if (deg <= 90)  return sin_tab[deg];
    if (deg <= 180) return sin_tab[180 - deg];
    if (deg <= 270) return -sin_tab[deg - 180];
    return -sin_tab[360 - deg];
}
static int cos1k(int deg) { return sin1k(deg + 90); }

static int slen(const char *s) { int n = 0; while (s[n]) n++; return n; }

static void two(char *d, int v) { d[0] = (char)('0' + (v / 10) % 10); d[1] = (char)('0' + v % 10); }

/* ---------- text clock ---------- */

static const char *const hour_name[13] = { "twelve", "one", "two", "three", "four", "five", "six", "seven", "eight", "nine", "ten", "eleven", "twelve" };

static void put(char *d, int n, int *k, const char *s) { while (*s && *k < n - 1) d[(*k)++] = *s++; }

void clockface_phrase(char *out, int n, int hour, int min)
{
    int k = 0;
    int slot = (min + 2) / 5;                          /* nearest five minutes, 0..12 */
    int rem = min - slot * 5;                          /* -2..+2 */
    int h = hour;
    if (slot > 6) h++;                                 /* "to": the next hour */
    h %= 24;
    if (rem > 0) put(out, n, &k, "just after ");
    else if (rem < 0) put(out, n, &k, "almost ");
    if (slot == 0 || slot == 12) {
        if (slot == 12) { /* h already advanced */ }
        if (h == 0) put(out, n, &k, "midnight");
        else if (h == 12) put(out, n, &k, "noon");
        else { put(out, n, &k, hour_name[h % 12]); put(out, n, &k, " o'clock"); }
    } else {
        static const char *const part[13] = { "", "five past ", "ten past ", "quarter past ", "twenty past ", "twenty-five past ",
            "half past ", "twenty-five to ", "twenty to ", "quarter to ", "ten to ", "five to ", "" };
        put(out, n, &k, part[slot]);
        put(out, n, &k, hour_name[h % 12]);
    }
    out[k] = 0;
    if (out[0] >= 'a' && out[0] <= 'z') out[0] = (char)(out[0] - 32);
}

/* ---------- digital ---------- */

static int digital_scale(int w, int h)
{
    int sc = 3;
    while (sc > 1 && (FONT_W * 5 * sc > w - 4 || FONT_H * sc + FONT_H + 12 > h)) sc--;
    return sc;
}

static void draw_digital(int x, int y, int w, int h, u32 now)
{
    char date[6] = "00/00", time[6] = "00:00", old[6] = "00:00";
    two(date, cur_day); two(date + 3, cur_mon);
    two(time, cur_hour); two(time + 3, cur_min);
    two(old, old_hour); two(old + 3, old_min);
    int sc = digital_scale(w, h);
    int th = FONT_H * sc, dh = FONT_H, cw = FONT_W * sc;
    int ty = y + (h - (th + 6 + dh)) / 2;
    int tx = x + (w - cw * 5) / 2;
    int p = progress(now);
    for (int i = 0; i < 5; i++) {
        char s[2] = { time[i], 0 };
        if (p < 256 && time[i] != old[i]) {              /* a changed digit drops in, wine red, and settles to black */
            int dy = -(256 - p) * (th / 2) / 256;
            font_draw(tx + i * cw + (cw - font_width(s, sc)) / 2, ty + dy, s, p < 160 ? C_WINE : C_BLACK, sc, 0);
        } else {
            font_draw(tx + i * cw + (cw - font_width(s, sc)) / 2, ty, s, C_BLACK, sc, 0);
        }
    }
    font_draw(x + (w - font_width(date, 1)) / 2, ty + th + 6, date, C_BLACK, 1, 0);
}

/* ---------- date line under the other styles ---------- */

static int date_room(int h) { return h >= 96 ? FONT_H + 6 : 0; }

static void draw_date(int x, int y, int w, int h)
{
    char date[6] = "00/00";
    two(date, cur_day); two(date + 3, cur_mon);
    font_draw(x + (w - font_width(date, 1)) / 2, y + h - FONT_H - 3, date, C_SHADOW, 1, 0);
}

/* ---------- analog ---------- */

static void hand(int cx, int cy, int deg, int len, int t, u8 c)
{
    line(cx, cy, cx + len * sin1k(deg) / 1000, cy - len * cos1k(deg) / 1000, t, c);
}

static void draw_analog(int x, int y, int w, int h, u32 now)
{
    int room = date_room(h);
    int hh = h - room;
    int r = (w < hh ? w : hh) / 2 - 3;
    int cx = x + w / 2, cy = y + hh / 2;
    disc(cx, cy, r, C_DARK);
    disc(cx, cy, r - 2, C_LIGHT);
    for (int i = 0; i < 12; i++) {
        int a = i * 30, big = (i % 3) == 0;
        int r0 = r - 3 - (big ? 6 : 3);
        int r1 = r - 4;
        if (r < 30) r0 = r - 3 - (big ? 3 : 1);
        line(cx + r0 * sin1k(a) / 1000, cy - r0 * cos1k(a) / 1000, cx + r1 * sin1k(a) / 1000, cy - r1 * cos1k(a) / 1000, big ? 2 : 1, big ? C_BLACK : C_SHADOW);
    }
    /* angles in tenths of a degree: the minute hand glides from its old place to the new one */
    int p = progress(now);
    int m_old = old_min * 60, m_new = cur_min * 60;
    if (m_new < m_old) m_new += 3600;                    /* 59 -> 0 goes forward */
    int m_ang10 = m_old + (m_new - m_old) * p / 256;
    int h_old = (old_hour % 12) * 300 + old_min * 5, h_new = (cur_hour % 12) * 300 + cur_min * 5;
    if (h_new < h_old) h_new += 3600;
    int h_ang10 = h_old + (h_new - h_old) * p / 256;
    hand(cx, cy, h_ang10 / 10, r * 5 / 10, 3, C_BLACK);
    hand(cx, cy, m_ang10 / 10, r * 8 / 10, 2, C_DARK);
    disc(cx, cy, 2, C_WINE);
    if (room) draw_date(x, y, w, h);
}

/* ---------- text ---------- */

static int wrap(const char *s, int maxw, int sc, int *start, int *len, int maxl)
{
    int n = 0, i = 0, L = slen(s);
    while (i < L && n < maxl) {
        int j = i, last = -1;
        while (j <= L) {
            if (j == L || s[j] == ' ') {
                if (font_width_n(s + i, j - i, sc) <= maxw) last = j; else break;
                if (j == L) break;
            }
            j++;
        }
        if (last < 0) return -1;                         /* one word does not fit */
        start[n] = i; len[n] = last - i; n++;
        i = last + 1;
    }
    return i >= L ? n : -1;
}

static int text_layout(const char *s, int w, int h, int *sc_out, int *start, int *len)
{
    for (int pass = 0; pass < 2; pass++)                 /* first the biggest letters that make at most 3 lines, then any that fit */
        for (int sc = 3; sc >= 1; sc--) {
            int n = wrap(s, w - 8, sc, start, len, 6);
            if (n > 0 && (pass || n <= 3) && n * (FONT_H * sc + 3) <= h - 4) { *sc_out = sc; return n; }
        }
    return 0;
}

static int text_fits(int w, int h)
{
    /* the longest phrase is "Just after twenty-five past eleven" */
    static const char worst[] = "Just after twenty-five past eleven";
    int st[6], ln[6], sc;
    return text_layout(worst, w, h, &sc, st, ln) > 0;
}

static void draw_text(int x, int y, int w, int h, u32 now)
{
    char ph[48];
    clockface_phrase(ph, sizeof ph, cur_hour, cur_min);
    int room = date_room(h), hh = h - room;
    int st[6], ln[6], sc = 1;
    int n = text_layout(ph, w, hh, &sc, st, ln);
    if (n <= 0) return;
    int total = slen(ph), shown = total;
    int p = progress(now);
    if (p < 256) shown = total * p / 256;                /* typed letter by letter */
    int lh = FONT_H * sc + 3, ty = y + (hh - n * lh + 3) / 2;
    for (int i = 0; i < n; i++) {
        char buf[32];
        int c = ln[i];
        for (int k = 0; k < c; k++) buf[k] = ph[st[i] + k];
        buf[c] = 0;
        int lw = font_width_n(buf, c, sc);
        int vis = shown - st[i];
        if (vis > c) vis = c;
        if (vis > 0) {
            char part[32];
            for (int k = 0; k < vis; k++) part[k] = buf[k];
            part[vis] = 0;
            font_draw(x + (w - lw) / 2, ty + i * lh, part, C_BLACK, sc, 0);
        }
    }
    if (room) draw_date(x, y, w, h);
}

/* ---------- balls (binary-coded decimal) ---------- */

/* the size of one cell (a ball and its air); *label = 1 when there is room for the weights 1 2 4 8 on the left */
static int balls_cell(int w, int hh, int *label)
{
    int ch = (hh - 8) / 4;
    int c = (w - 8) * 2 / 9;                             /* 4 columns + half a column between the hour and the minute pairs */
    if (c > ch) c = ch;
    *label = 0;
    if (c >= 14) {
        int c2 = (w - 8 - 10) * 2 / 9;
        if (c2 > ch) c2 = ch;
        if (c2 >= 12) { *label = 1; c = c2; }
    }
    return c;
}

static void draw_balls(int x, int y, int w, int h, u32 now)
{
    static const int bits[4] = { 2, 4, 3, 4 };
    int oldd[4] = { old_hour / 10, old_hour % 10, old_min / 10, old_min % 10 };
    int newd[4] = { cur_hour / 10, cur_hour % 10, cur_min / 10, cur_min % 10 };
    int room = date_room(h), hh = h - room, label;
    int cell = balls_cell(w, hh, &label);
    if (cell < 8) return;
    int gap = cell / 2;
    int lw = label ? 10 : 0;
    int total_w = 4 * cell + gap + lw;
    int x0 = x + (w - total_w) / 2 + lw;
    int y0 = y + (hh - 4 * cell) / 2;
    int r = cell * 38 / 100; if (r < 3) r = 3;
    int p = progress(now);
    for (int c = 0; c < 4; c++) {
        int cx = x0 + c * cell + (c >= 2 ? gap : 0) + cell / 2;
        for (int b = 0; b < bits[c]; b++) {
            int cy = y0 + (3 - b) * cell + cell / 2;
            int was = (oldd[c] >> b) & 1, is = (newd[c] >> b) & 1;
            int rr = is ? r : 0;
            if (p < 256 && was != is) {                  /* it changes: grows from a speck, or shrinks to nothing */
                rr = r * (is ? p : 256 - p) / 256;
                if (is) disc(cx, cy, r + 1 + (256 - p) * (r / 2) / 256, C_WINE_DIM);   /* a halo that closes in */
            }
            disc(cx, cy, r, C_SHADOW);                   /* the empty socket */
            disc(cx, cy, r - 1, C_LIGHT);
            if (rr >= 1) {
                disc(cx, cy, rr, C_DARK);
                if (rr > 1) disc(cx, cy, rr - 1, C_WINE);
            }
        }
    }
    if (label) {
        static const char wt[4] = { '1', '2', '4', '8' };
        for (int b = 0; b < 4; b++) {
            char s[2] = { wt[b], 0 };
            font_draw(x0 - 10, y0 + (3 - b) * cell + cell / 2 - FONT_H / 2, s, C_SHADOW, 1, 0);
        }
    }
    if (room) draw_date(x, y, w, h);
}

static int balls_fits(int w, int h)
{
    int label;
    return balls_cell(w, h - date_room(h), &label) >= 8;
}

/* ---------- segments: the sticks of an old digital clock ---------- */

/* bits: 0 top, 1 upper right, 2 lower right, 3 bottom, 4 lower left, 5 upper left, 6 middle */
static const u8 seg_bits[10] = { 0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F };

struct seglay { int dh, dw, t, gap, cw, total; };
static int seg_layout(int w, int h, struct seglay *L)       /* the biggest digits that fit w x h (date line not included); 0 = nothing fits */
{
    for (int dh = (h - 4 < 150 ? h - 4 : 150); dh >= 14; dh--) {
        int dw = dh * 5 / 9, t = dh / 9 < 2 ? 2 : dh / 9, gap = dw / 6 < 2 ? 2 : dw / 6, cw = 2 * t;
        int total = 4 * dw + 4 * gap + cw;                     /* H H : M M, with a gap inside each pair and on both sides of the colon */
        if (total <= w - 4) { L->dh = dh; L->dw = dw; L->t = t; L->gap = gap; L->cw = cw; L->total = total; return 1; }
    }
    return 0;
}
static void seg_digit(int x, int y, const struct seglay *L, int d, u8 lit)
{
    int dw = L->dw, dh = L->dh, t = L->t, gy = (dh - t) / 2, up = gy - t, lo = dh - 2 * t - gy;
    for (int s = 0; s < 7; s++) {
        u8 c = (seg_bits[d] >> s) & 1 ? lit : C_FACE;           /* an unlit segment stays faintly visible */
        switch (s) {
        case 0: gfx_rect(x + t, y, dw - 2 * t, t, c); break;
        case 1: gfx_rect(x + dw - t, y + t, t, up, c); break;
        case 2: gfx_rect(x + dw - t, y + gy + t, t, lo, c); break;
        case 3: gfx_rect(x + t, y + dh - t, dw - 2 * t, t, c); break;
        case 4: gfx_rect(x, y + gy + t, t, lo, c); break;
        case 5: gfx_rect(x, y + t, t, up, c); break;
        default: gfx_rect(x + t, y + gy, dw - 2 * t, t, c); break;
        }
    }
}
static int segments_fits(int w, int h) { struct seglay L; return seg_layout(w, h - date_room(h), &L); }

static void draw_segments(int x, int y, int w, int h, u32 now)
{
    int room = date_room(h), hh = h - room;
    struct seglay L;
    if (!seg_layout(w, hh, &L)) return;
    int digits[4] = { cur_hour / 10 % 10, cur_hour % 10, cur_min / 10 % 10, cur_min % 10 };
    int olds[4]   = { old_hour / 10 % 10, old_hour % 10, old_min / 10 % 10, old_min % 10 };
    int p = progress(now), tx = x + (w - L.total) / 2, ty = y + (hh - L.dh) / 2;
    int xs[4] = { tx, tx + L.dw + L.gap, 0, 0 };
    int colon_x = xs[1] + L.dw + L.gap;
    xs[2] = colon_x + L.cw + L.gap;
    xs[3] = xs[2] + L.dw + L.gap;
    for (int i = 0; i < 4; i++) {
        u8 lit = (p < 256 && digits[i] != olds[i]) ? (p < 160 ? C_WINE : C_DARK) : C_BLACK;    /* a changed digit lights up wine red and settles */
        seg_digit(xs[i], ty, &L, digits[i], lit);
    }
    gfx_rect(colon_x, ty + L.dh / 3 - L.t / 2, L.cw, L.cw, C_BLACK);                           /* the colon: two squares */
    gfx_rect(colon_x, ty + L.dh * 2 / 3 - L.t / 2, L.cw, L.cw, C_BLACK);
    if (room) draw_date(x, y, w, h);
}

/* ---------- entry points ---------- */

int clockface_shown_style(int style, int w, int h)
{
    if (style == CLK_ANALOG && (w < 56 || h < 56)) return CLK_DIGITAL;
    if (style == CLK_TEXT && !text_fits(w, h)) return CLK_DIGITAL;
    if (style == CLK_BALLS && !balls_fits(w, h)) return CLK_DIGITAL;
    if (style == CLK_SEGMENTS && !segments_fits(w, h)) return CLK_DIGITAL;
    if (style < 0 || style >= CLK_STYLES) return CLK_DIGITAL;
    return style;
}

void clockface_draw(int style, int x, int y, int w, int h, u32 now_ms)
{
    switch (clockface_shown_style(style, w, h)) {
    case CLK_ANALOG: draw_analog(x, y, w, h, now_ms); break;
    case CLK_TEXT:   draw_text(x, y, w, h, now_ms); break;
    case CLK_BALLS:  draw_balls(x, y, w, h, now_ms); break;
    case CLK_SEGMENTS: draw_segments(x, y, w, h, now_ms); break;
    default:         draw_digital(x, y, w, h, now_ms); break;
    }
}
