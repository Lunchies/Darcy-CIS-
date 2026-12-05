#include "acctform.h"
#include "account.h"
#include "config.h"
#include "gfx.h"
#include "font.h"

enum { M_OFF, M_MENU, M_CREATE, M_CHANGE, M_REMOVE };
enum { A_OK = 1, A_CANCEL, A_CHANGE, A_REMOVE };
struct fld { const char *label; char buf[32]; int n, max, masked; };
static struct fld f[4];
static int mode, nf, focus, has_pw;
static char msg[48], summary[48], who[CFG_VAL];
static u32 (*seed_fn)(void);
static struct { int x, y, w, h, act; } btn[3];
static int nbtn;

void acctform_set_seed_fn(u32 (*fn)(void)) { seed_fn = fn; }
int  acctform_active(void) { return mode != M_OFF; }
const char *acctform_message(void) { return msg; }

static int slen(const char *s) { int n = 0; while (s[n]) n++; return n; }
static void scopy(char *d, const char *s, int max) { int i = 0; for (; s[i] && i < max - 1; i++) d[i] = s[i]; d[i] = 0; }
static void cat(char *d, const char *s, int max) { int n = slen(d); scopy(d + n, s, max - n); }
static void fld_set(int i, const char *label, int max, int masked) { f[i].label = label; f[i].buf[0] = 0; f[i].n = 0; f[i].max = max; f[i].masked = masked; }

const char *acctform_summary(void)
{
    if (!account_exists()) scopy(summary, "none", sizeof summary);
    else { scopy(summary, account_name(), 20); cat(summary, account_has_password() ? " (password)" : " (no password)", sizeof summary); }
    return summary;
}

static void identity(void) { who[0] = 0; cfg_get("user", who, sizeof who); if (!who[0]) scopy(who, "friend", sizeof who); }

void acctform_open(void)
{
    msg[0] = 0; identity();
    has_pw = account_has_password();
    focus = 0;
    if (!account_exists()) {
        mode = M_CREATE; nf = 3;
        fld_set(0, "Password (empty = none)", ACCT_PW_MAX, 1); fld_set(1, "Password again", ACCT_PW_MAX, 1); fld_set(2, "Hint (optional)", ACCT_HINT_MAX, 0);
    } else mode = M_MENU;
}

static void open_change(void)
{
    mode = M_CHANGE; focus = 0; nf = 0;
    if (has_pw) fld_set(nf++, "Current password", ACCT_PW_MAX, 1);
    fld_set(nf++, "New password (empty = none)", ACCT_PW_MAX, 1);
    fld_set(nf++, "New password again", ACCT_PW_MAX, 1);
    fld_set(nf++, "Hint (optional)", ACCT_HINT_MAX, 0);
    msg[0] = 0;
}
static void open_remove(void)
{
    mode = M_REMOVE; focus = 0; nf = 0; msg[0] = 0;
    if (has_pw) fld_set(nf++, "Current password", ACCT_PW_MAX, 1);
}

static u32 seed(void) { return seed_fn ? seed_fn() : 1; }
static int same(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }

static int submit(void)
{
    if (mode == M_CREATE) {
        if (!same(f[0].buf, f[1].buf)) { scopy(msg, "The two passwords differ.", sizeof msg); f[1].n = 0; f[1].buf[0] = 0; focus = 1; return 1; }
        if (account_create(who, f[0].buf, f[0].n ? f[2].buf : "", seed()) != 0) { scopy(msg, "Cannot save (no disk?).", sizeof msg); return 1; }
        mode = M_OFF; scopy(msg, "Account created. Log In at start.", sizeof msg); return 1;
    }
    if (mode == M_CHANGE) {
        const char *old = has_pw ? f[0].buf : "";
        int i = has_pw ? 1 : 0;
        if (!same(f[i].buf, f[i + 1].buf)) { scopy(msg, "The two new passwords differ.", sizeof msg); f[i + 1].n = 0; f[i + 1].buf[0] = 0; focus = i + 1; return 1; }
        int r = account_change(old, f[i].buf, f[i].n ? f[i + 2].buf : "", seed());
        if (r == 1) { scopy(msg, "Wrong current password.", sizeof msg); f[0].n = 0; f[0].buf[0] = 0; focus = 0; return 1; }
        if (r < 0) { scopy(msg, "Cannot save (no disk?).", sizeof msg); return 1; }
        mode = M_OFF; scopy(msg, "Password changed.", sizeof msg); return 1;
    }
    if (mode == M_REMOVE) {
        int r = account_remove(has_pw ? f[0].buf : "");
        if (r == 1) { scopy(msg, "Wrong password.", sizeof msg); f[0].n = 0; f[0].buf[0] = 0; return 1; }
        if (r < 0) { scopy(msg, "Cannot save (no disk?).", sizeof msg); return 1; }
        mode = M_OFF; scopy(msg, "Account removed.", sizeof msg); return 1;
    }
    return 1;
}

static int act(int a)
{
    if (a == A_CANCEL) { mode = M_OFF; msg[0] = 0; return 1; }
    if (mode == M_MENU) { if (a == A_CHANGE) open_change(); else if (a == A_REMOVE) open_remove(); return 1; }
    if (a == A_OK) return submit();
    return 1;
}

int acctform_key(const struct key_event *e)
{
    if (mode == M_OFF || !e->pressed) return 0;
    int enter = e->code == K_ENTER || e->code == K_KPENTER;
    if (e->code == K_ESC) return act(A_CANCEL);
    if (mode == M_MENU) {
        if (e->ch == 'c' || e->ch == 'C') return act(A_CHANGE);
        if (e->ch == 'r' || e->ch == 'R') return act(A_REMOVE);
        return 0;
    }
    if (e->code == K_TAB || e->code == K_DOWN) { if (nf) focus = (focus + 1) % nf; return 1; }
    if (e->code == K_UP) { if (nf) focus = (focus + nf - 1) % nf; return 1; }
    if (enter) { if (nf && focus < nf - 1) { focus++; return 1; } return act(A_OK); }
    if (!nf) return 0;
    struct fld *c = &f[focus];
    if (e->code == K_BACKSPACE) { if (c->n) c->buf[--c->n] = 0; msg[0] = 0; return 1; }
    if (e->ch >= 32 && e->ch < 127 && c->n < c->max) { c->buf[c->n++] = e->ch; c->buf[c->n] = 0; msg[0] = 0; return 1; }
    return 0;
}

int acctform_click(int rx, int ry)
{
    if (mode == M_OFF) return 0;
    for (int i = 0; i < nbtn; i++)
        if (rx >= btn[i].x && rx < btn[i].x + btn[i].w && ry >= btn[i].y && ry < btn[i].y + btn[i].h) return act(btn[i].act);
    return 0;
}

static void button(int x, int y, int w, const char *label, int a, int bx, int by)
{
    int h = FONT_H + 4;
    gfx_ui_button(x, y, w, h, 0);
    font_draw(x + 4, y + 2, label, C_BLACK, 1, w - 6);
    if (nbtn < 3) { btn[nbtn].x = x - bx; btn[nbtn].y = y - by; btn[nbtn].w = w; btn[nbtn].h = h; btn[nbtn].act = a; nbtn++; }
}

void acctform_draw(int x, int y, int w, int h)
{
    gfx_rect(x, y, w, h, C_FACE);
    nbtn = 0;
    int px = x + 4, py = y + 3, tw = w - 8, lh = FONT_H + 4;
    const char *title = mode == M_CREATE ? "Create account" : mode == M_CHANGE ? "Change password" : mode == M_REMOVE ? "Remove account" : "Account";
    font_draw(px, py, title, C_WINE, 1, tw); py += lh;
    char line[64];
    if (mode == M_MENU) {
        scopy(line, who, 20); cat(line, account_has_password() ? " (password)" : " (no password)", sizeof line);
        font_draw(px, py, line, C_BLACK, 1, tw); py += lh + 4;
        button(px, py, 24 * FONT_W < tw ? 24 * FONT_W : tw, "C: Change password", A_CHANGE, x, y); py += lh + 4;
        button(px, py, 24 * FONT_W < tw ? 24 * FONT_W : tw, "R: Remove account", A_REMOVE, x, y); py += lh + 4;
        button(px, py, 24 * FONT_W < tw ? 24 * FONT_W : tw, "Esc: Close", A_CANCEL, x, y);
    } else {
        if (mode == M_CREATE) { scopy(line, "Name: ", sizeof line); cat(line, who, sizeof line); font_draw(px, py, line, C_BLACK, 1, tw); py += lh; }
        else if (mode == M_REMOVE) { font_draw(px, py, has_pw ? "Type the password to remove it." : "Remove the account?", C_BLACK, 1, tw); py += lh; }
        for (int i = 0; i < nf; i++) {
            font_draw(px, py, f[i].label, C_DARK, 1, tw); py += FONT_H + 2;
            gfx_rect(px, py, tw, FONT_H + 4, C_LIGHT); gfx_bevel(px, py, tw, FONT_H + 4, 0);
            char s[40]; int k = 0, from = f[i].n > 38 ? f[i].n - 38 : 0;
            for (int j = from; j < f[i].n && k < 38; j++) s[k++] = f[i].masked ? '*' : f[i].buf[j];
            if (i == focus) s[k++] = '_';
            s[k] = 0;
            const char *t = s; while (*t && font_width(t, 1) > tw - 8) t++;                       /* the tail that fits */
            font_draw(px + 3, py + 2, t, C_BLACK, 1, tw - 6);
            py += FONT_H + 6;
        }
        if (msg[0]) { font_draw(px, py, msg, C_WINE, 1, tw); py += lh; }
        if (py + FONT_H + 4 <= y + h) {
            const char *ok = mode == M_CREATE ? "Enter: Create" : mode == M_CHANGE ? "Enter: Save" : "Enter: Remove";
            int ow = font_width(ok, 1) + 14;
            button(px, py, ow < tw ? ow : tw, ok, A_OK, x, y);
            if (px + ow + 4 + 10 * FONT_W <= x + w) button(px + ow + 4, py, 10 * FONT_W, "Esc: Back", A_CANCEL, x, y);
        }
    }
}
