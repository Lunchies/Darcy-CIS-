#include "games.h"
#include "gfx.h"
#include "font.h"

/* ---------- shared: random numbers, colours, small helpers ---------- */

static u32 rs = 0x2545F491u;
void game_seed(u32 v) { rs ^= v * 2654435761u; rs = rs * 1664525u + 1013904223u; }
static u32 rnd(void) { rs = rs * 1664525u + 1013904223u; return rs >> 8; }

/* a box of a real colour (0xRRGGBB) in true colour, else of interface colour fb */
static void box(int x, int y, int w, int h, u32 rgb, u8 fb)
{
    if (w <= 0 || h <= 0) return;
    if (gfx_truecolour()) gfx_rect32(x, y, w, h, gfx_rgb((int)(rgb >> 16 & 255), (int)(rgb >> 8 & 255), (int)(rgb & 255)));
    else gfx_rect(x, y, w, h, fb);
}
static int iabs(int v) { return v < 0 ? -v : v; }
static int imin(int a, int b) { return a < b ? a : b; }
static int utoa(char *d, int v)
{
    char t[8]; int n = 0, k = 0;
    if (v < 0) v = 0;
    do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v && n < 7);
    while (n) d[k++] = t[--n];
    d[k] = 0;
    return k;
}
static void text_at(int x, int y, const char *s, u8 c, int maxw) { font_draw(x, y, s, c, 1, maxw); }
static void text_mid(int x, int w, int y, const char *s, u8 c)       /* centred in [x, x+w), cut at its edges */
{
    int x0 = x + (w - font_width(s, 1)) / 2;
    if (x0 < x) x0 = x;
    text_at(x0, y, s, c, x + w - x0);
}
/* "label 12 label2 34": pieces glued into one buffer */
static char *cat(char *d, const char *s) { while (*s) *d++ = *s++; *d = 0; return d; }
static char *catn(char *d, int v) { return d + utoa(d, v); }

/* ======================================================================== TicTacToe ======================================================================== */

static u8 tb[9], t_over, t_cur = 4, t_line, t_games;
static u8 t_wins, t_losses, t_draws;
static const u8 lines[8][3] = { {0,1,2}, {3,4,5}, {6,7,8}, {0,3,6}, {1,4,7}, {2,5,8}, {0,4,8}, {2,4,6} };

static int t_winner(void)                                  /* 1 / 2 if that side has a line (t_line = which, 1..8), else 0 */
{
    for (int i = 0; i < 8; i++) {
        int a = tb[lines[i][0]];
        if (a && a == tb[lines[i][1]] && a == tb[lines[i][2]]) { t_line = (u8)(i + 1); return a; }
    }
    return 0;
}
static int t_find(int who)                                 /* the square that completes a line for `who`, or -1 */
{
    for (int i = 0; i < 8; i++) {
        int n = 0, e = -1;
        for (int k = 0; k < 3; k++) { int c = lines[i][k]; if (tb[c] == who) n++; else if (!tb[c]) e = c; }
        if (n == 2 && e >= 0) return e;
    }
    return -1;
}
static int t_pick(const u8 *set, int n)                    /* a random empty square among set[0..n-1], or -1 */
{
    int cand[9], m = 0;
    for (int i = 0; i < n; i++) if (!tb[set[i]]) cand[m++] = set[i];
    return m ? cand[rnd() % (u32)m] : -1;
}
static void t_pc_move(void)
{
    static const u8 all[9] = { 0,1,2,3,4,5,6,7,8 }, corners[4] = { 0,2,6,8 }, sides[4] = { 1,3,5,7 };
    int c = t_find(2);                                     /* win if it can, else block */
    if (c < 0) c = t_find(1);
    if (c < 0 && rnd() % 5 == 0) c = t_pick(all, 9);        /* now and then a careless move: the player can win */
    if (c < 0 && !tb[4]) c = 4;
    if (c < 0) c = t_pick(corners, 4);
    if (c < 0) c = t_pick(sides, 4);
    if (c >= 0) tb[c] = 2;
}
static void t_check(void)
{
    int w = t_winner(), full = 1;
    for (int i = 0; i < 9; i++) if (!tb[i]) full = 0;
    if (w == 1) { t_over = 1; if (t_wins < 99) t_wins++; }
    else if (w == 2) { t_over = 2; if (t_losses < 99) t_losses++; }
    else if (full) { t_over = 3; if (t_draws < 99) t_draws++; }
}
void ttt_reset(void)
{
    for (int i = 0; i < 9; i++) tb[i] = 0;
    t_over = 0; t_line = 0; t_cur = 4;
    if (t_games & 1) t_pc_move();                          /* the computer starts every second game */
    t_games++;
}
static int t_place(int c)
{
    if (t_over) { ttt_reset(); return GR_REDRAW; }
    if (c < 0 || c > 8 || tb[c]) return GR_BAD;
    tb[c] = 1;
    t_check();
    if (!t_over) { t_pc_move(); t_check(); }
    return t_over == 1 ? GR_WIN : GR_REDRAW;
}
int ttt_key(const struct key_event *e)
{
    static const u8 pad[10] = { 0, 6, 7, 8, 3, 4, 5, 0, 1, 2 };            /* digit -> square, numpad layout */
    if (!t_games) ttt_reset();
    if (e->ch == 'n' || e->ch == 'N') { ttt_reset(); return GR_REDRAW; }
    if (e->ch >= '1' && e->ch <= '9') return t_place(pad[e->ch - '0']);
    if (e->code == K_LEFT && t_cur % 3 > 0) { t_cur--; return GR_REDRAW; }
    if (e->code == K_RIGHT && t_cur % 3 < 2) { t_cur++; return GR_REDRAW; }
    if (e->code == K_UP && t_cur > 2) { t_cur -= 3; return GR_REDRAW; }
    if (e->code == K_DOWN && t_cur < 6) { t_cur += 3; return GR_REDRAW; }
    if (e->code == K_ENTER || e->code == K_KPENTER || e->ch == ' ') return t_place(t_cur);
    return GR_NONE;
}

/* layout: a status line on top, the board (a square) in the middle, the score at the bottom */
#define T_TOP 22
#define T_BOT 20
static void t_geom(int w, int h, int *bx, int *by, int *cs)
{
    int s = imin(w - 8, h - T_TOP - T_BOT - 4);
    if (s < 24) { *cs = 0; *bx = *by = 0; return; }              /* too small for a board */
    *cs = s / 3;
    *bx = (w - *cs * 3) / 2;
    *by = T_TOP + (h - T_TOP - T_BOT - *cs * 3) / 2;
}
int ttt_click(int rx, int ry, int w, int h)
{
    if (!t_games) ttt_reset();
    int bx, by, cs; t_geom(w, h, &bx, &by, &cs);
    if (ry < T_TOP) { if (t_over) { ttt_reset(); return GR_REDRAW; } return GR_NONE; }
    if (!cs) return GR_NONE;
    if (rx < bx || ry < by || rx >= bx + cs * 3 || ry >= by + cs * 3) return GR_NONE;
    t_cur = (u8)((ry - by) / cs * 3 + (rx - bx) / cs);
    return t_place(t_cur);
}

static void t_x(int x, int y, int s)                       /* an X in the square (x,y,s) */
{
    int m = s / 5, n = s - 2 * m, th = s / 12 + 2;
    for (int i = 0; i < n; i++) {
        box(x + m + i, y + m + i, th, th, 0x2F6FE0, C_WINE);
        box(x + m + n - 1 - i, y + m + i, th, th, 0x2F6FE0, C_WINE);
    }
}
static int isq(int v) { int r = 0; while ((r + 1) * (r + 1) <= v) r++; return r; }
static void t_o(int x, int y, int s)                       /* an O: a ring */
{
    int r = s / 2 - s / 6, ri = r - (s / 12 + 2), cx = x + s / 2, cy = y + s / 2;
    for (int dy = -r; dy <= r; dy++) {
        int o = isq(r * r - dy * dy), in = iabs(dy) < ri ? isq(ri * ri - dy * dy) : -1;
        if (in < 0) box(cx - o, cy + dy, 2 * o + 1, 1, 0xE0603A, C_DARK);
        else { box(cx - o, cy + dy, o - in, 1, 0xE0603A, C_DARK); box(cx + in + 1, cy + dy, o - in, 1, 0xE0603A, C_DARK); }
    }
}
void ttt_draw(int x, int y, int w, int h)
{
    if (!t_games) ttt_reset();
    gfx_rect(x, y, w, h, C_FACE);
    if (w < 40 || h < T_TOP + T_BOT) return;                      /* a tile this small shows nothing */
    int bx, by, cs; t_geom(w, h, &bx, &by, &cs);
    const char *msg = t_over == 1 ? "You win!  N: new game" : t_over == 2 ? "PC wins.  N: new game" : t_over == 3 ? "A draw.  N: new game" : "Your move (X)";
    gfx_ui_bar(x, y, w, T_TOP - 2);
    text_mid(x, w, y + 5, msg, C_BLACK);
    if (!cs) return;
    int gx = x + bx, gy = y + by;
    box(gx - 3, gy - 3, cs * 3 + 6, cs * 3 + 6, 0xFFFFFF, C_LIGHT);
    for (int i = 0; i < 9; i++) {
        int cx = gx + (i % 3) * cs, cy = gy + (i / 3) * cs, win = 0;
        if (t_over && t_line) for (int k = 0; k < 3; k++) if (lines[t_line - 1][k] == i) win = 1;
        box(cx + 1, cy + 1, cs - 2, cs - 2, win ? 0xB6F0B0 : (i == t_cur && !t_over ? 0xDCE8FF : 0xF4F6FA), win || i == t_cur ? C_FACE : C_LIGHT);
        if (tb[i] == 1) t_x(cx, cy, cs); else if (tb[i] == 2) t_o(cx, cy, cs);
    }
    for (int k = 1; k < 3; k++) { box(gx + k * cs - 1, gy, 2, cs * 3, 0x8A94A8, C_DARK); box(gx, gy + k * cs - 1, cs * 3, 2, 0x8A94A8, C_DARK); }
    if (!t_over) gfx_rect(gx + (t_cur % 3) * cs, gy + (t_cur / 3) * cs, cs, 1, C_WINE);        /* the keyboard square: a line on its top edge */
    char buf[48], *p = buf;
    p = cat(p, "You "); p = catn(p, t_wins); p = cat(p, "  Draw "); p = catn(p, t_draws); p = cat(p, "  PC "); catn(p, t_losses);
    text_mid(x, w, y + h - T_BOT + 3, buf, C_SHADOW);
}
int  ttt_cell(int i) { return (i >= 0 && i < 9) ? tb[i] : 0; }
int  ttt_status(void) { return t_over; }
void ttt_score(int *wins, int *losses, int *draws) { *wins = t_wins; *losses = t_losses; *draws = t_draws; }

/* ========================================================================== Miner =========================================================================== */

#define MW MINER_W
#define MD MINER_DEPTH
static u32 m_seed;
static u8 m_dug[(MW * (MD + 1) + 7) / 8];
static u8 m_face, m_hits, m_won, m_started;
static int m_x, m_y, m_hx, m_hy, m_score, m_maxy;

static u32 hsh(u32 a, u32 b)
{
    u32 h = m_seed ^ (a * 374761393u) ^ (b * 668265263u);
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}
static int is_dug(int x, int y) { int i = y * MW + x; return m_dug[i >> 3] >> (i & 7) & 1; }
static void set_dug(int x, int y) { int i = y * MW + x; m_dug[i >> 3] |= (u8)(1 << (i & 7)); }

/* what is in the ground at (x,y) before it is dug: the deeper, the more ore */
static int ground(int x, int y)
{
    u32 h = hsh((u32)x, (u32)y);
    int f = (y < 160 ? y : 160) / 16, r = (int)(h >> 8) % 100;
    if ((int)(h & 255) < 31) return MK_STONE;                 /* about 12 % */
    int e = 3 + f / 4, d = e + 7 + f / 3, g = d + 20 + f;
    return r < e ? MK_EMERALD : r < d ? MK_DIAMOND : r < g ? MK_GOLD : MK_DIRT;
}
int miner_kind(int x, int y)
{
    if (x < 0 || x >= MW || y < 0) return MK_BEDROCK;
    if (y == 0) return MK_AIR;
    if (y >= MD) return MK_BEDROCK;
    return is_dug(x, y) ? MK_TUNNEL : ground(x, y);
}
void miner_start(u32 seed)
{
    m_seed = seed;
    for (unsigned i = 0; i < sizeof m_dug; i++) m_dug[i] = 0;
    m_x = MW / 2; m_y = 0; m_face = 0; m_hits = 0; m_won = 0; m_score = 0; m_maxy = 0; m_started = 1;
}
void miner_reset(void) { miner_start(rnd() ^ (rnd() << 12)); }
int miner_score(void) { return m_score; }
int miner_x(void) { return m_x; }
int miner_y(void) { return m_y; }
int miner_won(void) { return m_won; }

int miner_move(int dx, int dy)
{
    if (!m_started) miner_reset();
    if (m_won) return GR_NONE;
    int nx = m_x + dx, ny = m_y + dy, k = miner_kind(nx, ny);
    m_face = dy > 0 ? 0 : dx < 0 ? 1 : dx > 0 ? 2 : m_face;
    if (k == MK_BEDROCK) return GR_BAD;
    if (dy < 0 && k != MK_AIR && k != MK_TUNNEL) return GR_BAD;     /* up only through a dug place */
    int res = GR_REDRAW;
    if (k == MK_STONE) {                                           /* two hits: the first one only cracks it */
        if (m_hits == 0 || m_hx != nx || m_hy != ny) { m_hits = 1; m_hx = nx; m_hy = ny; return GR_BAD; }
        m_hits = 0;
    }
    if (k >= MK_DIRT && k <= MK_EMERALD) {
        set_dug(nx, ny);
        int pts = k == MK_GOLD ? 1 : k == MK_DIAMOND ? 2 : k == MK_EMERALD ? 5 : 0;
        if (pts) { m_score += pts; res = GR_GOOD; }
        if (m_score >= MINER_GOAL) { m_score = MINER_GOAL; m_won = 1; res = GR_WIN; }
    }
    m_x = nx; m_y = ny;
    if (m_y > m_maxy) m_maxy = m_y;
    return res;
}
int miner_key(const struct key_event *e)
{
    if (e->ch == 'n' || e->ch == 'N') { miner_reset(); return GR_REDRAW; }
    if (!m_started) miner_reset();
    if (e->code == K_LEFT  || e->ch == 'a' || e->ch == 'A') return miner_move(-1, 0);
    if (e->code == K_RIGHT || e->ch == 'd' || e->ch == 'D') return miner_move(1, 0);
    if (e->code == K_DOWN  || e->ch == 's' || e->ch == 'S') return miner_move(0, 1);
    if (e->code == K_UP    || e->ch == 'w' || e->ch == 'W') return miner_move(0, -1);
    if (m_won && (e->code == K_ENTER || e->ch == ' ')) { miner_reset(); return GR_REDRAW; }
    return GR_NONE;
}

#define M_HDR 24
static void m_geom(int w, int h, int *ox, int *cs, int *rows, int *top)
{
    int s = w / MW;
    if (s < 8) s = 8;
    *cs = s; *ox = (w - s * MW) / 2;
    *rows = (h - M_HDR) / s; if (*rows < 1) *rows = 1;
    int t = m_y - *rows / 3;
    if (t > MD + 1 - *rows) t = MD + 1 - *rows;
    *top = t < 0 ? 0 : t;
}
int miner_click(int rx, int ry, int w, int h)
{
    if (!m_started) miner_reset();
    if (m_won) { miner_reset(); return GR_REDRAW; }
    int ox, cs, rows, top; m_geom(w, h, &ox, &cs, &rows, &top);
    if (ry < M_HDR) return GR_NONE;
    int cx = (rx - ox) / cs, cy = top + (ry - M_HDR) / cs;       /* the clicked cell */
    int dx = cx - m_x, dy = cy - m_y;
    if (!dx && !dy) return GR_NONE;
    if (iabs(dy) >= iabs(dx)) return miner_move(0, dy > 0 ? 1 : -1);
    return miner_move(dx > 0 ? 1 : -1, 0);
}

static void m_dirt(int x, int y, int cs, int cx, int cy)
{
    box(x, y, cs, cs, 0x704A2A, C_SHADOW);
    u32 h = hsh((u32)cx + 77u, (u32)cy);
    int sp = cs / 7 + 1;
    for (int i = 0; i < 3; i++, h >>= 8) box(x + (int)(h & 15) * (cs - sp) / 15, y + (int)(h >> 4 & 15) * (cs - sp) / 15, sp, sp, 0x54361E, C_DARK);
}
static void m_cell(int x, int y, int cs, int k, int cx, int cy)
{
    int q = cs / 4, m = cs / 2;
    switch (k) {
    case MK_AIR:    box(x, y, cs, cs, 0x9CCBF5, C_LIGHT); box(x, y + cs - cs / 5, cs, cs / 5, 0x4FA13A, C_DARK); break;
    case MK_TUNNEL: box(x, y, cs, cs, 0x2A1D16, C_BLACK); break;
    case MK_STONE:
        box(x, y, cs, cs, 0x7B7F8A, C_DARK);
        box(x + 1, y + 1, cs - 2, 2, 0x9DA1AC, C_FACE); box(x + 1, y + cs - 3, cs - 2, 2, 0x5D606A, C_BLACK);
        if (m_hits && cx == m_hx && cy == m_hy) { for (int i = 0; i < cs - 4; i++) box(x + 2 + i, y + 2 + i, 2, 2, 0x2C2E34, C_BLACK); }
        break;
    case MK_BEDROCK: box(x, y, cs, cs, 0x24262C, C_BLACK); box(x, y, cs, 1, 0x3E4048, C_SHADOW); break;
    case MK_GOLD:
        m_dirt(x, y, cs, cx, cy);
        box(x + q, y + q, m, m, 0xFFC926, C_FACE); box(x + q, y + q, m / 2, m / 3 + 1, 0xFFF0A0, C_LIGHT); box(x + q + m / 2, y + q + m - m / 4, m / 2, m / 4, 0xC98F10, C_SHADOW);
        break;
    case MK_DIAMOND: {
        m_dirt(x, y, cs, cx, cy);
        int hh = cs * 5 / 8, c = x + cs / 2, t = y + (cs - hh) / 2;
        for (int r = 0; r < hh; r++) { int half = (r < hh / 2 ? r : hh - 1 - r) * m / hh; box(c - half, t + r, 2 * half + 1, 1, 0x6FE6FF, C_LIGHT); }
        box(c - hh / 8, t + hh / 4, hh / 5 + 1, hh / 5 + 1, 0xFFFFFF, C_LIGHT);
        break; }
    case MK_EMERALD:
        m_dirt(x, y, cs, cx, cy);
        box(x + q, y + q + q / 2, m, m - q, 0x1FBF5E, C_WINE); box(x + q + q / 2, y + q, m - q, m + q / 2 - q / 2, 0x1FBF5E, C_WINE);
        box(x + q + q / 2, y + q + q / 2, m / 3, m / 3, 0x9CFFC0, C_LIGHT);
        break;
    default: m_dirt(x, y, cs, cx, cy); break;
    }
}
static void m_robot(int x, int y, int cs, int face)
{
    int u = cs / 10 + 1;
    box(x + 2 * u, y + 7 * u, 6 * u, 2 * u, 0x3A3A40, C_BLACK);                                 /* tracks */
    box(x + 2 * u, y + 3 * u, 6 * u, 4 * u, 0x4C8CE8, C_WINE);                                  /* body */
    box(x + 3 * u, y + 3 * u + u / 2, u * 2, u * 2, 0xFFFFFF, C_LIGHT); box(x + 5 * u, y + 3 * u + u / 2, u * 2, u * 2, 0xFFFFFF, C_LIGHT);   /* eyes */
    int dx = face == 1 ? -1 : face == 2 ? 1 : 0;
    box(x + 3 * u + (dx > 0 ? u : 0), y + 4 * u, u, u, 0x101018, C_BLACK); box(x + 5 * u + (dx > 0 ? u : 0), y + 4 * u, u, u, 0x101018, C_BLACK);
    box(x + 5 * u, y + u, u / 2 + 1, 2 * u, 0xC0C0C8, C_FACE); box(x + 4 * u + u / 2, y, 2 * u, u, 0xFF4A3A, C_WINE_DIM);   /* antenna */
    if (face == 0) box(x + 4 * u, y + 9 * u, 2 * u, cs - 9 * u > 0 ? cs - 9 * u : 1, 0xC8C8D0, C_FACE);                                   /* the drill */
    else if (face == 1) box(x, y + 4 * u, 2 * u, 2 * u, 0xC8C8D0, C_FACE);
    else box(x + 8 * u, y + 4 * u, cs - 8 * u > 0 ? cs - 8 * u : 1, 2 * u, 0xC8C8D0, C_FACE);
}
void miner_draw(int x, int y, int w, int h)
{
    if (!m_started) miner_reset();
    gfx_rect(x, y, w, h, C_BLACK);
    if (w < MW * 8 || h < M_HDR + 8) return;                      /* a tile this small shows nothing */
    int ox, cs, rows, top; m_geom(w, h, &ox, &cs, &rows, &top);
    for (int r = 0; r < rows && top + r <= MD; r++)
        for (int c = 0; c < MW; c++) {
            int py = y + M_HDR + r * cs, px = x + ox + c * cs;
            if (py + cs > y + h) break;
            if (ox + (c + 1) * cs > w) break;
            m_cell(px, py, cs, miner_kind(c, top + r), c, top + r);
        }
    if (m_y >= top && m_y < top + rows && M_HDR + (m_y - top + 1) * cs <= h && ox + (m_x + 1) * cs <= w) m_robot(x + ox + m_x * cs, y + M_HDR + (m_y - top) * cs, cs, m_face);
    gfx_ui_bar(x, y, w, M_HDR - 2);                                                          /* score, a bar towards 999, the depth */
    char buf[32], *p = buf;
    p = cat(p, "Score "); p = catn(p, m_score); p = cat(p, " / 999");
    text_at(x + 6, y + 6, buf, C_BLACK, w - 12);
    p = buf; p = cat(p, "Depth "); catn(p, m_y);
    if (w >= 150) text_at(x + w - 6 - font_width(buf, 1), y + 6, buf, C_SHADOW, font_width(buf, 1));
    box(x + 6, y + M_HDR - 5, (w - 12) * m_score / MINER_GOAL, 2, 0x2F6FE0, C_WINE);
    if (m_won && w >= 100 && h >= 100) {
        int bw = w - 24, bh = 56, bx = x + 12, by = y + h / 2 - bh / 2;
        gfx_rect(bx, by, bw, bh, C_FACE); gfx_bevel(bx, by, bw, bh, 1);
        text_mid(bx, bw, by + 10, "YOU WIN!  999 points", C_BLACK);
        text_mid(bx, bw, by + 32, "N or a click: new mine", C_SHADOW);
    }
}
