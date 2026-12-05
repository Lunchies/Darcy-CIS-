#include "dcysh.h"
#include "demo.h"
#include "sysinfo.h"
#include "memmap.h"
#include "heap.h"
#include "fs.h"
#include "fat16.h"
#include "programs.h"
#include "tiles.h"
#include "gfx.h"
#include "font.h"
#include "settings.h"
#include "cpuload.h"
#include "memuse.h"
#include <stdarg.h>

#define OUT_LINES 160
#define OUT_COLS  100
#define IN_MAX    90
#define HIST_N    8
#define VIEW_MAX  600            /* bytes of a file shown by "file view" */
#define LIST_MAX  300            /* lines of "file view system" */

/* ---------- output: a ring of lines ---------- */
static char out[OUT_LINES][OUT_COLS];
static int out_head, out_count, cur_len;
static char cur[OUT_COLS];
static int scroll, last_rows = 8;

static void commit(void)
{
    cur[cur_len] = 0;
    for (int i = 0; i <= cur_len; i++) out[out_head][i] = cur[i];
    out_head = (out_head + 1) % OUT_LINES;
    if (out_count < OUT_LINES) out_count++;
    cur_len = 0;
}

static void out_str(const char *s)
{
    for (; *s; s++) {
        if (*s == '\n') { commit(); continue; }
        if (cur_len >= OUT_COLS - 1) commit();           /* very long lines are cut into pieces */
        cur[cur_len++] = *s;
    }
}
static void out_line(const char *s) { out_str(s); out_str("\n"); }

/* tiny printf: %s %c %% and %u %d with optional 0-padding and width, e.g. %02u */
static void out_f(const char *fmt, ...)
{
    char tmp[200];
    int n = 0;
    va_list ap;
    va_start(ap, fmt);
    for (const char *p = fmt; *p && n < 180; p++) {
        if (*p != '%') { tmp[n++] = *p; continue; }
        p++;
        int zero = 0, width = 0;
        if (*p == '0') { zero = 1; p++; }
        while (*p >= '0' && *p <= '9') { width = width * 10 + (*p - '0'); p++; }
        if (*p == 's') {
            const char *s = va_arg(ap, const char *);
            while (*s && n < 180) tmp[n++] = *s++;
        } else if (*p == 'c') {
            tmp[n++] = (char)va_arg(ap, int);
        } else if (*p == 'u' || *p == 'd') {
            u32 v; int neg = 0;
            if (*p == 'd') { int d = va_arg(ap, int); if (d < 0) { neg = 1; v = (u32)(-d); } else v = (u32)d; }
            else v = va_arg(ap, u32);
            char t[12]; int k = 0;
            do { t[k++] = (char)('0' + v % 10); v /= 10; } while (v);
            int len = k + neg;
            if (neg && zero) tmp[n++] = '-';
            for (int pad = len; pad < width && n < 180; pad++) tmp[n++] = zero ? '0' : ' ';
            if (neg && !zero) tmp[n++] = '-';
            while (k) tmp[n++] = t[--k];
        } else if (*p == '%') tmp[n++] = '%';
    }
    va_end(ap);
    tmp[n] = 0;
    out_str(tmp);
}

static const char *line_at(int back)                   /* 0 = newest */
{
    return out[(out_head - 1 - back + OUT_LINES * 2) % OUT_LINES];
}

static int slen(const char *s) { int n = 0; while (s[n]) n++; return n; }
static char lc(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c; }
static int eq_nc(const char *a, const char *b)         /* equal, ignoring case */
{
    while (*a && lc(*a) == lc(*b)) { a++; b++; }
    return *a == *b;
}

static const struct dcysh_host *host;
void dcysh_set_host(const struct dcysh_host *h) { host = h; }

/* ---------- the volume ---------- */
static char cwd[64] = "/";                               /* the folder the shell is "in" (capitals, starts with /) */
static u32 n_files, n_dirs, n_bytes, n_lines;
static int is_dots(const char *name) { return name[0] == '.' && (name[1] == 0 || (name[1] == '.' && name[2] == 0)); }

static void join(char *dst, int cap, const char *dir, const char *name)
{
    int n = 0;
    for (const char *p = dir; *p && n < cap - 2; p++) dst[n++] = *p;
    if (n == 0 || dst[n - 1] != '/') dst[n++] = '/';
    for (const char *p = name; *p && n < cap - 1; p++) dst[n++] = *p;
    dst[n] = 0;
}

static void row(int depth, const char *name, int dir, const char *right)
{
    char line[96]; int n = 0;
    for (int i = 0; i < depth * 2 && n < 20; i++) line[n++] = ' ';
    for (const char *p = name; *p && n < 40; p++) line[n++] = *p;
    if (dir) line[n++] = '/';
    int col = 16;
    if (n >= col) col = n + 1;
    while (n < col) line[n++] = ' ';
    for (const char *p = right; *p && n < 90; p++) line[n++] = *p;
    line[n] = 0;
    out_line(line);
}

static void walk(struct fat_vol *v, const char *path, int depth)
{
    struct fat_info e;
    for (u32 i = 0;; i++) {
        int r = fat_readdir(v, path, i, &e);
        if (r < 0) { out_f("error: %s\n", fat_strerror(r)); return; }
        if (r == 0) return;
        if (is_dots(e.name)) continue;
        if (n_lines >= LIST_MAX) { if (n_lines == LIST_MAX) { out_line("... (list cut)"); n_lines++; } return; }
        n_lines++;
        if (e.attr & FAT_ATTR_DIR) {
            n_dirs++;
            row(depth, e.name, 1, "<DIR>");
            if (depth < 6) {
                char sub[64];
                join(sub, sizeof sub, path, e.name);
                walk(v, sub, depth + 1);
            }
        } else {
            char num[16]; int k = 0; u32 s = e.size;
            char t[12]; int m = 0;
            do { t[m++] = (char)('0' + s % 10); s /= 10; } while (s);
            while (m) num[k++] = t[--m];
            num[k] = 0;
            n_files++; n_bytes += e.size;
            row(depth, e.name, 0, num);
        }
    }
}

static void cmd_file_view_system(void)
{
    struct fat_vol *v = fs_vol();
    if (!v) { out_line("no disk"); return; }
    const struct fs_info *fi = fs_get_info();
    if (fi->kind == FS_IDE) out_f("Disk: IDE %s, %u KB\n", fi->model, fi->kb);
    else out_line(demo_mode() ? "Disk: RAM (demo: not saved)" : "Disk: RAM (not saved)");
    if (fi->was_dirty) out_f("(repaired after an unclean shutdown, %u clusters freed)\n", fi->reclaimed);
    if (fi->damaged) out_line("(warning: damage found, nothing was changed)");
    n_files = n_dirs = n_bytes = n_lines = 0;
    walk(v, "/", 0);
    u32 freec = 0;
    fat_free_clusters(v, &freec);
    out_f("%u files, %u folders, %u bytes\n", n_files, n_dirs, n_bytes);
    out_f("free: %u KB\n", freec * v->spc / 2);
}

/* find files called `name` anywhere (up to 8) */
static char found[8][64];
static int  nfound;
static void search(struct fat_vol *v, const char *path, const char *name, int depth)
{
    struct fat_info e;
    for (u32 i = 0;; i++) {
        int r = fat_readdir(v, path, i, &e);
        if (r <= 0) return;
        if (is_dots(e.name)) continue;
        char full[64];
        join(full, sizeof full, path, e.name);
        if (eq_nc(e.name, name) && nfound < 8) { for (int k = 0; k < 64; k++) found[nfound][k] = full[k]; nfound++; }
        if ((e.attr & FAT_ATTR_DIR) && depth < 6) search(v, full, name, depth + 1);
    }
}

/* A name the person typed -> a full path. A name with a slash is a path (absolute, or from the folder the shell is in); a bare name is looked for in this
 * folder first, then everywhere. 0 = no usable answer (the reason was printed). */
static int resolve(struct fat_vol *v, const char *name, char *path)
{
    int has_slash = 0;
    for (const char *p = name; *p; p++) if (*p == '/' || *p == '\\') has_slash = 1;
    if (has_slash) {
        char tmp[64]; int n = 0;
        for (; name[n] && n < 63; n++) tmp[n] = name[n] == '\\' ? '/' : name[n];
        tmp[n] = 0;
        if (tmp[0] == '/') { for (int k = 0; k <= n; k++) path[k] = tmp[k]; }
        else join(path, 64, cwd, tmp);
        int m = slen(path);
        while (m > 1 && path[m - 1] == '/') path[--m] = 0;           /* "/DOCS/" is "/DOCS" */
    } else {
        join(path, 64, cwd, name);                                   /* a bare name means: in this folder first */
        struct fat_info probe;
        if (fat_stat(v, path, &probe) == FAT_ENOENT) {               /* not here: look everywhere */
            nfound = 0;
            search(v, "/", name, 0);
            if (nfound == 0) { out_f("not found: %s\n", name); return 0; }
            if (nfound > 1) {
                out_f("%s is in several places:\n", name);
                for (int i = 0; i < nfound; i++) out_f("  %s\n", found[i]);
                out_line("use the full path");
                return 0;
            }
            for (int k = 0; k < 64; k++) path[k] = found[0][k];
        }
    }
    return 1;
}

static void cmd_file_view(const char *name)
{
    struct fat_vol *v = fs_vol();
    if (!v) { out_line("no disk"); return; }
    char path[64];
    if (!resolve(v, name, path)) return;

    struct fat_info e;
    int r = fat_stat(v, path, &e);
    if (r < 0) { out_f("%s: %s\n", name, fat_strerror(r)); return; }

    for (char *q = path; *q; q++) if (*q >= 'a' && *q <= 'z') *q = (char)(*q - 32);     /* names are stored in capitals */
    int isdir = (e.attr & FAT_ATTR_DIR) != 0;
    out_f("Name: %s\n", e.name);
    out_f("Path: %s\n", path);
    out_f("Type: %s\n", isdir ? "folder" : "file");
    if (!isdir) out_f("Size: %u bytes\n", e.size);
    out_f("Date: %04u-%02u-%02u %02u:%02u\n", 1980u + (e.date >> 9), (u32)((e.date >> 5) & 15), (u32)(e.date & 31),
          (u32)(e.time >> 11), (u32)((e.time >> 5) & 63));
    char attr[6] = { (e.attr & FAT_ATTR_RO) ? 'R' : '-', (e.attr & FAT_ATTR_HID) ? 'H' : '-',
                     (e.attr & FAT_ATTR_SYS) ? 'S' : '-', isdir ? 'D' : '-', (e.attr & FAT_ATTR_ARC) ? 'A' : '-', 0 };
    out_f("Attr: %s\n", attr);
    if (!isdir) out_f("Start cluster: %u\n", (u32)e.cluster);

    if (isdir) {
        out_line("Contents:");
        n_files = n_dirs = n_bytes = n_lines = 0;
        walk(v, path, 0);
        return;
    }
    static u8 buf[VIEW_MAX];
    int got = fat_read(v, path, 0, buf, VIEW_MAX);
    if (got < 0) { out_f("read error: %s\n", fat_strerror(got)); return; }
    if (got == 0) { out_line("(empty)"); return; }
    out_line("--- contents ---");
    for (int i = 0; i < got; i++) {
        char c = (char)buf[i];
        if (c == '\r') continue;
        if (c == '\n') { out_str("\n"); continue; }
        if (c == '\t') c = ' ';
        if (c < 32 || c > 126) c = '.';
        char one[2] = { c, 0 };
        out_str(one);
    }
    out_str("\n");
    if (e.size > (u32)got) out_f("... (showing %u of %u bytes)\n", (u32)got, e.size);
}

/* ---------- where am i, folders ---------- */
static void upcase(char *s) { for (; *s; s++) if (*s >= 'a' && *s <= 'z') *s = (char)(*s - 32); }

static void cmd_where_am_i(void)
{
    out_f("You are in: %s\n", cwd);
    if (!fs_vol()) out_line("(no disk)");
}

static void cmd_folder_list(void)
{
    struct fat_vol *v = fs_vol();
    if (!v) { out_line("no disk"); return; }
    struct fat_info e;
    int shown = 0;
    out_f("In %s:\n", cwd);
    for (u32 i = 0;; i++) {
        int r = fat_readdir(v, cwd, i, &e);
        if (r < 0) { out_f("error: %s\n", fat_strerror(r)); return; }
        if (r == 0) break;
        if (is_dots(e.name)) continue;
        char num[16]; int k = 0, m = 0; u32 sz = e.size; char t[12];
        do { t[m++] = (char)('0' + sz % 10); sz /= 10; } while (sz);
        while (m) num[k++] = t[--m];
        num[k] = 0;
        row(0, e.name, (e.attr & FAT_ATTR_DIR) != 0, (e.attr & FAT_ATTR_DIR) ? "<DIR>" : num);
        shown++;
    }
    if (!shown) out_line("(empty)");
}

static void cmd_folder_open(const char *name)
{
    struct fat_vol *v = fs_vol();
    if (!v) { out_line("no disk"); return; }
    char path[64];
    int abs = name[0] == '/' || name[0] == '\\';
    if (abs) { int n = 0; for (; name[n] && n < 63; n++) path[n] = name[n] == '\\' ? '/' : name[n]; path[n] = 0; }
    else join(path, sizeof path, cwd, name);
    struct fat_info e;
    int r = fat_stat(v, path, &e);
    if (r < 0) { out_f("no such folder: %s\n", name); return; }
    if (!(e.attr & FAT_ATTR_DIR)) { out_f("%s is a file, not a folder\n", name); return; }
    upcase(path);
    int n = slen(path);
    while (n > 1 && path[n - 1] == '/') path[--n] = 0;       /* "/DOCS/" is "/DOCS" */
    for (int k = 0; k <= n; k++) cwd[k] = path[k];
    out_f("You are in: %s\n", cwd);
}

static void cmd_folder_back(void)
{
    int n = slen(cwd);
    if (n <= 1) { out_line("already at the top: /"); return; }
    while (n > 1 && cwd[n - 1] != '/') n--;                    /* drop the last name */
    if (n > 1) n--;                                            /* and its slash (the root keeps its own) */
    cwd[n] = 0;
    out_f("You are in: %s\n", cwd);
}

/* ---------- about darcy! ---------- */
static void cmd_memory(void)
{
    if (sysinfo_ext_kb()) out_f("Above 1 MB: %u KB (%u MB)\n", sysinfo_ext_kb(), sysinfo_ext_kb() / 1024);
    if (memmap_count()) {
        out_f("BIOS map (E820), %d areas, %u KB usable:\n", memmap_count(), memmap_usable_kb());
        for (int i = 0; i < memmap_count(); i++) {
            const struct mem_region *r = memmap_get(i);
            out_f(" %u KB, %u KB long, %s\n", r->base_kb, r->kb, memmap_type_name(r->type));
        }
    } else out_line("BIOS map: none (size only)");
    if (heap_total()) out_f("Heap: %u KB, %u KB free (largest piece %u KB), %u blocks in use%s\n", heap_total() / 1024, heap_free() / 1024, heap_largest() / 1024, heap_blocks(), heap_check() ? "" : "  DAMAGED!");
    else out_line("Heap: none");
}

static void cmd_about(void)
{
    struct cpu_info ci;
    sysinfo_cpu(&ci);
    out_line("darcy! - " DARCY_VERSION);
    out_f("Build:  %s\n", sysinfo_build());
    out_f("Kernel: %s\n", DARCY_KERNEL);
    out_f("Loader: %s\n", sysinfo_loader());
    out_f("Mode:   %s\n", demo_mode() ? "demo (RAM only)" : "normal");
    if (ci.has_cpuid) {
        out_f("CPU:    %s\n", ci.vendor);
        out_f("        family %d, model %d, step %d\n", ci.family, ci.model, ci.stepping);
    } else {
        out_line("CPU:    no CPUID (386/486)");
    }
    out_f("Screen: %dx%d, %s\n", gfx_width(), gfx_height(), sysinfo_video_mode() == 1 ? "16 colours (VGA)" : "256 colours (VBE)");
    out_f("Draw:   %s\n", gfx_backbuffer_active() ? "double buffered" : "direct");
    if (sysinfo_ext_kb()) out_f("Memory: %u MB above 1 MB\n", sysinfo_ext_kb() / 1024);
    else out_line("Memory: unknown");
    const struct fs_info *fi = fs_get_info();
    if (fi && fi->kind == FS_IDE) out_f("Disk:   IDE %s\n", fi->model);
    else if (fi && fi->kind == FS_RAM) out_line("Disk:   RAM (not saved)");
    else out_line("Disk:   none");
}

/* ---------- programs ---------- */
static void cmd_program_list(void)
{
    for (int i = 0; i < programs_count(); i++)
        out_f("%s  %s\n", program_get(i)->title, program_is_open(i) ? "(open)" : "(closed)");
}

static void cmd_program(const char *verb, const char *name)
{
    int i = program_find(name);
    if (i < 0) { out_f("unknown program: %s\n", name); out_line("try: program list"); return; }
    const char *title = program_get(i)->title;
    int fi = tiles_focus();                              /* commands must not steal the keyboard from the terminal */
    const char *keep = fi >= 0 ? tiles_get(fi)->title : 0;
    if (eq_nc(verb, "open")) {
        int r = program_open(i, 0, 0);
        if (r > 0) out_f("opened %s\n", title);
        else if (r == 0) out_f("%s is already open\n", title);
        else out_f("no room for %s: close or shrink a tile\n", title);
    } else {
        if (program_close(i)) out_f("closed %s\n", title);
        else out_f("%s is not open\n", title);
    }
    if (keep) tiles_set_focus(tiles_find(keep));         /* -1 (nobody) if the focused tile was just closed */
}


/* ---------- file delete (M35) ---------- */
static char del_path[64]; static int del_dir, del_pending;

static int starts_nc(const char *s, const char *prefix) { while (*prefix && lc(*s) == lc(*prefix)) { s++; prefix++; } return *prefix == 0; }

/* system files: the boot loaders (/EFI), the kernel and the install pack (/DARCY), the settings and the account (/DARCY.CFG), the sky picture of the
 * desktop, and anything marked system or hidden */
static int is_system_file(const char *path, const struct fat_info *e)
{
    if (e->attr & (FAT_ATTR_SYS | FAT_ATTR_HID)) return 1;
    static const char *const roots[] = { "/DARCY", "/EFI" };
    for (unsigned i = 0; i < sizeof roots / sizeof roots[0]; i++) {
        int n = slen(roots[i]);
        if (starts_nc(path, roots[i]) && (path[n] == 0 || path[n] == '/')) return 1;
    }
    static const char *const files[] = { "/DARCY.CFG", "/WALL/SKY24.RGB" };
    for (unsigned i = 0; i < sizeof files / sizeof files[0]; i++) if (eq_nc(path, files[i])) return 1;
    return 0;
}

static void do_delete(const char *path, int isdir)
{
    struct fat_vol *v = fs_vol();
    if (!v) { out_line("no disk"); return; }
    int r = isdir ? fat_rmdir(v, path) : fat_delete(v, path);
    if (r == FAT_ENOTEMPTY) { out_f("%s is not empty: delete what is inside first\n", path); return; }
    if (r < 0) { out_f("cannot delete %s: %s\n", path, fat_strerror(r)); return; }
    out_f("deleted: %s\n", path);
    int n = slen(path);
    if (starts_nc(cwd, path) && (cwd[n] == 0 || cwd[n] == '/')) { cwd[0] = '/'; cwd[1] = 0; out_line("(you were inside it: back at /)"); }
    if (host && host->fs_changed) host->fs_changed();
}

static void cmd_file_delete(const char *name)
{
    struct fat_vol *v = fs_vol();
    if (!v) { out_line("no disk"); return; }
    char path[64];
    if (!resolve(v, name, path)) return;
    struct fat_info e;
    int r = fat_stat(v, path, &e);
    if (r < 0) { out_f("%s: %s\n", name, fat_strerror(r)); return; }
    upcase(path);
    if (slen(path) <= 1 || is_dots(e.name)) { out_line("that is not something to delete"); return; }
    int isdir = (e.attr & FAT_ATTR_DIR) != 0;
    if (is_system_file(path, &e)) {
        out_f("%s is a system %s.\n", path, isdir ? "folder" : "file");
        out_line("Why do you need to delete it?");
        out_line("The system may stop starting,");
        out_line("and then you would have to");
        out_line("restore it afterwards.");
        out_line("Delete it anyway? Type yes.");
        out_line("Anything else keeps it.");
        for (int k = 0; k < 64; k++) del_path[k] = path[k];
        del_dir = isdir; del_pending = 1;
        return;
    }
    do_delete(path, isdir);
}

/* ---------- shutdown / reboot with a time (M35) ---------- */
static int pw_kind;                 /* 0 nothing is scheduled, 1 power off, 2 restart */
static u32 pw_deadline, pw_total;   /* ms on the host's clock; the seconds that were asked for */
static u32 pw_noticed = 0xFFFFFFFFu;

#define PW_MAX_SECONDS 86400u
static int parse_seconds(const char *s, u32 *out)
{
    if (!s[0]) return 0;
    u32 v = 0;
    for (; *s; s++) { if (*s < '0' || *s > '9') return 0; v = v * 10 + (u32)(*s - '0'); if (v > 1000000u) return 0; }
    *out = v; return 1;
}

static void power_usage(const char *cmd)
{
    out_f("usage: %s <seconds>\n", cmd);
    out_f("       %s now\n", cmd);
    out_f("       %s cancel\n", cmd);
}

static void cmd_power(int reboot, int argc, char **argv)
{
    const char *cmd = reboot ? "reboot" : "shutdown";
    if (!host || !host->power || !host->now_ms) { out_line("not available here"); return; }
    u32 secs = 0;
    if (argc > 2) { power_usage(cmd); return; }
    if (argc == 2) {
        if (eq_nc(argv[1], "cancel")) {
            if (!pw_kind) out_line("nothing is scheduled");
            else { out_f("%s cancelled\n", pw_kind == 2 ? "Restart" : "Shutdown"); pw_kind = 0; }
            return;
        }
        if (!eq_nc(argv[1], "now") && !parse_seconds(argv[1], &secs)) { power_usage(cmd); return; }
        if (secs > PW_MAX_SECONDS) { out_f("too long: at most %u seconds (a day)\n", PW_MAX_SECONDS); return; }
    }
    if (pw_kind) out_f("(the earlier %s is replaced)\n", pw_kind == 2 ? "restart" : "shutdown");
    if (secs == 0) {
        pw_kind = 0;
        out_line(reboot ? "Restarting now..." : "Powering off now...");
        host->power(reboot);                      /* does not return when it works */
        return;
    }
    pw_kind = reboot ? 2 : 1;
    pw_total = secs; pw_noticed = secs;
    pw_deadline = host->now_ms() + secs * 1000u;
    out_f("%s in %u second%s. Type %s cancel to stop it.\n", reboot ? "Restarting" : "Powering off", secs, secs == 1 ? "" : "s", cmd);
}

int dcysh_tick(void)
{
    if (!pw_kind || !host || !host->now_ms) return 0;
    u32 now = host->now_ms();
    if ((int)(now - pw_deadline) >= 0) {
        int reboot = pw_kind == 2;
        pw_kind = 0;
        out_line(reboot ? "Restarting now..." : "Powering off now...");
        host->power(reboot);
        return 1;
    }
    u32 left = (pw_deadline - now + 999u) / 1000u;                  /* whole seconds still to wait */
    if (left == pw_noticed) return 0;
    pw_noticed = left;
    if (left == 30 || left == 10 || left <= 5) {                    /* a notice at 30, 10, 5, 4, 3, 2, 1 */
        out_f("%s in %u second%s\n", pw_kind == 2 ? "Restarting" : "Powering off", left, left == 1 ? "" : "s");
        return 1;
    }
    return 0;
}

/* ---------- tretrck: processor and memory (M35) ---------- */
static void fmt_kb(char *d, u32 kb)                 /* 416 KB, 2.5 MB, 255 MB */
{
    char t[24]; int n = 0;
    u32 v = kb, frac = 0; const char *unit = " KB";
    if (kb >= 10240u) { v = kb / 1024u; unit = " MB"; }
    else if (kb >= 1024u) { v = kb / 1024u; frac = (kb % 1024u) * 10u / 1024u; unit = " MB"; }
    char dd[12]; int k = 0; do { dd[k++] = (char)('0' + v % 10); v /= 10; } while (v && k < 11);
    while (k) t[n++] = dd[--k];
    if (frac || (kb >= 1024u && kb < 10240u)) { t[n++] = '.'; t[n++] = (char)('0' + frac); }
    for (const char *u = unit; *u; u++) t[n++] = *u;
    t[n] = 0;
    for (int i = 0; i <= n; i++) d[i] = t[i];
}

static void out_bar(int pct)                         /* [####......] */
{
    char b[16]; int n = 0, fill = (pct * 10 + 50) / 100;
    if (fill > 10) fill = 10;
    if (fill < 0) fill = 0;
    b[n++] = '[';
    for (int i = 0; i < 10; i++) b[n++] = i < fill ? '#' : '.';
    b[n++] = ']'; b[n] = 0;
    out_line(b);
}

static void out_row(const char *name, u32 kb)         /* "  name      value" */
{
    char line[48], v[24]; int n = 0;
    fmt_kb(v, kb);
    line[n++] = ' '; line[n++] = ' ';
    for (const char *p = name; *p && n < 20; p++) line[n++] = *p;
    int vl = slen(v);
    while (n < 33 - vl) line[n++] = ' ';
    for (int i = 0; v[i]; i++) line[n++] = v[i];
    line[n] = 0;
    out_line(line);
}

static void cmd_tretrck(void)
{
    out_line("tretrck - resource tracker");
    u32 up = cpuload_uptime_seconds();
    if (up >= 3600) out_f("Up      %u h %02u min %02u s\n", up / 3600, (up / 60) % 60, up % 60);
    else out_f("Up      %u min %02u s\n", up / 60, up % 60);

    int cpu = cpuload_percent(), avg = cpuload_average();
    if (cpu >= 0) {
        out_f("CPU     busy %u%% (last 2 s)\n", (u32)cpu);
        out_bar(cpu);
        if (avg >= 0) out_f("        %u%% since start\n", (u32)avg);
    } else if (avg >= 0) {
        out_f("CPU     busy %u%% so far\n", (u32)avg);
        out_bar(avg);
    } else out_line("CPU     not measured yet");

    u32 total_kb = memmap_count() ? memmap_usable_kb() : (sysinfo_ext_kb() ? 640u + sysinfo_ext_kb() : 0);
    u32 heap_used = heap_total() > heap_free() ? heap_total() - heap_free() : 0;
    u32 used_kb = (memuse_claimed() + heap_used + 1023u) / 1024u;
    char b1[24], b2[24], b3[24];
    if (total_kb) {
        if (used_kb > total_kb) used_kb = total_kb;
        u32 free_kb = total_kb - used_kb, pct = (used_kb * 100u + total_kb / 2) / total_kb;      /* (KB: no overflow below 40 GB) */
        fmt_kb(b1, total_kb); fmt_kb(b2, used_kb); fmt_kb(b3, free_kb);
        out_f("Memory  %s\n", b1);
        out_f("  used  %s  %u%%\n", b2, pct);
        out_f("  free  %s  %u%%\n", b3, 100 - pct);
        out_bar((int)pct);
    } else out_line("Memory  size not known");

    /* who holds it, biggest first */
    struct { const char *name; u32 kb; } rows[MEMUSE_MAX + 1]; int n = 0;
    for (int i = 0; i < memuse_count(); i++) { rows[n].name = memuse_name(i); rows[n].kb = (memuse_bytes(i) + 1023u) / 1024u; n++; }
    if (heap_total()) { rows[n].name = "Heap (in use)"; rows[n].kb = (heap_used + 1023u) / 1024u; n++; }
    for (int i = 0; i < n; i++) for (int j = i + 1; j < n; j++) if (rows[j].kb > rows[i].kb) { __typeof__(rows[0]) t = rows[i]; rows[i] = rows[j]; rows[j] = t; }
    if (n) out_line("Used by:");
    for (int i = 0; i < n; i++) out_row(rows[i].name, rows[i].kb);

    if (pw_kind && host && host->now_ms) {
        u32 now = host->now_ms(), left = (int)(pw_deadline - now) > 0 ? (pw_deadline - now + 999u) / 1000u : 0;
        out_f("Scheduled: %s in %u s\n", pw_kind == 2 ? "restart" : "power off", left);
    }
}

/* ---------- command line ---------- */
static void usage(void)
{
    out_line("usage:");
    out_line(" file view system");
    out_line(" file view <name>");
    out_line(" file delete <name>");
    out_line(" program open <name>");
    out_line(" program close <name>");
    out_line(" program list");
    out_line(" where am i");
    out_line(" folder open|back|home|list");
    out_line(" about darcy!");
    out_line(" shutdown|reboot <seconds>");
    out_line(" tretrck");
}

void dcysh_run(const char *line)
{
    char buf[IN_MAX + 6];
    char *argv[8];
    int argc = 0, n = 0;
    for (; line[n] && n < IN_MAX; n++) buf[n] = line[n];
    buf[n] = 0;
    for (char *p = buf; *p;) {
        while (*p == ' ' || *p == '\t') *p++ = 0;
        if (!*p) break;
        if (argc < 8) argv[argc++] = p;
        while (*p && *p != ' ' && *p != '\t') p++;
    }
    if (del_pending) {                                   /* the answer to "delete it anyway?" */
        del_pending = 0;
        if (argc == 1 && eq_nc(argv[0], "yes")) do_delete(del_path, del_dir);
        else out_f("kept: %s\n", del_path);
        return;
    }
    if (argc == 0) return;

    if (eq_nc(argv[0], "help")) {
        out_line("Commands:");
        out_line(" file view system");
        out_line("   all files and folders");
        out_line(" file view <name>");
        out_line("   info and contents");
        out_line(" file delete <name>");
        out_line("   a file or an empty folder");
        out_line(" program open <name>");
        out_line(" program close <name>");
        out_line(" program list");
        out_line(" where am i");
        out_line("   the folder you are in");
        out_line(" folder open <name>");
        out_line(" folder back   folder home");
        out_line(" folder list");
        out_line(" who am i");
        out_line("   your name, this computer");
        out_line(" about darcy!");
        out_line("   about this system");
        out_line(" memory");
        out_line("   the memory map and the heap");
        out_line(" tretrck");
        out_line("   CPU load, memory used and free");
        out_line(" shutdown <seconds>");
        out_line(" reboot <seconds>");
        out_line("   after that time (0 or now = at");
        out_line("   once); shutdown cancel stops it");
        out_line(" clear   help");
        out_line("Programs: darcy! notes");
        out_line("          files dcysh");
        out_line("          clock pcodixed");
    } else if (eq_nc(argv[0], "memory")) {
        cmd_memory();
    } else if (eq_nc(argv[0], "tretrck")) {
        cmd_tretrck();
    } else if (eq_nc(argv[0], "shutdown")) {
        cmd_power(0, argc, argv);
    } else if (eq_nc(argv[0], "reboot")) {
        cmd_power(1, argc, argv);
    } else if (eq_nc(argv[0], "clear")) {
        out_count = 0; out_head = 0; cur_len = 0; scroll = 0;
    } else if (eq_nc(argv[0], "file")) {
        if (argc >= 2 && eq_nc(argv[1], "view")) {
            if (argc == 3 && eq_nc(argv[2], "system")) cmd_file_view_system();
            else if (argc == 3) cmd_file_view(argv[2]);
            else usage();
        } else if (argc >= 2 && eq_nc(argv[1], "delete")) {
            if (argc == 3) cmd_file_delete(argv[2]);
            else usage();
        } else if (argc >= 2) out_f("unknown: file %s\n", argv[1]);
        else usage();
    } else if (eq_nc(argv[0], "where")) {
        if (argc == 3 && eq_nc(argv[1], "am") && (eq_nc(argv[2], "i") || eq_nc(argv[2], "i?"))) cmd_where_am_i();
        else out_line("did you mean: where am i");
    } else if (eq_nc(argv[0], "who")) {
        if (argc == 3 && eq_nc(argv[1], "am") && (eq_nc(argv[2], "i") || eq_nc(argv[2], "i?"))) {
            if (sysinfo_user()[0]) out_f("%s, on %s\n", sysinfo_user(), sysinfo_computer());
            else out_line("someone nice (no name set yet)");
        } else out_line("did you mean: who am i");
    } else if (eq_nc(argv[0], "about")) {
        if (argc == 1 || (argc == 2 && (eq_nc(argv[1], "darcy!") || eq_nc(argv[1], "darcy")))) cmd_about();
        else out_line("did you mean: about darcy!");
    } else if (eq_nc(argv[0], "folder")) {
        if (argc == 3 && eq_nc(argv[1], "open")) cmd_folder_open(argv[2]);
        else if (argc == 2 && eq_nc(argv[1], "back")) cmd_folder_back();
        else if (argc == 2 && eq_nc(argv[1], "home")) { cwd[0] = '/'; cwd[1] = 0; cmd_where_am_i(); }
        else if (argc == 2 && eq_nc(argv[1], "list")) cmd_folder_list();
        else usage();
    } else if (eq_nc(argv[0], "program")) {
        if (argc == 2 && eq_nc(argv[1], "list")) cmd_program_list();
        else if (argc == 3 && (eq_nc(argv[1], "open") || eq_nc(argv[1], "close"))) cmd_program(argv[1], argv[2]);
        else if (argc >= 2 && !eq_nc(argv[1], "list") && !eq_nc(argv[1], "open") && !eq_nc(argv[1], "close"))
            out_f("unknown: program %s\n", argv[1]);
        else usage();
    } else {
        out_f("unknown command: %s\n", argv[0]);
        out_line("type help");
    }
}

/* ---------- input line, history, keys ---------- */
static char input[IN_MAX + 1];
static int in_len;
static char hist[HIST_N][IN_MAX + 1];
static int hist_n, hist_pos;

void dcysh_init(void)
{
    out_count = out_head = cur_len = scroll = 0;
    cwd[0] = '/'; cwd[1] = 0;
    in_len = 0; input[0] = 0; hist_n = hist_pos = 0;
    del_pending = 0;                                      /* a question that was open is not carried into a new terminal */
    out_line("dcysh - Darcy Shell");
    out_line("type help");
}

static void set_input(const char *s)
{
    in_len = 0;
    while (s[in_len] && in_len < IN_MAX) { input[in_len] = s[in_len]; in_len++; }
    input[in_len] = 0;
}

int dcysh_key(const struct key_event *e)
{
    if (!e->pressed) return 0;
    if (e->code == K_ENTER || e->code == K_KPENTER) {
        out_f("dcysh> %s\n", input);
        if (in_len > 0 && !(hist_n > 0 && eq_nc(hist[hist_n - 1], input) && slen(hist[hist_n - 1]) == in_len)) {
            if (hist_n == HIST_N) { for (int i = 1; i < HIST_N; i++) for (int k = 0; k <= IN_MAX; k++) hist[i - 1][k] = hist[i][k]; hist_n--; }
            for (int k = 0; k <= in_len; k++) hist[hist_n][k] = input[k];
            hist_n++;
        }
        hist_pos = hist_n;
        char line[IN_MAX + 1];
        for (int k = 0; k <= in_len; k++) line[k] = input[k];
        in_len = 0; input[0] = 0; scroll = 0;
        dcysh_run(line);
        return 1;
    }
    if (e->code == K_BACKSPACE) { if (in_len > 0) input[--in_len] = 0; scroll = 0; return 1; }
    if (e->code == K_ESC) { in_len = 0; input[0] = 0; return 1; }
    if (e->code == K_UP)   { if (hist_pos > 0) { hist_pos--; set_input(hist[hist_pos]); } return 1; }
    if (e->code == K_DOWN) {
        if (hist_pos < hist_n - 1) { hist_pos++; set_input(hist[hist_pos]); }
        else { hist_pos = hist_n; set_input(""); }
        return 1;
    }
    if (e->code == K_PGUP) { scroll += last_rows > 2 ? last_rows - 2 : 1; return 1; }
    if (e->code == K_PGDN) { scroll -= last_rows > 2 ? last_rows - 2 : 1; if (scroll < 0) scroll = 0; return 1; }
    if (e->code == 0x26 && (e->mods & KMOD_CTRL)) { out_count = out_head = cur_len = 0; scroll = 0; return 1; }   /* Ctrl+L */
    if (e->ch >= 32 && e->ch < 127 && in_len < IN_MAX) { input[in_len++] = e->ch; input[in_len] = 0; scroll = 0; return 1; }
    return 0;
}

/* ---------- drawing ---------- */
void dcysh_draw(int x, int y, int w, int h)
{
    int fs = settings_font_scale();
    int cw = FONT_W * fs, rh = FONT_H * fs + 2;
    int cols = (w - 4) / cw, rows = h / rh;
    gfx_rect(x, y, w, h, C_BLACK);
    if (cols < 4 || rows < 2) return;
    last_rows = rows;

    int avail = rows - 1;                                /* the last row is the prompt */
    /* how many visual rows does everything take? (long lines wrap to the tile width) */
    int total = 0;
    for (int k = 0; k < out_count; k++) { int l = slen(line_at(k)); total += l ? (l + cols - 1) / cols : 1; }
    int maxscroll = total > avail ? total - avail : 0;
    if (scroll > maxscroll) scroll = maxscroll;

    int yrow = avail - 1, skip = scroll;
    for (int k = 0; k < out_count && yrow >= 0; k++) {
        const char *s = line_at(k);
        int l = slen(s), segs = l ? (l + cols - 1) / cols : 1;
        for (int sg = segs - 1; sg >= 0 && yrow >= 0; sg--) {
            if (skip > 0) { skip--; continue; }
            char seg[OUT_COLS]; int m = 0;
            for (int i = sg * cols; i < l && m < cols; i++) seg[m++] = s[i];
            seg[m] = 0;
            font_draw_mono(x + 2, y + yrow * rh + 1, seg, C_LIGHT, fs, 0);
            yrow--;
        }
    }

    char prompt[IN_MAX + 12]; int n = 0;                 /* "dcysh> " + input + caret, showing the tail if it is long */
    const char *pr = "dcysh> ";
    for (int i = 0; pr[i]; i++) prompt[n++] = pr[i];
    for (int i = 0; i < in_len; i++) prompt[n++] = input[i];
    prompt[n++] = '_'; prompt[n] = 0;
    const char *show = prompt;
    if (n > cols) show = prompt + (n - cols);
    font_draw_mono(x + 2, y + avail * rh + 1, show, C_LIGHT, fs, 0);
}
