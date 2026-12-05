#include "setup.h"
#include "install.h"
#include "gfx.h"
#include "font.h"
#include "fancy.h"

#define MAXD 8
static struct setup_disk *disks; static int ndisks, sel, scr, cursor_btn;
static const struct pack *pk; static u32 serial_no; static void (*snd)(int);
static u32 now, t0, last_draw_tick; static int dirty;
static char typed[8]; static int ntyped;
static struct install ins; static int ins_ok;
static int quip_i;
static u32 done_at;

static const char *const greet[] = { "Hello!", "Hola!", "Bonjour!", "Ciao!", "Hallo!", "Ola!", "Salut!", "Hej!", "Aloha!", "Moin!", "Privet!", "Namaste!" };
#define NGREET 12
static const char *const quips[] = {
    "Teaching the pixels to behave...", "Polishing all eight interface colours...", "Hiding the wallpaper under the carpet...",
    "Convincing the disk it wants this...", "Counting the sectors twice, just in case...", "Asking the clock what time it is...",
    "Tucking the kernel in for the night...", "Sharpening the tiles...", "Feeding the mouse cursor...",
    "Reading it all back. Trust, but verify.", "Teaching the speaker to hum a tune...", "Dusting off the FAT. All of it.",
};
#define NQUIP 12

static void say(int s) { if (snd) snd(s); }

void setup_start(const struct pack *p, struct setup_disk *d, int n, u32 serial, void (*sound)(int))
{
    pk = p; disks = d; ndisks = n > MAXD ? MAXD : n; serial_no = serial; snd = sound;
    sel = 0; while (sel < ndisks && disks[sel].is_installer) sel++;
    if (sel >= ndisks) sel = 0;
    scr = SU_HELLO; cursor_btn = 0; ntyped = 0; typed[0] = 0; quip_i = 0; ins_ok = 0; dirty = 1; t0 = now; done_at = 0;
}
int setup_screen(void) { return scr; }
int setup_selected(void) { return sel; }
int setup_wants_frame(void) { return dirty; }

/* ---------- layout (shared by drawing and clicks) ---------- */
static struct fx_btn bt[4]; static int nbt;
static int scale(void) { return fx_scale(); }
static void addbtn(int i, int n, const char *label, int id, int on) { fx_button_place(&bt[i], i, n, label, id, on); }
enum { B_INSTALL = 1, B_TRY, B_BACK, B_NEXT, B_ERASE, B_RESTART, B_RETRY };
static int match(void) { return ntyped == 5 && (typed[0] | 32) == 'd' && (typed[1] | 32) == 'a' && (typed[2] | 32) == 'r' && (typed[3] | 32) == 'c' && (typed[4] | 32) == 'y'; }
static int has_target(void) { return ndisks > 0 && !disks[sel].is_installer; }
static void layout(void)
{
    nbt = 0;
    switch (scr) {
    case SU_HELLO:   addbtn(0, 2, "Install darcy!", B_INSTALL, 1); addbtn(1, 2, "Try darcy!", B_TRY, 1); nbt = 2; break;
    case SU_DISKS:   addbtn(0, 2, "Back", B_BACK, 1); addbtn(1, 2, "Next", B_NEXT, has_target()); nbt = 2; break;
    case SU_CONFIRM: addbtn(0, 2, "Back", B_BACK, 1); addbtn(1, 2, "Erase and install", B_ERASE, match()); nbt = 2; break;
    case SU_DONE:    addbtn(0, 1, "Restart", B_RESTART, 1); nbt = 1; break;
    case SU_FAIL:    addbtn(0, 3, "Try again", B_RETRY, 1); addbtn(1, 3, "Back", B_BACK, 1); addbtn(2, 3, "Try darcy!", B_TRY, 1); nbt = 3; break;
    default: break;
    }
}
static int row_h(void) { return 14 * scale(); }
static void rows_rect(int *x, int *y, int *w, int *h)
{
    int px, py, pw, ph; fx_panel(&px, &py, &pw, &ph); int s = scale();
    *x = px + 12 * s; *y = py + 100 * s; *w = pw - 24 * s; *h = ph - 100 * s - 12 * s - 22 * s - 10 * s;
}

/* ---------- actions ---------- */
static int begin_install(void)
{
    static const char cfg[] = "oobe=pending\n";
    ins_ok = install_begin(&ins, &disks[sel].dev, pk, serial_no ? serial_no : (now * 2654435761u) ^ 0xD4C1u, cfg) == INS_OK;
    scr = ins_ok ? SU_INSTALL : SU_FAIL; quip_i = 0; t0 = now; dirty = 1; say(ins_ok ? SS_GO : SS_BAD);
    return SA_NONE;
}
static int act(int id)
{
    switch (id) {
    case B_INSTALL: scr = SU_DISKS; say(SS_PICK); break;
    case B_TRY: return SA_TRY;
    case B_BACK: scr = (scr == SU_FAIL || scr == SU_CONFIRM) ? SU_DISKS : SU_HELLO; ntyped = 0; typed[0] = 0; say(SS_MOVE); break;
    case B_NEXT: if (!has_target()) { say(SS_BAD); break; } scr = SU_CONFIRM; ntyped = 0; typed[0] = 0; say(SS_PICK); break;
    case B_ERASE: if (!match()) { say(SS_BAD); break; } return begin_install();
    case B_RETRY: return begin_install();
    case B_RESTART: return SA_RESTART;
    }
    dirty = 1; cursor_btn = scr == SU_DISKS ? 1 : 0;           /* the main button of a screen has the keyboard focus */
    return SA_NONE;
}

int setup_click(int x, int y)
{
    layout();
    for (int i = 0; i < nbt; i++)
        if (x >= bt[i].x && x < bt[i].x + bt[i].w && y >= bt[i].y && y < bt[i].y + bt[i].h) { if (!bt[i].on) { say(SS_BAD); return SA_NONE; } return act(bt[i].id); }
    if (scr == SU_DISKS) {
        int rx, ry, rw, rh; rows_rect(&rx, &ry, &rw, &rh);
        if (x >= rx && x < rx + rw && y >= ry && y < ry + rh) {
            int i = (y - ry) / row_h();
            if (i < ndisks) { sel = i; dirty = 1; say(disks[i].is_installer ? SS_BAD : SS_MOVE); }
        }
    }
    return SA_NONE;
}

int setup_key(const struct key_event *e)
{
    if (!e->pressed) return SA_NONE;
    layout();
    if (scr == SU_INSTALL) return SA_NONE;                  /* no keys while writing the disk */
    if (scr == SU_CONFIRM) {                                /* type the word */
        if (e->code == K_BACKSPACE) { if (ntyped) typed[--ntyped] = 0; dirty = 1; return SA_NONE; }
        if (e->code == K_ESC) return act(B_BACK);
        if (e->code == K_ENTER || e->code == K_KPENTER) return match() ? act(B_ERASE) : (say(SS_BAD), SA_NONE);
        char c = e->ch;
        if (((c | 32) >= 'a' && (c | 32) <= 'z') && ntyped < 7) { typed[ntyped++] = c; typed[ntyped] = 0; dirty = 1; say(SS_MOVE); }
        return SA_NONE;
    }
    if (e->code == K_ESC) { if (scr == SU_DISKS || scr == SU_FAIL) return act(B_BACK); return SA_NONE; }
    if (scr == SU_DISKS && (e->code == K_UP || e->code == K_DOWN)) {
        int d = e->code == K_UP ? -1 : 1, n = sel + d;
        if (n >= 0 && n < ndisks) { sel = n; dirty = 1; say(SS_MOVE); }
        return SA_NONE;
    }
    if (e->code == K_LEFT || e->code == K_UP) { if (cursor_btn > 0) cursor_btn--; dirty = 1; say(SS_MOVE); return SA_NONE; }
    if (e->code == K_RIGHT || e->code == K_DOWN || e->code == K_TAB) { if (cursor_btn < nbt - 1) cursor_btn++; else if (e->code == K_TAB) cursor_btn = 0; dirty = 1; say(SS_MOVE); return SA_NONE; }
    if (scr == SU_HELLO && (e->ch == '1' || e->ch == '2')) return act(e->ch == '1' ? B_INSTALL : B_TRY);
    if (e->code == K_ENTER || e->code == K_KPENTER) {
        if (cursor_btn >= nbt) cursor_btn = 0;
        if (!bt[cursor_btn].on) { say(SS_BAD); return SA_NONE; }
        return act(bt[cursor_btn].id);
    }
    return SA_NONE;
}

int setup_tick(u32 ticks)
{
    now = ticks;
    if (scr == SU_INSTALL) {
        int r = install_step(&ins);                         /* one small step per call keeps the bar and the mouse lively */
        quip_i = (int)((now - t0) / 250) % NQUIP;
        if (r == 0) { scr = SU_DONE; done_at = now; say(SS_DONE); }
        else if (r < 0) { scr = SU_FAIL; say(SS_BAD); }
        dirty = 1;
    } else if (now - last_draw_tick >= 4) dirty = 1;       /* the animations: about 25 frames a second */
    return SA_NONE;
}

/* ---------- drawing ---------- */
#define text fx_text
#define ctext fx_ctext
void setup_draw(void)
{
    int px, py, pw, ph, s = scale(); fx_panel(&px, &py, &pw, &ph);
    u32 t = now - t0; last_draw_tick = now; dirty = 0;
    layout();
    fx_background();
    fx_window(t);
    int cx = px + pw / 2, body = fx_body_y();
    switch (scr) {
    case SU_HELLO: {
        int gi = (int)(t / 120) % NGREET; const char *g = greet[gi];
        int shown = (int)((t % 120) / 6) + 1, len = 0; while (g[len]) len++;
        char tmp[16]; int k = 0; for (; k < len && k < shown; k++) tmp[k] = g[k]; tmp[k] = 0;
        ctext(cx, body + 6 * s, tmp, C_WINE, 3 * s);
        ctext(cx, body + 46 * s, "Welcome. This will only take a few minutes.", C_BLACK, s);
        ctext(cx, body + 62 * s, "darcy! is small, fast and a bit cheeky.", C_DARK, s);
        ctext(cx, body + 86 * s, "Install it on this computer, or just try it:", C_BLACK, s);
        ctext(cx, body + 100 * s, "nothing is written to any disk when you try.", C_DARK, s);
        break; }
    case SU_DISKS: {
        text(px + 12 * s, body, "Where should darcy! live?", C_BLACK, s);
        text(px + 12 * s, body + 12 * s, "The whole disk is used. Everything on it goes away.", C_WINE, s);
        int rx, ry, rw, rh; rows_rect(&rx, &ry, &rw, &rh);
        gfx_rect(rx, ry, rw, rh, C_LIGHT); gfx_bevel(rx, ry, rw, rh, 0);
        if (!ndisks) {
            text(rx + 8, ry + 8, "No disks found.", C_BLACK, s);
            text(rx + 8, ry + 8 + 14 * s, "Set SATA to IDE / Compatibility mode in the BIOS,", C_DARK, s);
            text(rx + 8, ry + 8 + 26 * s, "then start the installer again.", C_DARK, s);
        }
        for (int i = 0; i < ndisks && (i + 1) * row_h() <= rh; i++) {
            int y = ry + i * row_h(); char sz[16];
            if (i == sel) gfx_rect(rx + 2, y + 1, rw - 4, row_h() - 1, disks[i].is_installer ? C_SHADOW : C_WINE);
            u8 c = i == sel ? C_LIGHT : (disks[i].is_installer ? C_SHADOW : C_BLACK);
            text(rx + 6, y + (row_h() - 8 * s) / 2, disks[i].model[0] ? disks[i].model : "Unnamed disk", c, s);
            const char *r = disks[i].is_installer ? "installer" : fx_size_text(disks[i].sectors, sz);
            text(rx + rw - 8 - font_width(r, s), y + (row_h() - 8 * s) / 2, r, c, s);
        }
        break; }
    case SU_CONFIRM: {
        char sz[16];
        ctext(cx, body, "Last chance to change your mind!", C_WINE, s);
        ctext(cx, body + 18 * s, disks[sel].model[0] ? disks[sel].model : "Unnamed disk", C_BLACK, s);
        ctext(cx, body + 30 * s, fx_size_text(disks[sel].sectors, sz), C_BLACK, s);
        ctext(cx, body + 52 * s, "will be erased completely.", C_BLACK, s);
        ctext(cx, body + 76 * s, "Type DARCY to say yes:", C_BLACK, s);
        int bw = 8 * 8 * s + 16, bx = cx - bw / 2, by = body + 92 * s;
        gfx_rect(bx, by, bw, 14 * s + 6, C_LIGHT); gfx_bevel(bx, by, bw, 14 * s + 6, 0);
        text(bx + 8, by + 3 + 3 * s, typed, C_BLACK, s);
        if ((t / 25) & 1) gfx_rect(bx + 8 + font_width(typed, s), by + 4, 2 * s, 12 * s, C_WINE);
        break; }
    case SU_INSTALL: {
        int pc = install_percent(&ins), bx = px + 20 * s, bw = pw - 40 * s, by = body + 46 * s, bh = 18 * s;
        ctext(cx, body + 4 * s, install_step_name(&ins), C_BLACK, s);
        ctext(cx, body + 20 * s, quips[quip_i], C_DARK, s);
        gfx_rect(bx, by, bw, bh, C_LIGHT); gfx_bevel(bx, by, bw, bh, 0);
        int fw = (bw - 4) * pc / 100;
        gfx_rect(bx + 2, by + 2, fw, bh - 4, C_WINE);
        gfx_hatch(bx + 2 - (int)((t / 3) & 7), by + 2, fw, bh - 4, C_WINE_DIM);
        gfx_rect(bx + 2, by + 2, 2, bh - 4, C_WINE); gfx_rect(bx + 2 + fw - 1, by + 2, 1, bh - 4, C_WINE);
        int fx = bx + 2 + fw - 7 * s, fy = by - 14 * s + (((t / 8) & 1) ? 1 : 0);        /* the little darcy! walks along the bar */
        if (fx < bx) fx = bx;
        fx_face(fx, fy, 12 * s, (t / 40) % 9 == 0);
        char num[6]; int n = 0; if (pc >= 100) num[n++] = '1', num[n++] = '0', num[n++] = '0'; else { if (pc >= 10) num[n++] = (char)('0' + pc / 10); num[n++] = (char)('0' + pc % 10); }
        num[n++] = '%'; num[n] = 0;
        ctext(cx, by + bh + 8 * s, num, C_BLACK, 2 * s);
        ctext(cx, by + bh + 34 * s, "Please do not switch the computer off.", C_DARK, s);
        break; }
    case SU_DONE: {
        ctext(cx, body + 2 * s, "All done!", C_WINE, 3 * s);
        ctext(cx, body + 40 * s, "darcy! is now on your disk.", C_BLACK, s);
        ctext(cx, body + 56 * s, "Take out the USB stick or the installer disk,", C_BLACK, s);
        ctext(cx, body + 68 * s, "then press Restart. The first start has a few", C_BLACK, s);
        ctext(cx, body + 80 * s, "questions, and no more than a minute.", C_BLACK, s);
        fx_face(cx - 8 * s, body + 100 * s + fx_bounce(t, 0), 16 * s, (t / 40) % 9 == 0);
        fx_confetti(now - done_at, body + 98 * s, py + ph - 40 * s);
        break; }
    case SU_FAIL: {
        ctext(cx, body + 4 * s, "Oops. That did not work.", C_WINE, 2 * s);
        ctext(cx, body + 36 * s, install_strerror(ins.err), C_BLACK, s);
        if (ins.fs_err) { ctext(cx, body + 50 * s, fat_strerror(ins.fs_err), C_DARK, s); }
        ctext(cx, body + 74 * s, "Nothing half-finished can start: the disk is safe", C_BLACK, s);
        ctext(cx, body + 86 * s, "to try again, or to use for something else.", C_BLACK, s);
        break; }
    }
    for (int i = 0; i < nbt; i++) fx_button(&bt[i], i == cursor_btn);
    if (scr == SU_HELLO) ctext(cx, py + ph - 22 * s - 28 * s, "(keys: 1 = Install, 2 = Try, Tab and Enter work too)", C_SHADOW, 1);
}
