#include "bootcfg.h"
#include "fs.h"
#include "gfx.h"
#include "ramdisk.h"

static const struct { int w, h; } modes[] = { { 640, 480 }, { 800, 600 }, { 1024, 768 } };
#define NMODES ((int)(sizeof modes / sizeof modes[0]))
static u32 ram_kb;
static int boot_depth;                                  /* what this boot was asked for (BD_*) */

static u16 check(int w, int h, int state, int depth) { return (u16)(w + h + state + 0xD5 + depth); }

int bootcfg_parse(const u8 *s, struct bootcfg *c)
{
    if (s[0] != 'D' || s[1] != 'R' || s[2] != 'E' || s[3] != 'S') return 0;
    int w = s[4] | (s[5] << 8), h = s[6] | (s[7] << 8), st = s[8], d = s[9];
    if ((u16)(s[10] | (s[11] << 8)) != check(w, h, st, d)) return 0;
    if (st > BC_TRIED || d > BD_256 || w < 64 || h < 64) return 0;
    c->w = w; c->h = h; c->state = st; c->depth = d;
    return 1;
}

void bootcfg_build(u8 *s, int w, int h, int state) { bootcfg_build_d(s, w, h, state, BD_AUTO); }
void bootcfg_build_d(u8 *s, int w, int h, int state, int depth)
{
    for (int i = 0; i < 512; i++) s[i] = 0;
    s[0] = 'D'; s[1] = 'R'; s[2] = 'E'; s[3] = 'S';
    s[4] = (u8)(w & 255); s[5] = (u8)(w >> 8); s[6] = (u8)(h & 255); s[7] = (u8)(h >> 8); s[8] = (u8)state; s[9] = (u8)depth;
    u16 c = check(w, h, state, depth);
    s[10] = (u8)(c & 255); s[11] = (u8)(c >> 8);
}

static int sector_depth(void)                                           /* the depth saved now (BD_AUTO if there is no valid sector) */
{
    u8 s[512]; struct bootcfg c;
    if (fs_kind() != FS_IDE || fs_bootcfg_read(s) != 0 || !bootcfg_parse(s, &c)) return BD_AUTO;
    return c.depth;
}

int bootcfg_mode_count(void)  { return NMODES; }
int bootcfg_mode_w(int i)     { return (i >= 0 && i < NMODES) ? modes[i].w : 0; }
int bootcfg_mode_h(int i)     { return (i >= 0 && i < NMODES) ? modes[i].h : 0; }
int bootcfg_mode_find(int w, int h) { for (int i = 0; i < NMODES; i++) if (modes[i].w == w && modes[i].h == h) return i; return -1; }

void bootcfg_init(u32 ext_kb) { ram_kb = ext_kb; }

int bootcfg_mode_ok(int i)
{
    if (i < 0 || i >= NMODES) return 0;
    if (i == 0) return 1;                                              /* 640x480 always: it is the safe mode */
    int d = sector_depth(), px = d == BD_256 ? 1 : d == BD_TRUE ? 4 : (gfx_truecolour() ? 4 : 1);   /* bytes per pixel of the back buffer */
    return ram_kb >= RAMDISK_KB + (u32)modes[i].w * (u32)modes[i].h * (u32)px / 1024u + 64u;    /* the back buffer must fit above the RAM disk */
}

static int uefi_boot;
void bootcfg_set_uefi(int on) { uefi_boot = on != 0; }
int bootcfg_available(void)
{
    u8 s[512];
    return !uefi_boot && fs_kind() == FS_IDE && !gfx_is_vga16() && fs_bootcfg_read(s) == 0;
}

int bootcfg_current(void) { return bootcfg_mode_find(gfx_width(), gfx_height()); }

int bootcfg_next(void)
{
    u8 s[512]; struct bootcfg c;
    int cur = bootcfg_current();
    if (fs_kind() != FS_IDE || fs_bootcfg_read(s) != 0 || !bootcfg_parse(s, &c)) return cur;
    if (c.state == BC_TRIED) return 0;
    int i = bootcfg_mode_find(c.w, c.h);
    return i >= 0 ? i : cur;
}

static int save(int w, int h, int state, int depth)
{
    u8 s[512];
    bootcfg_build_d(s, w, h, state, depth);
    return fs_bootcfg_write(s) == 0;
}

/* a new size or a forced true colour is a trial (stage2 writes BC_TRIED first); 640x480 in the automatic or 256-colour mode is not */
static int state_for(int w, int h, int depth) { return (w == 640 && h == 480 && depth != BD_TRUE) ? BC_CONFIRMED : BC_TRIAL; }

int bootcfg_request(int mode)
{
    if (!bootcfg_available() || !bootcfg_mode_ok(mode)) return 0;
    int w = modes[mode].w, h = modes[mode].h, d = sector_depth();
    return save(w, h, state_for(w, h, d), d);
}

int bootcfg_depth_next(void) { return sector_depth(); }
int bootcfg_depth_boot(void) { return boot_depth; }

int bootcfg_depth_request(int depth)
{
    if (!bootcfg_available() || depth < BD_AUTO || depth > BD_256) return 0;
    int m = bootcfg_next(), w = modes[m].w, h = modes[m].h;
    return save(w, h, state_for(w, h, depth), depth);
}

int bootcfg_boot(u32 flags)
{
    if (fs_kind() != FS_IDE) return BE_NONE;
    boot_depth = sector_depth();
    if (flags & BF_UNSUPPORTED) { save(640, 480, BC_CONFIRMED, boot_depth); return BE_UNSUPPORTED; }
    if (flags & BF_REVERTED)    { save(640, 480, BC_CONFIRMED, BD_256); boot_depth = BD_256; return BE_REVERTED; }   /* the failed trial may have been true colour */
    if (flags & BF_TRIAL)       return BE_TRIAL;
    return BE_NONE;
}

int bootcfg_keep(void)   { return save(gfx_width(), gfx_height(), BC_CONFIRMED, sector_depth()); }
int bootcfg_reject(void) { return save(640, 480, BC_CONFIRMED, gfx_truecolour() ? BD_256 : sector_depth()); }   /* rejecting a screen that looks wrong: back to the safe way */
