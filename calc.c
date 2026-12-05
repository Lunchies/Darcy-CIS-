#include "calc.h"
#include "calcnum.h"
#include "gfx.h"
#include "font.h"

#define EXPR_MAX 60
static char expr[EXPR_MAX + 1]; static int n;
static cn ans, shown;                                      /* last result (for Ans) */
static char res[40], prev[40], errtxt[24];
static int have_res, mode, deg = 1;
static void (*save)(const char *, const char *);

const char *calc_mode_name(int m) { return m == CALC_SCI ? "sci" : "simple"; }
int calc_mode_from_name(const char *s)
{
    if (!s) return -1;
    if (s[0] == 's' && s[1] == 'i' && s[2] == 'm' && s[3] == 'p' && s[4] == 'l' && s[5] == 'e' && !s[6]) return CALC_SIMPLE;
    if (s[0] == 's' && s[1] == 'c' && s[2] == 'i' && !s[3]) return CALC_SCI;
    return -1;
}
void calc_set_save(void (*fn)(const char *, const char *)) { save = fn; }
int  calc_mode(void) { return mode; }
void calc_set_mode(int m) { mode = m == CALC_SCI ? CALC_SCI : CALC_SIMPLE; }
int  calc_degrees(void) { return deg; }
void calc_set_degrees(int d) { deg = d ? 1 : 0; }
const char *calc_expr(void) { return expr; }
const char *calc_result(void) { return res; }
const char *calc_error(void) { return errtxt; }
void calc_preferred_size(int *w, int *h) { *w = mode == CALC_SCI ? 272 : 184; *h = 192; }

void calc_reset(void)
{
    expr[0] = 0; n = 0; res[0] = 0; prev[0] = 0; errtxt[0] = 0; have_res = 0; cn_set_int(&ans, 0); shown = ans;
}

static void copy(char *d, const char *s, int max) { int i = 0; for (; s[i] && i < max - 1; i++) d[i] = s[i]; d[i] = 0; }

/* ---------- the buttons ---------- */
struct btn { const char *label; const char *act; u8 col, row, span; };
/* act: text to insert, or "@C" clear, "@B" backspace, "@=" evaluate, "@N" +/-, "@M" mode, "@D" Deg/Rad */
static const struct btn simple_b[] = {
    { "C", "@C", 0, 0, 1 }, { "<-", "@B", 1, 0, 1 }, { "sqrt", "sqrt(", 2, 0, 1 }, { "/", "/", 3, 0, 1 },
    { "7", "7", 0, 1, 1 }, { "8", "8", 1, 1, 1 }, { "9", "9", 2, 1, 1 }, { "*", "*", 3, 1, 1 },
    { "4", "4", 0, 2, 1 }, { "5", "5", 1, 2, 1 }, { "6", "6", 2, 2, 1 }, { "-", "-", 3, 2, 1 },
    { "1", "1", 0, 3, 1 }, { "2", "2", 1, 3, 1 }, { "3", "3", 2, 3, 1 }, { "+", "+", 3, 3, 1 },
    { "+/-", "@N", 0, 4, 1 }, { "0", "0", 1, 4, 1 }, { ".", ".", 2, 4, 1 }, { "=", "@=", 3, 4, 1 },
    { "Sci", "@M", 0, 5, 1 }, { "(", "(", 1, 5, 1 }, { ")", ")", 2, 5, 1 }, { "Ans", "Ans", 3, 5, 1 },
};
static const struct btn sci_b[] = {
    { "Deg", "@D", 0, 0, 1 }, { "pi", "pi", 1, 0, 1 }, { "e", "e", 2, 0, 1 },
    { "sin", "sin(", 0, 1, 1 }, { "cos", "cos(", 1, 1, 1 }, { "tan", "tan(", 2, 1, 1 },
    { "asin", "asin(", 0, 2, 1 }, { "acos", "acos(", 1, 2, 1 }, { "atan", "atan(", 2, 2, 1 },
    { "ln", "ln(", 0, 3, 1 }, { "log", "log(", 1, 3, 1 }, { "exp", "exp(", 2, 3, 1 },
    { "sqrt", "sqrt(", 0, 4, 1 }, { "x^2", "^2", 1, 4, 1 }, { "x^y", "^", 2, 4, 1 },
    { "(", "(", 0, 5, 1 }, { ")", ")", 1, 5, 1 }, { "n!", "!", 2, 5, 1 },
    { "C", "@C", 3, 0, 1 }, { "<-", "@B", 4, 0, 1 }, { "mod", "%", 5, 0, 1 }, { "/", "/", 6, 0, 1 },
    { "7", "7", 3, 1, 1 }, { "8", "8", 4, 1, 1 }, { "9", "9", 5, 1, 1 }, { "*", "*", 6, 1, 1 },
    { "4", "4", 3, 2, 1 }, { "5", "5", 4, 2, 1 }, { "6", "6", 5, 2, 1 }, { "-", "-", 6, 2, 1 },
    { "1", "1", 3, 3, 1 }, { "2", "2", 4, 3, 1 }, { "3", "3", 5, 3, 1 }, { "+", "+", 6, 3, 1 },
    { "+/-", "@N", 3, 4, 1 }, { "0", "0", 4, 4, 1 }, { ".", ".", 5, 4, 1 }, { "=", "@=", 6, 4, 1 },
    { "Std", "@M", 3, 5, 1 }, { "Ans", "Ans", 4, 5, 1 }, { "1/x", "^-1", 5, 5, 1 }, { "pi", "pi", 6, 5, 1 },
};
#define N_SIMPLE ((int)(sizeof simple_b / sizeof simple_b[0]))
#define N_SCI    ((int)(sizeof sci_b / sizeof sci_b[0]))
static const struct btn *blist(int *count, int *cols) { if (mode == CALC_SCI) { *count = N_SCI; *cols = 7; return sci_b; } *count = N_SIMPLE; *cols = 4; return simple_b; }
#define ROWS 6
#define PAD 3
#define DISP_H (2 * (FONT_H + 4) + 6)
#define GRIP_H 10                                          /* the tile's resize grip sits in the bottom right corner */

static void cell(int w, int h, int cols, const struct btn *b, int *x, int *y, int *bw, int *bh)
{
    int gw = w - 2 * PAD, gh = h - DISP_H - PAD - GRIP_H;
    int cw = gw / cols, ch = gh / ROWS;
    if (cw < 1) cw = 1;
    if (ch < 1) ch = 1;
    *x = PAD + b->col * cw; *y = DISP_H + b->row * ch; *bw = cw * b->span - 2; *bh = ch - 2;
}

/* ---------- the expression ---------- */
static int is_op(char c) { return c == '+' || c == '-' || c == '*' || c == '/' || c == '^' || c == '%' || c == '!'; }

static void preview(void)                                  /* the grey result of what is typed so far */
{
    prev[0] = 0;
    if (!n) return;
    int plain = 1; for (int i = 0; i < n; i++) if (!((expr[i] >= '0' && expr[i] <= '9') || expr[i] == '.' || (i == 0 && expr[i] == '-'))) plain = 0;
    if (plain) return;
    cn r; if (calc_eval(expr, deg, &ans, &r) == CE_OK) cn_format(&r, prev, sizeof prev, 12);
}

static void clear_all(void) { expr[0] = 0; n = 0; res[0] = 0; prev[0] = 0; errtxt[0] = 0; have_res = 0; }

static void insert(const char *s)
{
    char c = s[0];
    if (have_res) {                                        /* after "=": an operator goes on from the result, anything else starts again */
        if (is_op(c)) { copy(expr, "Ans", sizeof expr); n = 3; }
        else { expr[0] = 0; n = 0; }
        have_res = 0; res[0] = 0;
    }
    errtxt[0] = 0;
    int l = 0; while (s[l]) l++;
    if (n + l > EXPR_MAX) return;
    for (int i = 0; i <= l; i++) expr[n + i] = s[i];
    n += l;
    preview();
}

static void backspace(void)
{
    if (have_res) { clear_all(); return; }
    errtxt[0] = 0;
    if (n) expr[--n] = 0;
    preview();
}

static void negate(void)                                   /* +/- on the last number */
{
    if (have_res) { char t[3] = "-"; insert(t); return; }
    int i = n;
    while (i > 0 && ((expr[i - 1] >= '0' && expr[i - 1] <= '9') || expr[i - 1] == '.')) i--;
    if (i == n) {                                          /* nothing to flip: an opening minus */
        if (n < EXPR_MAX) { expr[n++] = '-'; expr[n] = 0; }
    } else if (i > 0 && expr[i - 1] == '-' && (i == 1 || is_op(expr[i - 2]) || expr[i - 2] == '(')) {
        for (int j = i - 1; j < n; j++) expr[j] = expr[j + 1];                       /* drop that minus */
        n--;
    } else if (n < EXPR_MAX) {
        for (int j = n; j >= i; j--) expr[j + 1] = expr[j];
        expr[i] = '-'; n++;
    }
    errtxt[0] = 0; preview();
}

static void equals(void)
{
    if (!n) return;
    cn r; int c = calc_eval(expr, deg, &ans, &r);
    if (c != CE_OK) { copy(errtxt, calc_error_text(c), sizeof errtxt); res[0] = 0; have_res = 0; return; }
    errtxt[0] = 0; ans = r; shown = r; have_res = 1; cn_format(&r, res, sizeof res, 12); prev[0] = 0;
}

static void say(const char *key, const char *val) { if (save) save(key, val); }

static int run(const char *act)                            /* a button's action; CR_* */
{
    if (act[0] != '@') { insert(act); return CR_REDRAW; }
    switch (act[1]) {
    case 'C': clear_all(); break;
    case 'B': backspace(); break;
    case '=': equals(); break;
    case 'N': negate(); break;
    case 'D': deg = !deg; say("calcangle", deg ? "deg" : "rad"); preview(); break;
    case 'M': mode = mode == CALC_SCI ? CALC_SIMPLE : CALC_SCI; say("calc", calc_mode_name(mode)); return CR_RESIZE;
    }
    return CR_REDRAW;
}

int calc_key(const struct key_event *e)
{
    if (!e->pressed) return CR_NONE;
    if (e->code == K_ENTER || e->code == K_KPENTER) return run("@=");
    if (e->code == K_BACKSPACE) return run("@B");
    if (e->code == K_ESC || e->code == K_DEL) return run("@C");
    char c = e->ch;
    if (!c) return CR_NONE;
    if (c == '=') return run("@=");
    if ((c >= '0' && c <= '9') || c == '.' || c == '(' || c == ')' || c == '+' || c == '-' || c == '*' || c == '/' || c == '^' || c == '!' || c == '%') { char s[2] = { c, 0 }; return run(s); }
    switch (c) {
    case 'x': case 'X': return run("*");
    case 'm': case 'M': return run("@M");
    case 'd': case 'D': if (mode == CALC_SCI) return run("@D"); return CR_NONE;
    case 'c': case 'C': if (mode == CALC_SCI) return run("cos("); return run("@C");
    case 's': case 'S': return mode == CALC_SCI ? run("sin(") : run("sqrt(");
    case 't': case 'T': return mode == CALC_SCI ? run("tan(") : CR_NONE;
    case 'l': case 'L': return mode == CALC_SCI ? run("ln(") : CR_NONE;
    case 'g': case 'G': return mode == CALC_SCI ? run("log(") : CR_NONE;
    case 'r': case 'R': return run("sqrt(");
    case 'p': case 'P': return mode == CALC_SCI ? run("pi") : CR_NONE;
    case 'e': case 'E': return mode == CALC_SCI ? run("e") : CR_NONE;
    case 'a': case 'A': return run("Ans");
    case 'n': case 'N': return run("@N");
    }
    return CR_NONE;
}

int calc_click(int rx, int ry, int w, int h)
{
    int count, cols; const struct btn *b = blist(&count, &cols);
    for (int i = 0; i < count; i++) {
        int x, y, bw, bh; cell(w, h, cols, &b[i], &x, &y, &bw, &bh);
        if (rx >= x && rx < x + bw && ry >= y && ry < y + bh) return run(b[i].act);
    }
    return CR_NONE;
}

/* ---------- drawing ---------- */
static void right_text(int x, int w, int y, const char *s, u8 col)       /* right aligned; the tail is kept when it does not fit */
{
    const char *t = s; while (*t && font_width(t, 1) > w) t++;
    int tw = font_width(t, 1);
    font_draw(x + w - tw, y, t, col, 1, w);
}

void calc_draw(int x, int y, int w, int h)
{
    gfx_rect(x, y, w, h, C_FACE);
    int dx = x + PAD, dw = w - 2 * PAD;
    gfx_rect(dx, y + PAD, dw, DISP_H - PAD - 1, C_LIGHT);
    gfx_bevel(dx, y + PAD, dw, DISP_H - PAD - 1, 0);
    int ty = y + PAD + 2;
    right_text(dx + 3, dw - 6, ty, expr[0] ? expr : (have_res ? "" : ""), C_DARK);
    int ry = ty + FONT_H + 3;
    if (errtxt[0]) font_draw(dx + 3, ry, errtxt, C_WINE, 1, dw - 6);
    else if (have_res) {                                   /* the result, with fewer digits if the tile is narrow */
        char t[40]; int d = 12;
        for (;; d--) { cn_format(&shown, t, sizeof t, d); if (font_width(t, 1) <= dw - 6 || d <= 4) break; }
        right_text(dx + 3, dw - 6, ry, t, C_BLACK);
    } else if (prev[0]) right_text(dx + 3, dw - 6, ry, prev, C_SHADOW);
    else right_text(dx + 3, dw - 6, ry, n ? "" : "0", C_BLACK);

    int count, cols; const struct btn *b = blist(&count, &cols);
    for (int i = 0; i < count; i++) {
        int bx, by, bw, bh; cell(w, h, cols, &b[i], &bx, &by, &bw, &bh);
        if (bw < 6 || bh < 6) continue;
        int eq = b[i].act[0] == '@' && b[i].act[1] == '=';
        if (gfx_glass()) {                                   /* glossy keys; "=" in blue glass */
            static const u8 key_ramp[2] = { C_LIGHT, C_FACE }, eq_ramp[3] = { C_G_LIGHT, C_G_MID, C_G_DEEP };
            gfx_vgrad(x + bx + 2, y + by + 2, bw - 4, bh - 4, eq ? eq_ramp : key_ramp, eq ? 3 : 2, 0);
        } else gfx_rect(x + bx, y + by, bw, bh, eq ? C_WINE : C_FACE);
        gfx_bevel(x + bx, y + by, bw, bh, 1);
        const char *lab = b[i].label;
        if (b[i].act[0] == '@' && b[i].act[1] == 'D') lab = deg ? "Deg" : "Rad";
        int lw = font_width(lab, 1);
        int tx = x + bx + (bw - lw) / 2; if (tx < x + bx + 1) tx = x + bx + 1;
        u8 col = eq ? C_LIGHT : (b[i].act[0] == '@' || (b[i].label[0] >= 'a' && b[i].label[0] <= 'z') ? C_WINE : C_BLACK);
        font_draw(tx, y + by + (bh - FONT_H) / 2, lab, col, 1, bw - 2);
    }
}
