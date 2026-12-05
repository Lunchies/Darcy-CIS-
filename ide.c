#include "ide.h"
#include "basic.h"
#include "notes.h"
#include "gfx.h"
#include "font.h"
#include "heap.h"
#include "settings.h"

/* Pcodixed: see ide.h. Layout (top to bottom): header bar, code (line numbers + text), the output of the running program, command line. */
#define MAXLINES 700
#define OCOLS_MAX 80
#define OROWS_MAX 30
#define HIST 4
#define STEP_BUDGET 1500

static const struct ide_io *io;
static unsigned now_ms, last_draw, blink_ref;
static int last_vis = 1;

static char *buf;               /* the program text, buf[len] == 0 */
static u16 *ls;                 /* start of every line */
static u8 *scr;                 /* the output screen: characters, then attributes */
static void *bmem;              /* the interpreter's memory */
static int mem_failed;
static int len, caret, top, left, nl = 1, dirty, want_col = -1, err_line;
static char path[64];

static int mode = IDE_CMD;
static char cmd[64]; static int cmd_n;
static char hist[HIST][64]; static int nhist, hpos;
static char msg[72]; static int msg_err;
static char armed[72];

/* output screen */
static int oc = 40, orr = 8, ocur_r, ocur_c, oattr, show_out, out_dirty;
/* run state */
static int running;             /* a program has started and not finished */
static char inbuf[80]; static int in_n, in_active;
static u8 keyq[8]; static int kq_n;
/* sizes from the last draw */
static int g_ecols = 40, g_erows = 8, g_w = 360, g_h = 260;

struct lay { int fs, cw, lh, hh, cbh, ey, eh, oy, oh, gut, ecols, erows, ocols, orows; };
static struct lay LL;

/* ---------- small helpers ---------- */
static int slen(const char *s) { int n = 0; while (s[n]) n++; return n; }
static void scopy(char *d, const char *s, int max) { int i = 0; for (; s[i] && i < max - 1; i++) d[i] = s[i]; d[i] = 0; }
static int seq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static int lower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static void utoa_(char *d, int v)
{
    char t[12]; int n = 0;
    if (v <= 0) { d[0] = '0'; d[1] = 0; return; }
    while (v) { t[n++] = (char)('0' + v % 10); v /= 10; }
    for (int i = 0; i < n; i++) d[i] = t[n - 1 - i];
    d[n] = 0;
}
static void set_msg(const char *m, int err) { scopy(msg, m, sizeof msg); msg_err = err; }
static void set_msg2(const char *a, const char *b, int err)
{
    int n = slen(a);
    scopy(msg, a, sizeof msg);
    if (n < (int)sizeof msg - 1) scopy(msg + n, b, (int)sizeof msg - n);
    msg_err = err;
}
static const char *base_of(const char *p) { const char *b = p; for (; *p; p++) if (*p == '/') b = p + 1; return b; }

void ide_set_io(const struct ide_io *i) { io = i; }
void ide_set_now(unsigned ms) { now_ms = ms; }

static int ensure_mem(void)
{
    if (buf) return 1;
    if (mem_failed) return 0;
    buf = kcalloc(IDE_MAX + 2);
    ls = kcalloc((MAXLINES + 2) * 2);
    scr = kcalloc(OCOLS_MAX * OROWS_MAX * 2);
    if (!buf || !ls || !scr) { kfree(buf); kfree(ls); kfree(scr); buf = 0; ls = 0; scr = 0; mem_failed = 1; return 0; }
    nl = 1; ls[0] = 0;
    return 1;
}

/* ---------- the text ---------- */
static void relayout(void)
{
    nl = 1; ls[0] = 0;
    for (int i = 0; i < len; i++) if (buf[i] == '\n' && nl < MAXLINES) ls[nl++] = (u16)(i + 1);
}
static int line_of(int pos)
{
    int l = 0;
    while (l + 1 < nl && ls[l + 1] <= pos) l++;
    return l;
}
static int line_len(int l) { int e = l + 1 < nl ? ls[l + 1] - 1 : len; return e - ls[l]; }
static void keep_caret(void)
{
    int l = line_of(caret), c = caret - ls[l];
    if (l < top) top = l;
    if (l >= top + g_erows) top = l - g_erows + 1;
    if (top < 0) top = 0;
    if (c < left) left = c;
    if (c >= left + g_ecols) left = c - g_ecols + 1;
    if (left < 0) left = 0;
}
static void touch(void) { dirty = 1; err_line = 0; blink_ref = now_ms; }
static int insert_c(char c)
{
    if (len >= IDE_MAX) { set_msg("The program is full", 1); return 0; }
    if (c == '\n' && nl >= MAXLINES) { set_msg("Too many lines (700)", 1); return 0; }
    for (int i = len; i > caret; i--) buf[i] = buf[i - 1];
    buf[caret++] = c; len++; buf[len] = 0;
    relayout(); touch();
    return 1;
}
static void delete_at(int pos)
{
    if (pos < 0 || pos >= len) return;
    for (int i = pos; i < len - 1; i++) buf[i] = buf[i + 1];
    len--; buf[len] = 0;
    relayout(); touch();
}
static void set_text_(const char *t, int n)
{
    if (n > IDE_MAX) n = IDE_MAX;
    int k = 0;
    for (int i = 0; i < n && k < IDE_MAX; i++) {
        char c = t[i];
        if (c == '\r') continue;
        if (c == '\t') { buf[k++] = ' '; if (k < IDE_MAX) buf[k++] = ' '; continue; }
        if (c != '\n' && (c < 32 || c > 126)) c = '?';
        buf[k++] = c;
    }
    len = k; buf[len] = 0; caret = 0; top = 0; left = 0; want_col = -1; err_line = 0;
    relayout();
}
void ide_set_text(const char *t, int n) { if (!ensure_mem()) return; set_text_(t, n); dirty = 0; path[0] = 0; }

/* ---------- the output screen ---------- */
static void g_clear(void)
{
    for (int i = 0; i < oc * orr; i++) { scr[i] = ' '; scr[OCOLS_MAX * OROWS_MAX + i] = 0; }
    ocur_r = ocur_c = 0; out_dirty = 1;
}
static void g_scroll(void)
{
    for (int r = 1; r < orr; r++) for (int c = 0; c < oc; c++) {
        scr[(r - 1) * oc + c] = scr[r * oc + c];
        scr[OCOLS_MAX * OROWS_MAX + (r - 1) * oc + c] = scr[OCOLS_MAX * OROWS_MAX + r * oc + c];
    }
    for (int c = 0; c < oc; c++) { scr[(orr - 1) * oc + c] = ' '; scr[OCOLS_MAX * OROWS_MAX + (orr - 1) * oc + c] = 0; }
}
static void g_newline(void) { ocur_c = 0; if (ocur_r + 1 >= orr) g_scroll(); else ocur_r++; }
static void g_put(char c)
{
    out_dirty = 1;
    if (c == '\n') { g_newline(); return; }
    if (c == '\r') return;
    if (ocur_c >= oc) g_newline();
    if (c < 32 || c > 126) c = '?';
    scr[ocur_r * oc + ocur_c] = (u8)c;
    scr[OCOLS_MAX * OROWS_MAX + ocur_r * oc + ocur_c] = (u8)oattr;
    ocur_c++;
}
static void g_puts(const char *s) { for (; *s; s++) g_put(*s); }
static void g_back(void)                                  /* the Backspace of an INPUT line */
{
    if (ocur_c == 0) { if (ocur_r == 0) return; ocur_r--; ocur_c = oc; }
    ocur_c--;
    scr[ocur_r * oc + ocur_c] = ' ';
    out_dirty = 1;
}
static void h_cls(void) { g_clear(); }
static void h_locate(int r, int c)
{
    if (r > 0) ocur_r = r - 1 < orr ? r - 1 : orr - 1;
    if (c > 0) ocur_c = c - 1 < oc ? c - 1 : oc - 1;
    out_dirty = 1;
}
static void h_color(int f, int b) { (void)b; if (f >= 0) oattr = !(f == 7 || f == 15 || f == 0); }
static void h_beep(void) { if (io && io->sound) io->sound(1); }
static int h_row(void) { return ocur_r; }
static int h_col(void) { return ocur_c; }
static int h_cols(void) { return oc; }
static int h_rows(void) { return orr; }
static unsigned h_ms(void) { return now_ms; }
static int h_inkey(void)
{
    if (!kq_n) return 0;
    int k = keyq[0];
    for (int i = 1; i < kq_n; i++) keyq[i - 1] = keyq[i];
    kq_n--;
    return k;
}
static int h_break(void) { return io && io->break_pressed ? io->break_pressed() : 0; }
static const struct bas_io bio = { g_put, h_cls, h_locate, h_color, h_beep, h_row, h_col, h_cols, h_rows, h_ms, h_inkey, h_break };

static void layout(int w, int h, int showout, struct lay *L)
{
    int fs = settings_font_scale();
    L->fs = fs; L->cw = FONT_W * fs; L->lh = FONT_H * fs + 2;
    L->hh = L->lh + 3; L->cbh = L->lh + 5;
    int body = h - L->hh - L->cbh;
    if (body < L->lh * 2) body = L->lh * 2;
    L->ey = L->hh;
    L->orows = 0; L->oh = 0;
    if (showout) {
        int r = (body * 2 / 5 - 4) / L->lh;
        if (r < 3) r = 3;
        if (r * L->lh + 4 > body - L->lh * 2) r = (body - L->lh * 2 - 4) / L->lh;
        if (r < 1) r = 1;
        L->orows = r; L->oh = r * L->lh + 4;
    }
    L->eh = body - L->oh - (showout ? 2 : 0);
    L->oy = L->ey + L->eh + 2;
    L->gut = 4 * L->cw + 6;
    L->erows = (L->eh - 2) / L->lh; if (L->erows < 1) L->erows = 1;
    L->ecols = (w - L->gut - 4) / L->cw; if (L->ecols < 1) L->ecols = 1;
    L->ocols = (w - 6) / L->cw; if (L->ocols < 1) L->ocols = 1;
}
static void size_output(void)                              /* the output screen takes the size of the pane it will be shown in */
{
    struct lay L; layout(g_w, g_h, 1, &L);
    oc = L.ocols > OCOLS_MAX ? OCOLS_MAX : L.ocols;
    orr = L.orows > OROWS_MAX ? OROWS_MAX : L.orows;
    if (oc < 20) oc = 20;
    if (orr < 4) orr = 4;
}
static void prepare_output(void) { size_output(); g_clear(); oattr = 0; show_out = 1; }

/* ---------- running ---------- */
static void finish(int st)
{
    running = 0; in_active = 0; in_n = 0;
    if (st == BS_END) set_msg("Program finished", 0);
    else if (st == BS_STOP) set_msg("Stopped", 0);
    else {
        char n[12]; utoa_(n, bas_error_line());
        set_msg2(bas_error(), "", 1);
        int k = slen(msg);
        if (bas_error_line() > 0 && k < (int)sizeof msg - 12) { scopy(msg + k, " in line ", (int)sizeof msg - k); k = slen(msg); scopy(msg + k, n, (int)sizeof msg - k); }
        err_line = bas_error_line();
        if (err_line > 0 && err_line <= nl) { caret = ls[err_line - 1]; keep_caret(); }
    }
    out_dirty = 1;
    mode = IDE_CMD;
}
static int start_run(void)
{
    if (running) return 0;
    if (len == 0) { set_msg("Nothing to run: the program is empty", 1); return 1; }
    if (!bmem) bmem = kmalloc(bas_mem_needed() + 16);
    if (!bmem) { set_msg("Not enough memory to run", 1); return 1; }
    prepare_output();
    kq_n = 0; in_n = 0; in_active = 0; err_line = 0; msg[0] = 0;
    buf[len] = 0;
    void *m = (void *)(((unsigned long)bmem + 7ul) & ~7ul);
    if (bas_start(buf, len, &bio, m, bas_mem_needed()) != 0) { finish(BS_ERROR); return 1; }
    running = 1; mode = IDE_CMD; last_draw = now_ms;
    return 1;
}
int ide_active(void) { if (!running) return 0; int s = bas_state(); return s == BS_RUN || s == BS_INPUT || s == BS_SLEEP; }
int ide_running(void) { return running && bas_state() == BS_RUN; }
void ide_abort(void) { if (running) { bas_stop(); finish(BS_STOP); } }
int ide_tick(unsigned now)
{
    now_ms = now;
    if (!running) return 0;
    int st = bas_state();
    if (st != BS_INPUT) st = bas_step(STEP_BUDGET);
    if (st == BS_INPUT) in_active = 1;
    if (st == BS_END || st == BS_ERROR || st == BS_STOP) { finish(st); out_dirty = 0; last_draw = now; return 1; }
    if (out_dirty && (unsigned)(now - last_draw) >= 40u) { out_dirty = 0; last_draw = now; return 1; }
    return 0;
}

/* ---------- commands ---------- */
int ide_make_name(const char *in, char *out)
{
    char t[40]; int n = 0, dot = 0;
    while (*in == ' ') in++;
    for (; *in && n < 30; in++) { if (*in == '.') dot = 1; t[n++] = *in; }
    while (n > 0 && t[n - 1] == ' ') n--;
    if (n == 0) return 0;
    if (!dot) { t[n++] = '.'; t[n++] = 'B'; t[n++] = 'A'; t[n++] = 'S'; }
    t[n] = 0;
    return notes_make_name(t, out);
}
static void full_path(const char *name, char *out, int max)
{
    const char *f = io && io->folder ? io->folder() : "/";
    int n = 0;
    if (!(f[0] == '/' && f[1] == 0)) { scopy(out, f, max); n = slen(out); }
    if (n < max - 1) out[n++] = '/';
    scopy(out + n, name, max - n);
}
static int confirm(const char *what)                      /* 1 = the same command was repeated: go on */
{
    if (!dirty || seq(armed, what)) { armed[0] = 0; return 1; }
    scopy(armed, what, sizeof armed);
    set_msg("Unsaved changes: save first, or repeat the command to drop them", 1);
    return 0;
}
static void list_files(void)
{
    prepare_output();
    const char *f = io && io->folder ? io->folder() : "/";
    g_puts("Programs in "); g_puts(f); g_puts(":\n");
    char nm[16]; int n = 0;
    for (int i = 0; io && io->list && io->list(f, i, nm, sizeof nm); i++) {
        int k = slen(nm);
        if (k > 4 && lower(nm[k - 1]) == 's' && lower(nm[k - 2]) == 'a' && lower(nm[k - 3]) == 'b' && nm[k - 4] == '.') { g_puts("  "); g_puts(nm); g_puts("\n"); n++; }
    }
    if (!n) g_puts("  (none: write one and use  save NAME)\n");
    else g_puts("Use  open NAME\n");
}
static void help(void)
{
    prepare_output();
    g_puts("Commands:\n new   open NAME   dir (list programs)\n save   save as NAME\n run (F5)   edit   clear   exit\nEsc: code <-> commands; stops a run\n");
}
static void do_open(const char *name)
{
    char nm[16], p[64];
    if (!ide_make_name(name, nm)) { set_msg("That is not a usable file name", 1); return; }
    full_path(nm, p, sizeof p);
    char *rb = kmalloc(IDE_MAX + 4);
    if (!rb) { set_msg("Not enough memory", 1); return; }
    int n = io && io->read ? io->read(p, rb, IDE_MAX + 2) : -1;
    if (n < 0) { kfree(rb); set_msg2("No such program: ", nm, 1); return; }
    if (n > IDE_MAX) { kfree(rb); set_msg2(nm, " is too big (8000 characters at most)", 1); return; }
    set_text_(rb, n); kfree(rb);
    scopy(path, p, sizeof path); dirty = 0; show_out = 0;
    char c[12]; utoa_(c, nl);
    set_msg2("Opened ", nm, 0);
    int k = slen(msg); scopy(msg + k, ", lines: ", (int)sizeof msg - k); k = slen(msg); scopy(msg + k, c, (int)sizeof msg - k);
}
static int do_save(const char *name, int as)
{
    char nm[16], p[64];
    if (name[0]) {
        if (!ide_make_name(name, nm)) { set_msg("That is not a usable file name", 1); return 0; }
        full_path(nm, p, sizeof p);
        if (!seq(p, path) && io->exists && io->exists(p)) {
            char what[72]; scopy(what, "save ", sizeof what); scopy(what + 5, p, (int)sizeof what - 5);
            if (!seq(armed, what)) { scopy(armed, what, sizeof armed); set_msg2(nm, " exists: repeat the command to replace it", 1); return 0; }
            armed[0] = 0;
        }
    } else {
        if (!path[0]) { set_msg("Give a name:  save NAME", 1); return 0; }
        scopy(p, path, sizeof p); scopy(nm, base_of(path), sizeof nm);
    }
    (void)as;
    if (!io || !io->write || io->write(p, buf, len) != 0) { set_msg("Could not save (disk full or read-only)", 1); if (io && io->sound) io->sound(0); return 0; }
    scopy(path, p, sizeof path); dirty = 0;
    set_msg2("Saved ", nm, 0);
    if (io->saved) io->saved();
    if (io->sound) io->sound(1);
    return 1;
}
int ide_command(const char *line)
{
    if (!ensure_mem()) return 0;
    char w[16]; int n = 0;
    while (*line == ' ') line++;
    while (*line && *line != ' ' && n < 15) w[n++] = (char)lower(*line++);
    w[n] = 0;
    while (*line == ' ') line++;
    char arg[48]; scopy(arg, line, sizeof arg);
    for (int k = slen(arg); k > 0 && arg[k - 1] == ' '; k--) arg[k - 1] = 0;
    msg[0] = 0; msg_err = 0;
    if (!w[0]) return 1;
    if (!seq(w, "new") && !seq(w, "open") && !seq(w, "exit") && !seq(w, "quit") && !seq(w, "close") && !seq(w, "save")) armed[0] = 0;
    if (running) { if (seq(w, "stop")) { ide_abort(); return 1; } set_msg("A program is running: Esc stops it", 1); return 1; }
    if (seq(w, "new")) {
        if (!confirm("new")) return 1;
        len = 0; buf[0] = 0; caret = top = left = 0; relayout(); dirty = 0; path[0] = 0; err_line = 0; show_out = 0; want_col = -1;
        mode = IDE_EDIT; set_msg("New program: write your code (Esc: commands)", 0);
    } else if (seq(w, "open")) {
        if (!arg[0]) { list_files(); return 1; }
        char what[72]; scopy(what, "open ", sizeof what); scopy(what + 5, arg, (int)sizeof what - 5);
        if (!confirm(what)) return 1;
        do_open(arg);
    } else if (seq(w, "dir") || seq(w, "ls") || seq(w, "list")) list_files();
    else if (seq(w, "save")) {
        if (arg[0] == 'a' && arg[1] == 's' && (arg[2] == ' ' || arg[2] == 0)) { char *a = arg + 2; while (*a == ' ') a++; if (!*a) { set_msg("Give a name:  save as NAME", 1); return 1; } do_save(a, 1); }
        else do_save(arg, 0);
    } else if (seq(w, "run") || seq(w, "start")) start_run();
    else if (seq(w, "edit")) { mode = IDE_EDIT; blink_ref = now_ms; }
    else if (seq(w, "clear") || seq(w, "cls")) { show_out = 0; err_line = 0; }
    else if (seq(w, "help") || seq(w, "?")) help();
    else if (seq(w, "exit") || seq(w, "quit") || seq(w, "close")) {
        if (!confirm("exit")) return 1;
        if (io && io->close) io->close();
    } else set_msg2("Unknown command: ", w, 1);
    return 1;
}

/* ---------- keys ---------- */
static int key_running(const struct key_event *e)
{
    if (e->code == K_ESC || ((e->mods & KMOD_CTRL) && e->code == 0x2E)) { ide_abort(); return 1; }
    if (bas_state() == BS_INPUT) {
        if (e->code == K_ENTER || e->code == K_KPENTER) {
            inbuf[in_n] = 0; g_put('\n');
            bas_input(inbuf);
            in_n = 0; in_active = bas_state() == BS_INPUT;
            return 1;
        }
        if (e->code == K_BACKSPACE) { if (in_n > 0) { in_n--; g_back(); } return 1; }
        if (e->ch >= 32 && e->ch < 127 && in_n < (int)sizeof inbuf - 2) { inbuf[in_n++] = e->ch; g_put(e->ch); return 1; }
        return 0;
    }
    int k = 0;                                           /* INKEY$: the character; arrows are the classic cursor codes 28..31 */
    if (e->code == K_ENTER || e->code == K_KPENTER) k = 13;
    else if (e->code == K_BACKSPACE) k = 8;
    else if (e->code == K_TAB) k = 9;
    else if (e->code == K_UP) k = 30; else if (e->code == K_DOWN) k = 31; else if (e->code == K_LEFT) k = 29; else if (e->code == K_RIGHT) k = 28;
    else if (e->ch >= 32 && e->ch < 127) k = (u8)e->ch;
    if (k && kq_n < (int)sizeof keyq) keyq[kq_n++] = (u8)k;
    return 0;
}
static void hist_add(const char *c)
{
    if (!c[0]) return;
    if (nhist && seq(hist[nhist - 1], c)) { hpos = nhist; return; }
    if (nhist == HIST) { for (int i = 1; i < HIST; i++) scopy(hist[i - 1], hist[i], sizeof hist[0]); nhist--; }
    scopy(hist[nhist++], c, sizeof hist[0]);
    hpos = nhist;
}
static int key_cmd(const struct key_event *e)
{
    if (e->code == K_ENTER || e->code == K_KPENTER) {
        char c[64]; scopy(c, cmd, sizeof c);
        hist_add(c); cmd[0] = 0; cmd_n = 0;
        ide_command(c);
        return 1;
    }
    if (e->code == K_BACKSPACE) { if (cmd_n > 0) cmd[--cmd_n] = 0; return 1; }
    if (e->code == K_UP) { if (hpos > 0) { hpos--; scopy(cmd, hist[hpos], sizeof cmd); cmd_n = slen(cmd); } return 1; }
    if (e->code == K_DOWN) { if (hpos < nhist) hpos++; if (hpos < nhist) scopy(cmd, hist[hpos], sizeof cmd); else cmd[0] = 0; cmd_n = slen(cmd); return 1; }
    if (e->code == K_TAB) { mode = IDE_EDIT; blink_ref = now_ms; return 1; }
    if (e->ch >= 32 && e->ch < 127 && !(e->mods & KMOD_CTRL) && cmd_n < (int)sizeof cmd - 2) { cmd[cmd_n++] = e->ch; cmd[cmd_n] = 0; return 1; }
    return 0;
}
static void move_to(int pos) { caret = pos < 0 ? 0 : pos > len ? len : pos; blink_ref = now_ms; }
static int key_edit(const struct key_event *e)
{
    int l = line_of(caret), col = caret - ls[l];
    int ctrl = (e->mods & KMOD_CTRL) != 0;
    if (e->code != K_UP && e->code != K_DOWN && e->code != K_PGUP && e->code != K_PGDN) want_col = -1;
    if (ctrl && e->code == 0x1F) { ide_command("save"); return 1; }                 /* Ctrl+S */
    switch (e->code) {
    case K_LEFT: move_to(caret - 1); return 1;
    case K_RIGHT: move_to(caret + 1); return 1;
    case K_HOME: move_to(ctrl ? 0 : ls[l]); return 1;
    case K_END: move_to(ctrl ? len : ls[l] + line_len(l)); return 1;
    case K_UP: case K_DOWN: case K_PGUP: case K_PGDN: {
        int step = (e->code == K_UP || e->code == K_DOWN) ? 1 : (g_erows > 1 ? g_erows - 1 : 1);
        int nlx = (e->code == K_UP || e->code == K_PGUP) ? l - step : l + step;
        if (want_col < 0) want_col = col;
        if (nlx < 0) nlx = 0; if (nlx >= nl) nlx = nl - 1;
        int c = want_col < line_len(nlx) ? want_col : line_len(nlx);
        move_to(ls[nlx] + c);
        return 1; }
    case K_BACKSPACE: if (caret > 0) { caret--; delete_at(caret); } return 1;
    case K_DEL: delete_at(caret); return 1;
    case K_ENTER: case K_KPENTER: {
        int ind = 0;
        while (ind < col && buf[ls[l] + ind] == ' ') ind++;
        if (insert_c('\n')) for (int i = 0; i < ind; i++) if (!insert_c(' ')) break;
        return 1; }
    case K_TAB: insert_c(' '); insert_c(' '); return 1;
    }
    if (e->ch >= 32 && e->ch < 127 && !ctrl && !(e->mods & KMOD_ALT)) { insert_c(e->ch); return 1; }
    return 0;
}
int ide_key(const struct key_event *e)
{
    if (!e->pressed || !ensure_mem()) return 0;
    if (running) { int r = key_running(e); return r | out_dirty; }
    msg[0] = 0; msg_err = 0;
    if (e->code == K_F5) return start_run();
    if (e->code == K_ESC) { mode = mode == IDE_CMD ? IDE_EDIT : IDE_CMD; blink_ref = now_ms; return 1; }
    int r = mode == IDE_CMD ? key_cmd(e) : key_edit(e);
    if (r) keep_caret();
    return r;
}
int ide_click(int rx, int ry)
{
    if (!ensure_mem() || running) return 0;
    struct lay L; layout(g_w, g_h, show_out, &L);
    if (ry >= L.ey && ry < L.ey + L.eh) {
        mode = IDE_EDIT;
        int l = top + (ry - L.ey - 1) / L.lh;
        if (l < 0) l = 0; if (l >= nl) l = nl - 1;
        int c = left + (rx - L.gut - 2) / L.cw;
        if (c < 0) c = 0; if (c > line_len(l)) c = line_len(l);
        move_to(ls[l] + c); want_col = -1;
        return 1;
    }
    if (ry >= g_h - L.cbh) { mode = IDE_CMD; return 1; }
    return 0;
}
void ide_open_text(const char *t, int n, const char *file)
{
    if (!ensure_mem()) return;
    set_text_(t, n); dirty = 0; show_out = 0; mode = IDE_CMD;
    scopy(path, file, sizeof path);
    set_msg2("Opened ", base_of(file), 0);
}
int ide_blink_changed(unsigned now)
{
    now_ms = now;
    int vis = ((now - blink_ref) / 500u & 1u) == 0;
    if (vis != last_vis) { last_vis = vis; return 1; }
    return 0;
}

/* ---------- drawing ---------- */
static void draw_text(int x, int y, const char *s, int n, int color, int fs, int maxw)
{
    char b[100];
    if (n > (int)sizeof b - 1) n = (int)sizeof b - 1;
    for (int i = 0; i < n; i++) b[i] = s[i];
    b[n] = 0;
    font_draw_mono(x, y, b, (u8)color, fs, maxw);
}
void ide_draw(int x, int y, int w, int h, int focused)
{
    if (!ensure_mem()) {
        font_draw_mono(x + 6, y + 6, "Not enough memory for Pcodixed", C_WINE, 1, w - 12);
        return;
    }
    g_w = w; g_h = h;
    struct lay L; layout(w, h, show_out, &L); LL = L;
    g_ecols = L.ecols; g_erows = L.erows;
    int fs = L.fs, cw = L.cw, lh = L.lh;
    int vis = ((now_ms - blink_ref) / 500u & 1u) == 0;
    if (!running) keep_caret();
    int cl = line_of(caret), ccol = caret - ls[cl];

    /* header */
    gfx_ui_bar(x, y, w, L.hh);
    {
        char name[40]; scopy(name, "Pcodixed  ", sizeof name);
        scopy(name + 10, path[0] ? base_of(path) : "untitled", (int)sizeof name - 10);
        if (dirty) { int k = slen(name); if (k < (int)sizeof name - 3) { name[k] = ' '; name[k + 1] = '*'; name[k + 2] = 0; } }
        font_draw_mono(x + 4, y + 2, name, C_BLACK, 1, w - 70);
        const char *st = running ? (bas_state() == BS_INPUT ? "INPUT" : "RUN") : mode == IDE_EDIT ? "CODE" : "CMD";
        font_draw_mono(x + w - 4 - slen(st) * FONT_W, y + 2, st, running ? C_WINE : C_SHADOW, 1, 0);
    }
    /* code */
    gfx_rect(x, y + L.ey, w, L.eh, C_LIGHT);
    gfx_rect(x, y + L.ey, L.gut - 2, L.eh, C_FACE);
    gfx_vline(x + L.gut - 2, y + L.ey, L.eh, C_SHADOW);
    if (len == 0) font_draw_mono(x + L.gut + 2, y + L.ey + 1, "' write your program here", C_SHADOW, fs, w - L.gut - 4);
    for (int r = 0; r < L.erows; r++) {
        int l = top + r;
        if (l >= nl) break;
        int ty = y + L.ey + 1 + r * lh;
        int bad = err_line == l + 1;
        if (bad) gfx_rect(x + L.gut - 1, ty - 1, w - L.gut + 1, lh, C_WINE);
        char nb[8]; utoa_(nb, l + 1);
        font_draw_mono(x + L.gut - 5 - slen(nb) * cw, ty, nb, bad ? C_WINE : C_SHADOW, fs, 0);
        int n = line_len(l);
        if (left < n) { int cnt = n - left; if (cnt > L.ecols) cnt = L.ecols; draw_text(x + L.gut + 2, ty, buf + ls[l] + left, cnt, bad ? C_LIGHT : C_BLACK, fs, 0); }
    }
    if (focused && vis && mode == IDE_EDIT && !running && cl >= top && cl < top + L.erows && ccol >= left && ccol < left + L.ecols) {
        int cx = x + L.gut + 2 + (ccol - left) * cw, cy = y + L.ey + 1 + (cl - top) * lh;
        gfx_rect(cx, cy, cw, lh - 1, C_BLACK);
        if (caret < len && buf[caret] != '\n') { char s[2] = { buf[caret], 0 }; font_draw_mono(cx, cy, s, C_LIGHT, fs, 0); }
    }
    /* output */
    if (show_out) {
        gfx_hline(x, y + L.ey + L.eh, w, C_SHADOW);
        gfx_hline(x, y + L.ey + L.eh + 1, w, C_BLACK);
        gfx_rect(x, y + L.oy, w, L.oh, C_LIGHT);
        int first = ocur_r >= L.orows ? ocur_r - L.orows + 1 : 0;
        int cols = oc < L.ocols ? oc : L.ocols;
        for (int r = 0; r < L.orows && first + r < orr; r++) {
            int ty = y + L.oy + 2 + r * lh;
            draw_text(x + 3, ty, (const char *)scr + (first + r) * oc, cols, C_BLACK, fs, 0);
            const u8 *at = scr + OCOLS_MAX * OROWS_MAX + (first + r) * oc;
            for (int c = 0; c < cols; c++) if (at[c] && scr[(first + r) * oc + c] != ' ') { char s[2] = { (char)scr[(first + r) * oc + c], 0 }; font_draw_mono(x + 3 + c * cw, ty, s, C_WINE, fs, 0); }
        }
        if (focused && vis && running && bas_state() == BS_INPUT && ocur_r >= first && ocur_r < first + L.orows && ocur_c < cols)
            gfx_rect(x + 3 + ocur_c * cw, y + L.oy + 2 + (ocur_r - first) * lh, cw, lh - 1, C_BLACK);
    }
    /* command line */
    int by = y + h - L.cbh;
    gfx_ui_bar(x, by, w, L.cbh);
    font_draw_mono(x + 4, by + 3, mode == IDE_CMD && !running ? ">" : " ", C_WINE, fs, 0);
    int tx = x + 4 + cw + 3;
    if (mode == IDE_CMD && !running && cmd_n) {
        font_draw_mono(tx, by + 3, cmd, C_BLACK, fs, w - cw - 12);
        if (focused && vis) gfx_rect(tx + cmd_n * cw, by + 3, cw, lh - 2, C_BLACK);
    } else if (msg[0]) font_draw_mono(tx, by + 3, msg, msg_err ? C_WINE : C_BLACK, fs, w - cw - 12);
    else if (running) font_draw_mono(tx, by + 3, bas_state() == BS_INPUT ? "type your answer, Enter" : "Esc stops the program", C_SHADOW, fs, w - cw - 12);
    else if (mode == IDE_EDIT) {
        char pos[24]; scopy(pos, "line ", sizeof pos); utoa_(pos + 5, cl + 1); int k = slen(pos); pos[k++] = ':'; utoa_(pos + k, ccol + 1);
        font_draw_mono(tx, by + 3, pos, C_SHADOW, fs, 0);
        font_draw_mono(x + w - 4 - 14 * FONT_W, by + 3, "Esc: commands", C_SHADOW, 1, 0);
    } else {
        font_draw_mono(tx, by + 3, "new open save run exit help", C_SHADOW, fs, w - cw - 12);
        if (focused && vis) gfx_rect(tx, by + 3, cw, lh - 2, C_BLACK);
    }
}

/* ---------- for tests ---------- */
int ide_mode(void) { return mode; }
const char *ide_text(void) { return buf ? buf : ""; }
int ide_text_len(void) { return len; }
int ide_dirty(void) { return dirty; }
const char *ide_path(void) { return path; }
const char *ide_message(void) { return msg; }
int ide_error_line(void) { return err_line; }
int ide_out_cols(void) { return oc; }
int ide_out_rows(void) { return orr; }
int ide_output_shown(void) { return show_out; }
void ide_out_row(int r, char *dst, int max)
{
    int n = 0;
    if (scr && r >= 0 && r < orr) for (; n < oc && n < max - 1; n++) dst[n] = (char)scr[r * oc + n];
    while (n > 0 && dst[n - 1] == ' ') n--;
    dst[n] = 0;
}
