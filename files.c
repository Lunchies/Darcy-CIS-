#include "files.h"
#include "fs.h"
#include "gfx.h"
#include "font.h"
#include "settings.h"
#include "heap.h"

#define MAXE 128
#define OPEN_MAX 8193                                   /* one more than the Notes tile holds: tells a cut file */
#define DOUBLE_MS 600

static char path[48] = "/";
static struct fat_info ent[MAXE];
static int nent, sel = -1, top;                          /* top = the first visible row of the grid */
static const char *status;                               /* "No disk" and file system errors: the grid is not shown */
static char msg[64];                                     /* the bottom line: what the last action did */
static int clip_valid; static char clip_path[64], clip_name[13];
static int last_idx = -1; static u32 last_ms;
static int last_w, last_h;                               /* the size of the last drawing: the keys need the columns */
static void (*open_cb)(const char *, int, const char *, int);
static void (*image_cb)(const char *);
void files_set_image_cb(void (*cb)(const char *path)) { image_cb = cb; }
void files_set_open_cb(void (*cb)(const char *text, int len, const char *path, int truncated)) { open_cb = cb; }
const char *files_path(void) { return path; }
const char *files_message(void) { return msg; }
int  files_count(void) { return nent; }
const struct fat_info *files_entry(int i) { return (i >= 0 && i < nent) ? &ent[i] : 0; }
int  files_selected(void) { return sel; }
int  files_can_paste(void) { return clip_valid; }

static char upc(char c) { return (c >= 'a' && c <= 'z') ? (char)(c - 32) : c; }
static int streq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static int slen(const char *s) { int n = 0; while (s[n]) n++; return n; }
static void scopy(char *d, const char *s, int cap) { int i = 0; for (; s[i] && i < cap - 1; i++) d[i] = s[i]; d[i] = 0; }
static void say(const char *s) { scopy(msg, s, sizeof msg); }
static void say2(const char *a, const char *b)                    /* "a" + "b" */
{
    int n = 0; for (; a[n] && n < (int)sizeof msg - 1; n++) msg[n] = a[n];
    for (int i = 0; b[i] && n < (int)sizeof msg - 1; i++) msg[n++] = b[i];
    msg[n] = 0;
}

static int join(char *out, int cap, const char *dir, const char *name)          /* dir + "/" + name; 0 if it does not fit */
{
    int n = slen(dir), m = slen(name);
    if (n + m + 2 > cap) return 0;
    for (int k = 0; k < n; k++) out[k] = dir[k];
    if (n > 1) out[n++] = '/';
    for (int k = 0; k <= m; k++) out[n + k] = name[k];
    return 1;
}

/* ---------- the list ---------- */

static int rank(const struct fat_info *e) { return streq(e->name, "..") ? 0 : (e->attr & FAT_ATTR_DIR) ? 1 : 2; }
static int before(const struct fat_info *a, const struct fat_info *b)       /* a sorts before b: "..", folders, files; by name */
{
    int ra = rank(a), rb = rank(b);
    if (ra != rb) return ra < rb;
    const char *x = a->name, *y = b->name;
    while (*x && upc(*x) == upc(*y)) { x++; y++; }
    return upc(*x) < upc(*y);
}

void files_refresh(void)
{
    char keep[13]; keep[0] = 0;
    if (sel >= 0 && sel < nent) scopy(keep, ent[sel].name, sizeof keep);
    struct fat_vol *v = fs_vol();
    nent = 0; status = 0; sel = -1; last_idx = -1;
    if (!v) { status = "No disk"; return; }
    {   struct fat_info pi;                                          /* the open folder was deleted (file delete in dcysh): go up to one that is there */
        while (slen(path) > 1 && fat_stat(v, path, &pi) < 0) {
            int n = slen(path);
            while (n > 1 && path[n - 1] != '/') n--;
            if (n > 1) n--;
            path[n] = 0; top = 0; keep[0] = 0;
        }
    }
    for (u32 i = 0; nent < MAXE; i++) {
        int r = fat_readdir(v, path, i, &ent[nent]);
        if (r < 0) { status = fat_strerror(r); return; }
        if (r == 0) break;
        if (streq(ent[nent].name, ".")) continue;
        nent++;
    }
    for (int i = 1; i < nent; i++) {                                 /* insertion sort: at most 128 items */
        struct fat_info t = ent[i]; int j = i - 1;
        while (j >= 0 && before(&t, &ent[j])) { ent[j + 1] = ent[j]; j--; }
        ent[j + 1] = t;
    }
    if (keep[0]) for (int i = 0; i < nent; i++) if (streq(ent[i].name, keep)) sel = i;
}

/* ---------- what an item is ---------- */

enum { IK_FOLDER, IK_TEXT, IK_PICTURE, IK_FILE, IK_UP };
static const char *ext_of(const char *name) { int m = slen(name); for (int i = m - 1; i > 0; i--) if (name[i] == '.') return name + i + 1; return ""; }
static int ext_is(const char *e, const char *a, const char *b)          /* the extension equals a or b (capitals, any case in e) */
{
    for (int k = 0; k < 2; k++) { const char *t = k ? b : a; if (!t) continue; int i = 0; while (t[i] && upc(e[i]) == t[i]) i++; if (!t[i] && !e[i]) return 1; }
    return 0;
}
static int kind_of(const struct fat_info *e)
{
    if (streq(e->name, "..")) return IK_UP;
    if (e->attr & FAT_ATTR_DIR) return IK_FOLDER;
    const char *x = ext_of(e->name);
    if (ext_is(x, "PNG", "JPG")) return IK_PICTURE;
    if (ext_is(x, "TXT", "CFG") || ext_is(x, "MD", "LOG") || ext_is(x, "INI", "HTM")) return IK_TEXT;
    return IK_FILE;
}

/* the line under the name: "TXT file", "Folder" */
static void format_of(const struct fat_info *e, char *out)
{
    if (streq(e->name, "..")) { scopy(out, "Up", 24); return; }
    if (e->attr & FAT_ATTR_DIR) { scopy(out, "Folder", 24); return; }
    const char *x = ext_of(e->name); int n = 0;
    for (; x[n] && n < 3; n++) out[n] = upc(x[n]);
    if (n == 0) { scopy(out, "File", 24); return; }
    scopy(out + n, " file", 24 - n);
}

/* the name without its extension (a folder keeps its whole name) */
static void title_of(const struct fat_info *e, char *out)
{
    int m = slen(e->name), cut = m;
    if (!(e->attr & FAT_ATTR_DIR)) for (int i = m - 1; i > 0; i--) if (e->name[i] == '.') { cut = i; break; }
    for (int i = 0; i < cut; i++) out[i] = e->name[i];
    out[cut] = 0;
}

/* ---------- the layout ---------- */

struct lay { int u, iw, cw, ch, cols, rows, gx, gy, sbw, total_rows; };
static void layout(int w, int h, struct lay *L)
{
    int fs = settings_font_scale();
    L->u = FONT_H * fs + 2; L->iw = 4 * L->u; L->cw = 8 * L->u; L->ch = 7 * L->u;
    int area = h - 2 * L->u; if (area < L->ch) area = L->ch;
    L->rows = area / L->ch; if (L->rows < 1) L->rows = 1;
    L->sbw = 0;
    L->cols = w / L->cw; if (L->cols < 1) L->cols = 1;
    L->total_rows = (nent + L->cols - 1) / L->cols;
    if (L->total_rows > L->rows) {                                   /* more than one screen: a scroll bar takes some width */
        L->sbw = 8;
        L->cols = (w - L->sbw) / L->cw; if (L->cols < 1) L->cols = 1;
        L->total_rows = (nent + L->cols - 1) / L->cols;
    }
    L->gx = (w - L->sbw - L->cols * L->cw) / 2; if (L->gx < 0) L->gx = 0;
    L->gy = L->u;
}
static int max_top(const struct lay *L) { return L->total_rows > L->rows ? L->total_rows - L->rows : 0; }
static void clamp_top(const struct lay *L) { if (top > max_top(L)) top = max_top(L); if (top < 0) top = 0; }
static void show_sel(const struct lay *L)                           /* scroll so that the selected square is on the screen */
{
    if (sel < 0) return;
    int row = sel / L->cols;
    if (row < top) top = row;
    if (row >= top + L->rows) top = row - L->rows + 1;
    clamp_top(L);
}

/* the buttons in the path bar: Copy and Paste (only when the tile is wide enough) */
static int buttons(int w, const struct lay *L, int *cx, int *cwid, int *px, int *pwid)
{
    int fs = settings_font_scale();
    if (w < 16 * L->u) return 0;
    *cwid = font_width("Copy", fs) + 8; *pwid = font_width("Paste", fs) + 8;
    *px = w - 2 - *pwid; *cx = *px - 2 - *cwid;
    return 1;
}

/* ---------- drawing ---------- */

static void frame(int x, int y, int w, int h, u8 c) { gfx_hline(x, y, w, c); gfx_hline(x, y + h - 1, w, c); gfx_vline(x, y, h, c); gfx_vline(x + w - 1, y, h, c); }
static void tri_up(int cx, int y, int half, u8 c) { for (int r = 0; r < half; r++) gfx_hline(cx - r, y + r, 2 * r + 1, c); }

static void glyph(int kind, int x, int y, int s)                     /* the picture on the square (s x s) */
{
    #define PX(f) ((s * (f)) / 100)
    switch (kind) {
    case IK_FOLDER:
        gfx_rect(x + PX(14), y + PX(24), PX(30), PX(14), C_WINE_DIM);                    /* the tab */
        gfx_rect(x + PX(14), y + PX(32), PX(72), PX(46), C_WINE_DIM);                    /* the back */
        gfx_rect(x + PX(14), y + PX(42), PX(72), PX(36), C_WINE);                        /* the front */
        gfx_hline(x + PX(14), y + PX(42), PX(72), C_LIGHT);
        frame(x + PX(14), y + PX(32), PX(72), PX(46), C_BLACK);
        break;
    case IK_UP:
        tri_up(x + s / 2, y + PX(22), PX(22), C_WINE);
        gfx_rect(x + s / 2 - PX(7), y + PX(44), PX(14), PX(30), C_WINE);
        break;
    case IK_PICTURE:
        gfx_rect(x + PX(16), y + PX(22), PX(68), PX(56), C_LIGHT);
        gfx_rect(x + PX(62), y + PX(30), PX(10), PX(10), C_WINE);                        /* the sun */
        tri_up(x + PX(36), y + PX(44), PX(24), C_SHADOW);                                /* two hills */
        tri_up(x + PX(60), y + PX(52), PX(16), C_DARK);
        frame(x + PX(16), y + PX(22), PX(68), PX(56), C_BLACK);
        break;
    default: {                                                                           /* a page: with lines (a text) or with a block (any other file) */
        int px = x + PX(28), py = y + PX(16), pw = PX(44), ph = PX(68);
        gfx_rect(px, py, pw, ph, C_LIGHT);
        frame(px, py, pw, ph, C_BLACK);
        if (kind == IK_TEXT) { for (int i = 0; i < 5; i++) gfx_hline(px + PX(6), py + PX(12) + i * PX(11), pw - PX(12) - (i == 4 ? PX(14) : 0), C_SHADOW); }
        else gfx_rect(px + pw / 2 - PX(7), py + ph / 2 - PX(7), PX(14), PX(14), C_WINE_DIM);
        break; }
    }
    #undef PX
}

static void draw_text_fit(int x, int cellw, int y, const char *s, u8 c, int fs)        /* centred; too wide: cut and ".." */
{
    char t[16]; int n = 0;
    for (; s[n] && n < 14; n++) t[n] = s[n];
    t[n] = 0;
    int maxw = cellw - 4;
    if (font_width(t, fs) > maxw) {
        while (n > 1 && font_width(t, fs) + font_width("..", fs) > maxw) t[--n] = 0;
        t[n] = '.'; t[n + 1] = '.'; t[n + 2] = 0;
    }
    font_draw(x + (cellw - font_width(t, fs)) / 2, y, t, c, fs, 0);
}

void files_draw(int x, int y, int w, int h)
{
    int fs = settings_font_scale();
    struct lay L; layout(w, h, &L); clamp_top(&L);
    last_w = w; last_h = h;
    int u = L.u;
    gfx_ui_bar(x, y, w, u);                                          /* the bar: current folder, where the files live, Copy and Paste */
    int right = w - 2, bcx = 0, bcw = 0, bpx = 0, bpw = 0;
    int has_btn = buttons(w, &L, &bcx, &bcw, &bpx, &bpw);
    if (has_btn) {
        gfx_ui_button(x + bcx, y, bcw, u, 0); font_draw(x + bcx + 4, y + 1, "Copy", sel >= 0 && sel < nent && !(ent[sel].attr & FAT_ATTR_DIR) ? C_BLACK : C_SHADOW, fs, 0);
        gfx_ui_button(x + bpx, y, bpw, u, 0); font_draw(x + bpx + 4, y + 1, "Paste", clip_valid ? C_BLACK : C_SHADOW, fs, 0);
        right = bcx - 2;
    }
    {
        const char *tag = fs_kind() == FS_IDE ? "HD" : (fs_kind() == FS_RAM ? "RAM" : "");   /* where the files live */
        int tw = font_width(tag, fs);
        if (tw && font_width(path, fs) + tw + 8 <= right) font_draw(x + right - tw, y + 1, tag, C_SHADOW, fs, 0);
    }
    font_draw(x + 2, y + 1, path, C_BLACK, fs, right - 4);
    if (status) { font_draw(x + 2, y + u + 1, status, C_BLACK, fs, w - 4); return; }

    for (int i = 0; i < nent; i++) {
        int row = i / L.cols, col = i % L.cols;
        if (row < top || row >= top + L.rows) continue;
        int cx = x + L.gx + col * L.cw, cy = y + L.gy + (row - top) * L.ch;
        int on = i == sel;
        if (on) gfx_ui_select(cx + 1, cy + 1, L.cw - 2, L.ch - 2);
        int ix = cx + (L.cw - L.iw) / 2, iy = cy + 3;
        gfx_ui_button(ix, iy, L.iw, L.iw, 0);
        glyph(kind_of(&ent[i]), ix, iy, L.iw);
        char t[16], f[24]; title_of(&ent[i], t); format_of(&ent[i], f);
        draw_text_fit(cx, L.cw, iy + L.iw + 2, t, on ? C_LIGHT : C_BLACK, fs);
        draw_text_fit(cx, L.cw, iy + L.iw + 2 + u, f, on ? C_LIGHT : C_SHADOW, fs);
    }
    if (L.total_rows > L.rows) {                                     /* the scroll bar */
        int sx = x + w - L.sbw, sy = y + L.gy, sh = L.rows * L.ch;
        gfx_rect(sx, sy, L.sbw, sh, C_FACE);
        int th = sh * L.rows / L.total_rows; if (th < 8) th = 8;
        int ty = sy + (max_top(&L) ? (sh - th) * top / max_top(&L) : 0);
        gfx_ui_button(sx, ty, L.sbw, th, 0);
    }
    gfx_ui_bar(x, y + h - u, w, u);                                  /* the bottom line */
    if (msg[0]) font_draw(x + 2, y + h - u + 1, msg, C_BLACK, fs, w - 4);
    else if (sel >= 0 && sel < nent) {
        char f[24], t[40]; format_of(&ent[sel], f);
        int n = 0; for (int i = 0; ent[sel].name[i] && n < 20; i++) t[n++] = ent[sel].name[i];
        t[n++] = ' '; t[n++] = ' ';
        if (!(ent[sel].attr & FAT_ATTR_DIR)) {
            char d[12]; int k = 0; u32 v = ent[sel].size; do { d[k++] = (char)('0' + v % 10); v /= 10; } while (v && k < 11);
            while (k) t[n++] = d[--k];
            const char *b = " bytes"; for (int i = 0; b[i] && n < 38; i++) t[n++] = b[i];
        } else for (int i = 0; f[i] && n < 38; i++) t[n++] = f[i];
        t[n] = 0;
        font_draw(x + 2, y + h - u + 1, t, C_BLACK, fs, w - 4);
    } else if (nent) {
        char t[24]; int n = 0, k = 0; char d[12]; u32 v = (u32)nent; do { d[k++] = (char)('0' + v % 10); v /= 10; } while (v && k < 11);
        while (k) t[n++] = d[--k];
        const char *b = nent == 1 ? " item" : " items"; for (int i = 0; b[i]; i++) t[n++] = b[i];
        t[n] = 0;
        font_draw(x + 2, y + h - u + 1, t, C_SHADOW, fs, w - 4);
    }
}

/* ---------- opening ---------- */

static void go_up(void)
{
    int n = slen(path);
    while (n > 1 && path[n - 1] == '/') n--;
    while (n > 1 && path[n - 1] != '/') n--;
    if (n > 1) n--;                                                  /* drop the slash too, except for the root */
    path[n] = 0;
    if (n == 0) { path[0] = '/'; path[1] = 0; }
    top = 0; sel = -1; msg[0] = 0;
    files_refresh();
}

static int open_entry(int i)
{
    if (i < 0 || i >= nent) return 0;
    struct fat_info *e = &ent[i];
    msg[0] = 0;
    if (e->attr & FAT_ATTR_DIR) {
        if (streq(e->name, "..")) { go_up(); return 1; }
        int n = slen(path), m = slen(e->name);
        if (n + m + 2 > (int)sizeof path) return 0;
        if (n > 1) path[n++] = '/';
        for (int k = 0; k <= m; k++) path[n + k] = e->name[k];
        top = 0; sel = -1;
        files_refresh();
        return 1;
    }
    struct fat_vol *v = fs_vol();
    if (!v || !open_cb) return 0;
    char full[64];
    if (!join(full, sizeof full, path, e->name)) return 0;
    int m = slen(e->name);
    if (image_cb && m >= 5 && e->name[m - 4] == '.') {                  /* a picture goes to the viewer, not to Notes */
        char a = upc(e->name[m - 3]), b = upc(e->name[m - 2]), c = upc(e->name[m - 1]);
        if ((a == 'P' && b == 'N' && c == 'G') || (a == 'J' && b == 'P' && c == 'G')) { image_cb(full); return 1; }
    }
    static char buf[OPEN_MAX];
    int got = fat_read(v, full, 0, buf, OPEN_MAX);
    if (got < 0) return 0;
    int o = 0;
    for (int k = 0; k < got; k++) {                                  /* keep what the Notes tile can show */
        char c = buf[k];
        if (c == '\r') continue;
        if (c == '\t') c = ' ';
        if (c != '\n' && (c < 32 || c > 126)) c = '.';
        buf[o++] = c;
    }
    open_cb(buf, o > 8192 ? 8192 : o, full, o > 8192 || got == OPEN_MAX);
    return 1;
}

void files_select(int i)
{
    sel = (i >= 0 && i < nent) ? i : -1; msg[0] = 0;
    if (sel >= 0 && last_w) { struct lay L; layout(last_w, last_h, &L); show_sel(&L); }
}

/* ---------- copy and paste ---------- */

int files_copy(void)
{
    if (sel < 0 || sel >= nent) { say("Select a file first."); return 0; }
    struct fat_info *e = &ent[sel];
    if (e->attr & FAT_ATTR_DIR) { say("Folders cannot be copied yet."); return 0; }
    if (!join(clip_path, sizeof clip_path, path, e->name)) { say("The path is too long."); return 0; }
    scopy(clip_name, e->name, sizeof clip_name);
    clip_valid = 1;
    say2("Copied ", e->name);
    return 1;
}

int files_paste(void)
{
    if (!clip_valid) { say("Nothing copied yet. Select a file and press Copy."); return 0; }
    struct fat_vol *v = fs_vol();
    if (!v) { say("No disk."); return 0; }
    struct fat_info st;
    if (fat_stat(v, clip_path, &st) < 0 || (st.attr & FAT_ATTR_DIR)) { clip_valid = 0; say("The copied file is not there any more."); return 0; }

    /* a free name in this folder: the same, or BASE~1.EXT ... BASE~9.EXT */
    char name[16], dst[64], tmp[16]; int found = 0;
    const char *dot = 0; for (int i = 1; clip_name[i]; i++) if (clip_name[i] == '.') dot = clip_name + i;
    int blen = dot ? (int)(dot - clip_name) : slen(clip_name);
    for (int t = 0; t < 10 && !found; t++) {
        if (t == 0) scopy(name, clip_name, sizeof name);
        else {
            int bl = blen > 6 ? 6 : blen, n = 0;
            for (; n < bl; n++) name[n] = clip_name[n];
            name[n++] = '~'; name[n++] = (char)('0' + t);
            if (dot) for (int i = 0; dot[i] && n < 14; i++) name[n++] = dot[i];
            name[n] = 0;
        }
        if (!join(dst, sizeof dst, path, name)) { say("The path is too long."); return 0; }
        struct fat_info other;
        if (fat_stat(v, dst, &other) < 0) found = 1;
    }
    (void)tmp;
    if (!found) { say("Too many copies of this name."); return 0; }

    u32 size = st.size, fr = 0;
    if (fat_free_clusters(v, &fr) == 0 && v->spc) {
        u32 need = (size + v->spc * 512u - 1) / (v->spc * 512u);
        if (need > fr) { say("Not enough room on the disk."); return 0; }
    }
    u8 *buf = 0;
    if (size) {
        buf = (u8 *)kmalloc(size);
        if (!buf) { say("The file is too big to copy (not enough memory)."); return 0; }
        int got = fat_read(v, clip_path, 0, buf, size);
        if (got < 0 || (u32)got != size) { kfree(buf); say("The file could not be read."); return 0; }
    }
    static const u8 nothing[1] = { 0 };
    int r = fat_write_file(v, dst, buf ? buf : nothing, size);
    if (buf) kfree(buf);
    if (r < 0) { say(fat_strerror(r)); return 0; }
    sel = -1;
    files_refresh();
    for (int i = 0; i < nent; i++) if (streq(ent[i].name, name)) sel = i;
    if (last_w) { struct lay L; layout(last_w, last_h, &L); show_sel(&L); }
    say2("Pasted ", name);
    return 1;
}

/* ---------- the mouse and the keys ---------- */

int files_click(int rx, int ry, u32 now_ms)
{
    if (ry < 0 || rx < 0) return 0;
    int w = last_w ? last_w : 200, h = last_h ? last_h : 100;
    struct lay L; layout(w, h, &L); clamp_top(&L);
    if (ry < L.u) {                                                  /* the bar: Copy, Paste, or one level up */
        int bcx, bcw, bpx, bpw;
        if (buttons(w, &L, &bcx, &bcw, &bpx, &bpw)) {
            if (rx >= bcx && rx < bcx + bcw) { files_copy(); return 1; }
            if (rx >= bpx && rx < bpx + bpw) { files_paste(); return 1; }
            if (rx >= bcx - 2) return 0;
        }
        if (slen(path) > 1) { go_up(); return 1; }
        return 0;
    }
    if (status) return 0;
    if (ry >= h - L.u) return 0;                                     /* the bottom line */
    if (L.sbw && rx >= w - L.sbw) {                                  /* the scroll bar: the upper half goes up, the lower half down */
        int before_top = top;
        if (ry - L.gy < L.rows * L.ch / 2) top--; else top++;
        clamp_top(&L);
        return top != before_top;
    }
    int col = (rx - L.gx) / L.cw, row = (ry - L.gy) / L.ch + top;
    int inside = rx >= L.gx && col >= 0 && col < L.cols;
    int i = inside ? row * L.cols + col : -1;
    if (i < 0 || i >= nent) {                                        /* empty space: nothing selected */
        int had = sel >= 0 || msg[0];
        sel = -1; msg[0] = 0; last_idx = -1;
        return had;
    }
    msg[0] = 0;
    if (i == last_idx && now_ms - last_ms <= DOUBLE_MS) { last_idx = -1; return open_entry(i) || 1; }
    sel = i; last_idx = i; last_ms = now_ms;
    return 1;
}

int files_key(const struct key_event *ev)
{
    if (!ev->pressed) return 0;
    int w = last_w ? last_w : 200, h = last_h ? last_h : 100;
    struct lay L; layout(w, h, &L);
    int c = ev->code, ctrl = (ev->mods & KMOD_CTRL) != 0;
    if (ctrl && c == 0x2E) { files_copy(); return 1; }                 /* Ctrl+C */
    if (ctrl && c == 0x2F) { files_paste(); return 1; }                /* Ctrl+V */
    if (c == K_F5) { files_refresh(); return 1; }
    if (status) return 0;
    if (c == K_BACKSPACE) { if (slen(path) > 1) { go_up(); return 1; } return 0; }
    if ((c == K_ENTER || c == K_KPENTER) && sel >= 0) { open_entry(sel); return 1; }
    if (!nent) return 0;
    int ns = sel;
    if (c == K_LEFT)       ns = sel < 0 ? 0 : sel - 1;
    else if (c == K_RIGHT) ns = sel < 0 ? 0 : sel + 1;
    else if (c == K_UP)    ns = sel < 0 ? 0 : sel - L.cols;
    else if (c == K_DOWN)  ns = sel < 0 ? 0 : sel + L.cols;
    else if (c == K_HOME)  ns = 0;
    else if (c == K_END)   ns = nent - 1;
    else if (c == K_PGUP)  ns = sel < 0 ? 0 : sel - L.rows * L.cols;
    else if (c == K_PGDN)  ns = sel < 0 ? 0 : sel + L.rows * L.cols;
    else return 0;
    if (ns < 0) ns = (c == K_UP || c == K_PGUP || c == K_LEFT) ? 0 : ns;
    if (ns < 0) ns = 0;
    if (ns >= nent) ns = nent - 1;
    sel = ns; msg[0] = 0; last_idx = -1;
    show_sel(&L);
    return 1;
}
