#include "recovery.h"
#include "textgrid.h"
#include "sysinfo.h"
#include "timer.h"

#define BG     TC_BLUE
#define TITLE_FG TC_BLACK
#define TITLE_BG TC_LGREY

/* ---------- common pieces ---------- */

static int slen(const char *s) { int n = 0; while (s[n]) n++; return n; }
static void scopy(char *d, const char *s, int cap) { int i = 0; for (; s && s[i] && i < cap - 1; i++) d[i] = s[i]; d[i] = 0; }

static void frame_screen(const char *left, const char *hint)
{
    int c = tg_cols(), r = tg_rows();
    tg_clear(BG);
    tg_fill(0, 0, c, 1, ' ', TITLE_FG, TITLE_BG);
    tg_str(2, 0, left, TITLE_FG, TITLE_BG);
    { char v[24]; scopy(v, "Darcy! ", sizeof v); int n = slen(v); scopy(v + n, DARCY_VERSION, (int)sizeof v - n); tg_str(c - slen(v) - 2, 0, v, TITLE_FG, TITLE_BG); }
    tg_fill(0, r - 1, c, 1, ' ', TITLE_FG, TITLE_BG);
    tg_center(r - 1, 0, c, hint, TITLE_FG, TITLE_BG);
}

static void number(char *out, int v)                              /* a small non-negative number as text */
{
    char t[12]; int n = 0;
    if (v <= 0) { out[0] = '0'; out[1] = 0; return; }
    while (v > 0 && n < 11) { t[n++] = (char)('0' + v % 10); v /= 10; }
    for (int i = 0; i < n; i++) out[i] = t[n - 1 - i];
    out[n] = 0;
}

static void menu_item(int col, int row, int w, const char *text, int selected)
{
    tg_fill(col, row, w, 1, ' ', selected ? TC_WHITE : TC_LCYAN, selected ? TC_RED : BG);
    tg_str(col + 2, row, text, selected ? TC_WHITE : TC_LCYAN, selected ? TC_RED : BG);
}

static void help_box(const char *help)                              /* "Item Help" at the bottom, two lines (split at '|') */
{
    int c = tg_cols(), r = tg_rows(), w = c - 8 > 72 ? 72 : c - 8, col = (c - w) / 2, row = r - 6;
    tg_box(col, row, w, 5, TC_WHITE, BG, 0);
    tg_str(col + 2, row, " Item Help ", TC_LCYAN, BG);
    int line = 0, x = col + 3;
    for (const char *p = help; *p && line < 2; p++) {
        if (*p == '|') { line++; x = col + 3; continue; }
        if (x < col + w - 3) tg_put(x++, row + 1 + line, (u8)*p, TC_YELLOW, BG);
    }
}

void bios_message(const char *title, const char *line1, const char *line2, const char *hint)
{
    tg_init();
    int c = tg_cols(), r = tg_rows();
    frame_screen(title, hint);
    int w = 60; if (w > c - 4) w = c - 4;
    int col = (c - w) / 2, row = r / 2 - 3;
    tg_box(col, row, w, 6, TC_WHITE, TC_RED, 1);
    tg_center(row + 2, col, w, line1, TC_WHITE, TC_RED);
    if (line2) tg_center(row + 3, col, w, line2, TC_YELLOW, TC_RED);
    tg_shadow(col, row, w, 6);
}

/* ---------- the boot manager ---------- */

static const char *const bm_items[4] = { "Load into Darcy!", "Go into recovery", "Shut Down", "Reboot" };
static const char *const bm_help[4] = {
    "Starts the system.|Without a key press this happens by itself when the timer ends.",
    "Tools for a system that does not start or a forgotten password:|information, boot log, disk check, safe screen, factory reset.",
    "Turns the computer off.",
    "Restarts the computer." };
static int bm_sel, bm_counting, bm_seconds, bm_left, bm_dirty;
static u32 bm_t0;
static char bm_info1[80], bm_info2[80], bm_warn[80];

void bootmenu_start(u32 now, int seconds, const char *info1, const char *info2, const char *warning)
{
    bm_sel = 0; bm_seconds = seconds < 0 ? 0 : seconds; bm_counting = bm_seconds > 0; bm_left = bm_seconds; bm_t0 = now; bm_dirty = 1;
    scopy(bm_info1, info1, sizeof bm_info1); scopy(bm_info2, info2, sizeof bm_info2); scopy(bm_warn, warning, sizeof bm_warn);
}

int bootmenu_selected(void) { return bm_sel; }
int bootmenu_counting(void) { return bm_counting; }
int bootmenu_seconds_left(void) { return bm_left; }
int bootmenu_dirty(void) { int d = bm_dirty; bm_dirty = 0; return d; }

int bootmenu_tick(u32 now)
{
    if (!bm_counting) return BM_NONE;
    u32 el = now - bm_t0;
    int left = bm_seconds - (int)(el / TIMER_HZ);
    if (left <= 0) { bm_counting = 0; bm_left = 0; bm_dirty = 1; return BM_BOOT; }
    if (left != bm_left) { bm_left = left; bm_dirty = 1; }
    return BM_NONE;
}

int bootmenu_key(const struct key_event *ev, u32 now)
{
    (void)now;
    if (!ev->pressed) return BM_NONE;
    if (bm_counting) { bm_counting = 0; bm_dirty = 1; }              /* any key stops the countdown (the key itself still works) */
    switch (ev->code) {
    case K_UP:   if (bm_sel > 0) bm_sel--; bm_dirty = 1; break;
    case K_DOWN: if (bm_sel < 3) bm_sel++; bm_dirty = 1; break;
    case K_HOME: bm_sel = 0; bm_dirty = 1; break;
    case K_END:  bm_sel = 3; bm_dirty = 1; break;
    case K_ENTER: case K_KPENTER: return bm_sel;
    default: bm_dirty = 1; break;
    }
    return BM_NONE;
}

void bootmenu_draw(void)
{
    tg_init();
    int c = tg_cols(), r = tg_rows();
    frame_screen("Darcy! Boot Manager", "\x18\x19: Select Item    Enter: Run    Any key: stop the timer");
    int top = r / 2 - 7; if (top < 2) top = 2;
    tg_center(top, 0, c, "BOOT MANAGER", TC_WHITE, BG);
    if (bm_info1[0]) tg_center(top + 1, 0, c, bm_info1, TC_LCYAN, BG);
    if (bm_info2[0]) tg_center(top + 2, 0, c, bm_info2, TC_LCYAN, BG);
    int w = 36, col = (c - w) / 2, row = top + 4;
    tg_box(col, row, w, 8, TC_WHITE, BG, 1);
    tg_str(col + 2, row, " Choose what to start ", TC_WHITE, BG);
    for (int i = 0; i < 4; i++) menu_item(col + 1, row + 2 + i * 1 + (i >= 2 ? 1 : 0), w - 2, bm_items[i], i == bm_sel);
    tg_shadow(col, row, w, 8);
    if (bm_warn[0]) tg_center(row + 10, 0, c, bm_warn, TC_LRED, BG);
    if (bm_counting) {
        char t[64] = "Starting Darcy! in "; int n = slen(t); number(t + n, bm_left); n = slen(t);
        scopy(t + n, bm_left == 1 ? " second..." : " seconds...", (int)sizeof t - n);
        tg_center(row + 11, 0, c, t, TC_YELLOW, BG);
    }
    help_box(bm_help[bm_sel]);
}

/* ---------- the recovery mode ---------- */

static const struct rec_env *env;
static int st, sel, page, page_n, page_top, opt_sel, rec_dirty, msg_reboot, ntyped;
static char lines[REC_MAXLINES][REC_LW + 1];
static char typed[8], status[72], msg1[72], msg2[72];

#define NMAIN 7
static const char *const main_items[NMAIN] = { "System Information", "Boot Log", "Disk and File System", "Boot Options", "Safe Video Mode (640x480)", "Factory Reset...", "Exit Recovery" };
static const char *const main_help[NMAIN] = {
    "The processor, memory, screen and the devices the system found.",
    "The lines the system wrote while it was starting: the first place to look|when something does not work.",
    "The disk the system starts from and the state of its file system.",
    "The boot manager, its timer and the boot log screen.",
    "Makes the next start use 640x480 (the size every video card has).|Use it when the screen stays black after a new size was chosen.",
    "Erases every file and every setting. The next start asks the first|questions again. This cannot be undone.",
    "Back to the boot manager." };
static const char *const rec_pages[3] = { "System Information", "Boot Log", "Disk and File System" };
static const int timeouts[4] = { 3, 5, 10, 0 };

void recovery_start(const struct rec_env *e)
{
    env = e; st = RS_MAIN; sel = 0; page = 0; page_n = 0; page_top = 0; opt_sel = 0; rec_dirty = 1; msg_reboot = 0; ntyped = 0; typed[0] = 0; status[0] = 0;
}
int recovery_dirty(void) { int d = rec_dirty; rec_dirty = 0; return d; }
int recovery_state(void) { return st; }

static void open_page(int p)
{
    page = p; page_top = 0;
    page_n = env && env->page_lines ? env->page_lines(p, lines, REC_MAXLINES) : 0;
    if (page_n < 0) page_n = 0;
    if (page_n > REC_MAXLINES) page_n = REC_MAXLINES;
    st = RS_PAGE;
}

static void show_message(const char *a, const char *b, int reboot)
{
    scopy(msg1, a, sizeof msg1); scopy(msg2, b, sizeof msg2); msg_reboot = reboot; st = RS_MSG;
}

static int page_rows(void) { int r = tg_rows() - 7; return r < 4 ? 4 : r; }

static int opt_next(int opt, int dir)                               /* the value after a change (dir +1 / -1) */
{
    int cur = env && env->opt_get ? env->opt_get(opt) : 0;
    if (opt == RO_TIMEOUT) {
        int i = 0; for (int k = 0; k < 4; k++) if (timeouts[k] == cur) i = k;
        i = (i + dir + 4) % 4;
        return timeouts[i];
    }
    return !cur;
}

int recovery_key(const struct key_event *ev)
{
    if (!ev->pressed) return REC_NONE;
    rec_dirty = 1;
    int c = ev->code;
    int enter = c == K_ENTER || c == K_KPENTER;
    switch (st) {
    case RS_MAIN:
        if (c == K_UP && sel > 0) sel--;
        else if (c == K_DOWN && sel < NMAIN - 1) sel++;
        else if (c == K_HOME) sel = 0;
        else if (c == K_END) sel = NMAIN - 1;
        else if (c == K_ESC) return REC_EXIT;
        else if (enter) {
            status[0] = 0;
            if (sel <= 2) open_page(sel == 0 ? RP_INFO : sel == 1 ? RP_LOG : RP_DISK);
            else if (sel == 3) { st = RS_OPTIONS; opt_sel = 0; }
            else if (sel == 4) { st = RS_VIDEO; }
            else if (sel == 5) { st = RS_RESET; ntyped = 0; typed[0] = 0; }
            else return REC_EXIT;
        }
        break;
    case RS_PAGE: {
        int rows = page_rows(), maxtop = page_n > rows ? page_n - rows : 0;
        if (c == K_ESC || c == K_BACKSPACE) st = RS_MAIN;
        else if (c == K_UP && page_top > 0) page_top--;
        else if (c == K_DOWN && page_top < maxtop) page_top++;
        else if (c == K_PGUP) page_top = page_top > rows ? page_top - rows : 0;
        else if (c == K_PGDN) page_top = page_top + rows < maxtop ? page_top + rows : maxtop;
        else if (c == K_HOME) page_top = 0;
        else if (c == K_END) page_top = maxtop;
        break; }
    case RS_OPTIONS:
        if (c == K_ESC) st = RS_MAIN;
        else if (c == K_UP && opt_sel > 0) opt_sel--;
        else if (c == K_DOWN && opt_sel < RO_COUNT - 1) opt_sel++;
        else if (enter || c == K_RIGHT || c == K_LEFT || ev->ch == ' ') {
            int v = opt_next(opt_sel, c == K_LEFT ? -1 : 1);
            int r = env && env->opt_set ? env->opt_set(opt_sel, v) : -1;
            scopy(status, r < 0 ? "Not saved: there is no disk to keep the setting on." : "", sizeof status);
        }
        break;
    case RS_VIDEO:
        if (c == K_ESC) st = RS_MAIN;
        else if (enter) {
            if (!env || !env->video_safe_available || !env->video_safe_available()) show_message("This machine cannot change the screen size from here.", "Nothing was changed.", 0);
            else if (env->video_safe && env->video_safe()) show_message("Done: the next start uses 640x480.", "Press any key to restart.", 1);
            else show_message("The setting could not be saved.", "Nothing was changed.", 0);
        }
        break;
    case RS_RESET:
        if (c == K_ESC) { st = RS_MAIN; ntyped = 0; typed[0] = 0; status[0] = 0; }
        else if (c == K_BACKSPACE) { if (ntyped > 0) typed[--ntyped] = 0; }
        else if (enter) {
            if (!env || !env->disk_present || !env->disk_present()) show_message("There is no disk: nothing to erase.", "The RAM disk is empty after every start anyway.", 0);
            else if (ntyped == 3 && typed[0] == 'Y' && typed[1] == 'E' && typed[2] == 'S') {
                int r = env->factory_reset ? env->factory_reset() : -1;
                if (r == 0) show_message("Everything was erased.", "Press any key to restart: the first questions come next.", 1);
                else show_message("The disk could not be erased completely.", "Restart and try again, or reinstall.", 0);
            } else scopy(status, "Type YES (capital letters) and press Enter, or Esc to cancel.", sizeof status);
        } else if (ev->ch >= 32 && ev->ch < 127 && ntyped < 6) { typed[ntyped++] = ev->ch; typed[ntyped] = 0; }
        break;
    case RS_MSG:
        st = RS_MAIN;
        if (msg_reboot) return REC_REBOOT;
        break;
    }
    return REC_NONE;
}

static void draw_page(void)
{
    int c = tg_cols(), r = tg_rows();
    frame_screen(rec_pages[page], "\x18\x19: Scroll    PgUp/PgDn: Page    Esc: Back");
    int w = c - 4, col = 2, rows = page_rows(), h = rows + 2;
    tg_box(col, 2, w, h, TC_WHITE, BG, 1);
    { char t[40] = " "; int n = 1; scopy(t + n, rec_pages[page], (int)sizeof t - n); n = slen(t); t[n++] = ' '; t[n] = 0; tg_str(col + 2, 2, t, TC_WHITE, BG); }
    for (int i = 0; i < rows; i++) {
        int li = page_top + i; if (li >= page_n) break;
        const char *s = lines[li]; int x = col + 2, fg = TC_LGREY, k = 0;
        if (s[0] == '[' && s[3] == ']') {                           /* a boot log line: the tag has its colour */
            int tagc = (s[1] == 'O') ? TC_LGREEN : (s[1] == 'W') ? TC_YELLOW : (s[1] == '!') ? TC_LRED : TC_DGREY;
            for (; k < 4; k++) tg_put(x + k, 3 + i, (u8)s[k], k == 0 || k == 3 ? TC_LGREY : tagc, BG);
            fg = TC_LGREY;
        }
        for (; s[k] && x + k < col + w - 3; k++) tg_put(x + k, 3 + i, (u8)s[k], fg, BG);
    }
    if (page_n > rows) {                                           /* the scroll bar */
        int bx = col + w - 2, top = 3, hh = rows, maxtop = page_n - rows;
        for (int i = 0; i < hh; i++) tg_put(bx, top + i, TG_SHADE, TC_LGREY, BG);
        int thumb = top + (maxtop ? (page_top * (hh - 1)) / maxtop : 0);
        tg_put(bx, thumb, TG_BLOCK, TC_WHITE, BG);
        tg_put(bx, top - 1 + 0, TG_UP, TC_YELLOW, BG);
    }
    (void)r;
}

static void draw_options(void)
{
    int c = tg_cols();
    frame_screen("Boot Options", "\x18\x19: Select Item    Enter or \x1A\x1B: Change    Esc: Back");
    int w = 56, col = (c - w) / 2, row = 5;
    tg_box(col, row, w, 8, TC_WHITE, BG, 1);
    tg_str(col + 2, row, " Boot Options ", TC_WHITE, BG);
    static const char *const names[RO_COUNT] = { "Boot manager at every start", "Boot manager timer", "Boot log screen" };
    for (int i = 0; i < RO_COUNT; i++) {
        int v = env && env->opt_get ? env->opt_get(i) : 0;
        char val[24];
        if (i == RO_TIMEOUT) { if (v <= 0) scopy(val, "wait for a key", sizeof val); else { number(val, v); int n = slen(val); scopy(val + n, " seconds", (int)sizeof val - n); } }
        else scopy(val, v ? "On" : "Off", sizeof val);
        int sl = i == opt_sel, y = row + 2 + i * 1;
        tg_fill(col + 1, y, w - 2, 1, ' ', sl ? TC_WHITE : TC_LCYAN, sl ? TC_RED : BG);
        tg_str(col + 2, y, names[i], sl ? TC_WHITE : TC_LCYAN, sl ? TC_RED : BG);
        tg_str(col + w - 3 - slen(val), y, val, sl ? TC_WHITE : TC_YELLOW, sl ? TC_RED : BG);
    }
    tg_shadow(col, row, w, 8);
    if (status[0]) tg_center(row + 10, 0, c, status, TC_LRED, BG);
    tg_center(row + 12, 0, c, "If the boot manager is Off, hold F8 while the system starts to open it.", TC_LGREY, BG);
    help_box(opt_sel == RO_MENU ? "Shows the boot manager (the screen with Load / Recovery / Shut Down /|Reboot) before the system starts. Off: the system starts at once." :
             opt_sel == RO_TIMEOUT ? "How long the boot manager waits before it starts the system by itself.|\"wait for a key\" never starts anything on its own." :
             "Shows the lines of the start (OK, warnings) while the system loads.");
}

void recovery_draw(void)
{
    tg_init();
    int c = tg_cols(), r = tg_rows();
    if (st == RS_PAGE) { draw_page(); return; }
    if (st == RS_OPTIONS) { draw_options(); return; }
    if (st == RS_VIDEO) {
        bios_message("Safe Video Mode", "The next start will use 640x480.", "(the size every video card has)", "Enter: Set it and restart    Esc: Cancel");
        return;
    }
    if (st == RS_RESET) {
        bios_message("Factory Reset", "ALL FILES AND SETTINGS WILL BE ERASED.", "Type YES and press Enter:", "Enter: Erase    Esc: Cancel");
        int w = 60; if (w > c - 4) w = c - 4;
        int col = (c - w) / 2, row = r / 2 - 3;
        tg_fill(col + w / 2 - 4, row + 4, 8, 1, ' ', TC_BLACK, TC_LGREY);
        tg_str(col + w / 2 - 4, row + 4, typed, TC_BLACK, TC_LGREY);
        if (status[0]) tg_center(row + 8, 0, c, status, TC_LRED, BG);
        return;
    }
    if (st == RS_MSG) { bios_message("Recovery", msg1, msg2, msg_reboot ? "Press any key to restart" : "Press any key"); return; }
    frame_screen("Darcy! Recovery Utility", "\x18\x19: Select Item    Enter: Select    Esc: Exit");
    int top = 3;
    tg_center(top, 0, c, "RECOVERY UTILITY", TC_WHITE, BG);
    tg_center(top + 1, 0, c, "Choose a tool. Nothing changes until you confirm.", TC_LCYAN, BG);
    int w = 46, col = (c - w) / 2, row = top + 3;
    tg_box(col, row, w, NMAIN + 4, TC_WHITE, BG, 1);
    tg_str(col + 2, row, " Recovery Menu ", TC_WHITE, BG);
    for (int i = 0; i < NMAIN; i++) {
        int y = row + 2 + i + (i == NMAIN - 1 ? 1 : 0);
        if (i == NMAIN - 1) tg_hsep(col, y - 1, w, TC_WHITE, BG, 1);
        menu_item(col + 1, y, w - 2, main_items[i], i == sel);
    }
    tg_shadow(col, row, w, NMAIN + 4);
    help_box(main_help[sel]);
}
