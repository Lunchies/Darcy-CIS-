#include "gfx.h"

/* Hardware access. The host tests replace these by a software model of the VGA. */
#ifdef HOST_TEST
extern void vga_outb(u16 port, u8 v);
extern u8   vga_read(u32 off);
extern void vga_write(u32 off, u8 v);
#define OUTB(p, v) vga_outb((p), (v))
#else
#include "io.h"
#define OUTB(p, v) outb((p), (v))
static inline u8   vga_read(u32 off)         { return *(volatile u8 *)(0xA0000u + off); }
static inline void vga_write(u32 off, u8 v)  { *(volatile u8 *)(0xA0000u + off) = v; }
#endif

static u8 *g_fb;
static u32 g_pitch, g_w, g_h;               /* pitch in bytes */
/* True colour (VBE 32 bits per pixel, M25). The programs still draw with palette indices: in this mode an index is turned into a pixel through
 * pal32[] when it is written (kmain fills the table where it used to program the DAC), so nothing that was written for 256 colours changes.
 * New code can use real RGB (gfx_rgb, gfx_*32, gfx_blit_rgb). A palette change does not recolour what is already on the screen (a DAC would):
 * gfx_palette_dirty() tells the main loop to repaint. */
static int g_bpp = 8;
static u32 pal32[256];
static u8 sh_r = 16, sh_g = 8, sh_b = 0;
static int pal_dirty;
static int g_planar;
static int g_vga16;                      /* the real mode: stays 1 while a frame is drawn into the (linear) back buffer */
static int cur_mask = -1;

/* double buffering: while a frame is being drawn, every primitive writes to g_back (always linear, one byte per
 * pixel, the full 8-bit colour code) and the real screen is not touched; gfx_frame_end() copies the finished frame. */
static u8 *g_back;
static int g_in_frame;
static u8 *f_fb;                        /* the screen's own target, saved while a frame is drawn */
static u32 f_pitch;
static int f_planar;

/* the interface colours (RGB, 8 bits per channel) */
const unsigned char gfx_ui_rgb[GFX_UI_COLORS][3] = {
    {   0,   0,   0 },     /* C_BLACK */
    {  64,  64,  64 },     /* C_DARK */
    { 128, 128, 128 },     /* C_SHADOW */
    { 192, 192, 192 },     /* C_FACE */
    { 255, 255, 255 },     /* C_LIGHT */
    { 114,  24,  46 },     /* C_WINE: focused border, deep wine */
    { 150,  72,  88 },     /* C_WINE_DIM: other borders, dusty wine */
    { 160, 160, 160 },     /* C_DESK: plain desktop (a screen the wallpaper does not fit) */
};

/* the dark theme: the same eight indices, other colours (text becomes light, panels dark); only the palette changes */
const unsigned char gfx_ui_rgb_dark[GFX_UI_COLORS][3] = {
    { 226, 226, 234 },     /* C_BLACK: text */
    { 170, 170, 188 },     /* C_DARK */
    { 128, 128, 146 },     /* C_SHADOW: quiet text */
    {  54,  54,  66 },     /* C_FACE: panels, headings */
    {  26,  26,  32 },     /* C_LIGHT: program backgrounds */
    { 178,  50,  88 },     /* C_WINE: focused border */
    { 104,  46,  66 },     /* C_WINE_DIM: other borders */
    {  18,  18,  24 },     /* C_DESK */
};
static int g_theme;
int gfx_theme(void) { return g_theme; }
void gfx_set_theme(int dark) { g_theme = dark ? 1 : 0; }
/* glass style: entries 8..15 (VBE only) and the two accent colours that replace the wine reds while it is on */
const unsigned char gfx_glass_rgb[GFX_GLASS_COLORS][3] = {
    { 214, 232, 252 },     /* C_G_HI: the white-ish highlight line */
    { 150, 192, 238 },     /* C_G_LIGHT: top of the glass */
    {  92, 148, 218 },     /* C_G_MID */
    {  46,  98, 176 },     /* C_G_DEEP: bottom of the glass */
    {  22,  52, 110 },     /* C_G_EDGE: outlines */
    { 222, 228, 238 },     /* C_G_FROST1: frosted frame of a window without focus (top) */
    { 160, 172, 194 },     /* C_G_FROST2: frosted frame (bottom), quiet outlines */
    {  58, 128, 224 },     /* C_G_SEL: selection */
};
const unsigned char gfx_glass_accent[2][3] = { { 46, 98, 176 }, { 118, 140, 178 } };
static int g_glass;
void gfx_set_glass(int on) { g_glass = on ? 1 : 0; }
int  gfx_glass(void) { return g_glass && !g_vga16; }

const unsigned char *gfx_ui_colour(int i)
{
    if (gfx_glass() && (i == C_WINE || i == C_WINE_DIM)) return gfx_glass_accent[i == C_WINE ? 0 : 1];
    return (g_theme ? gfx_ui_rgb_dark : gfx_ui_rgb)[i < 0 || i >= GFX_UI_COLORS ? 0 : i];
}

int gfx_is_vga16(void) { return g_vga16; }

void gfx_init(u8 *fb, u32 pitch, u32 w, u32 h)
{
    g_fb = fb; g_pitch = pitch; g_w = w; g_h = h;
    g_planar = 0; g_vga16 = 0; g_bpp = 8;
    g_back = 0; g_in_frame = 0;
}

void gfx_init32(u8 *fb, u32 pitch, u32 w, u32 h, int rpos, int gpos, int bpos)
{
    gfx_init(fb, pitch, w, h);
    g_bpp = 32; sh_r = (u8)rpos; sh_g = (u8)gpos; sh_b = (u8)bpos;
    for (int i = 0; i < 256; i++) pal32[i] = 0;
}
int gfx_truecolour(void) { return g_bpp == 32; }
u32 gfx_rgb(int r, int g, int b) { return ((u32)(r & 255) << sh_r) | ((u32)(g & 255) << sh_g) | ((u32)(b & 255) << sh_b); }
void gfx_unrgb(u32 px, int *r, int *g, int *b) { *r = (int)((px >> sh_r) & 255); *g = (int)((px >> sh_g) & 255); *b = (int)((px >> sh_b) & 255); }
void gfx_set_pal(int i, int r, int g, int b) { if (i >= 0 && i < 256) { pal32[i] = gfx_rgb(r, g, b); pal_dirty = 1; } }
u32  gfx_pal_pixel(int i) { return pal32[i & 255]; }
int  gfx_palette_dirty(void) { int d = pal_dirty; pal_dirty = 0; return d; }
u32 gfx_mix(u32 a, u32 b, int t, int tmax)         /* a * (1 - t/tmax) + b * t/tmax, channel by channel */
{
    int ar, ag, ab, br, bg, bb; gfx_unrgb(a, &ar, &ag, &ab); gfx_unrgb(b, &br, &bg, &bb);
    return gfx_rgb(ar + (br - ar) * t / tmax, ag + (bg - ag) * t / tmax, ab + (bb - ab) * t / tmax);
}

/* ---------- planar VGA (mode 12h) ----------
 * 80 bytes per row, 8 pixels per byte (bit 7 = leftmost), colour = 4 bits spread over 4 planes.
 * We use write mode 2: the CPU byte holds the colour, the Bit Mask register picks the pixels;
 * masked-out pixels keep what the latches hold, so partial bytes are "read, then write". */

static void set_mask(u8 m)
{
    if ((int)m != cur_mask) { OUTB(0x3CE, 8); OUTB(0x3CF, m); cur_mask = m; }
}

void gfx_init_vga16(void)
{
    g_planar = 1; g_vga16 = 1; g_fb = 0; g_pitch = 80; g_w = 640; g_h = 480;
    g_back = 0; g_in_frame = 0;
    OUTB(0x3CE, 5); OUTB(0x3CF, 0x02);      /* write mode 2, read mode 0 */
    OUTB(0x3CE, 3); OUTB(0x3CF, 0x00);      /* replace, no rotate */
    OUTB(0x3CE, 1); OUTB(0x3CF, 0x00);      /* set/reset disabled */
    OUTB(0x3C4, 2); OUTB(0x3C5, 0x0F);      /* write all four planes */
    cur_mask = -1;
    set_mask(0xFF);
}

static void rect_planar(int x, int y, int x1, int y1, u8 c4)   /* clipped, x1/y1 exclusive */
{
    int bx0 = x >> 3, bx1 = (x1 - 1) >> 3;
    u8 lm = (u8)(0xFF >> (x & 7));
    u8 rm = (u8)(0xFF << (7 - ((x1 - 1) & 7)));
    for (int j = y; j < y1; j++) {
        u32 row = (u32)j * 80;
        if (bx0 == bx1) {
            set_mask((u8)(lm & rm));
            (void)vga_read(row + bx0);              /* load the latches */
            vga_write(row + bx0, c4);
            continue;
        }
        int f0 = bx0, f1 = bx1;
        if (lm != 0xFF) {
            set_mask(lm); (void)vga_read(row + bx0); vga_write(row + bx0, c4);
            f0++;
        }
        if (rm != 0xFF) {
            set_mask(rm); (void)vga_read(row + bx1); vga_write(row + bx1, c4);
            f1--;
        }
        if (f0 <= f1) {
            set_mask(0xFF);                          /* whole bytes: no latches needed */
            for (int b = f0; b <= f1; b++) vga_write(row + b, c4);
        }
    }
}

/* ---------- common drawing ---------- */

int gfx_width(void)  { return (int)g_w; }
int gfx_height(void) { return (int)g_h; }

u8 gfx_getpixel(int x, int y)
{
    if (x < 0 || y < 0 || (u32)x >= g_w || (u32)y >= g_h) return 0;
    if (g_bpp == 32) {                                   /* the palette index whose pixel this is (exact match), else 0 */
        u32 px = ((const u32 *)(g_fb + (u32)y * g_pitch))[x];
        for (int i = 0; i < 256; i++) if (pal32[i] == px) return (u8)i;
        return 0;
    }
    if (!g_planar) return g_fb[(u32)y * g_pitch + (u32)x];

    u32 off = (u32)y * 80 + ((u32)x >> 3);
    int bit = 7 - (x & 7);
    u8 v = 0;
    for (int p = 0; p < 4; p++) {
        OUTB(0x3CE, 4); OUTB(0x3CF, (u8)p);          /* read map select */
        if ((vga_read(off) >> bit) & 1) v |= (u8)(1 << p);
    }
    return v;
}

void gfx_putpixel(int x, int y, u8 c)
{
    if (x < 0 || y < 0 || (u32)x >= g_w || (u32)y >= g_h) return;
    if (g_bpp == 32) { ((u32 *)(g_fb + (u32)y * g_pitch))[x] = pal32[c]; return; }
    if (!g_planar) { g_fb[(u32)y * g_pitch + (u32)x] = c; return; }

    u32 off = (u32)y * 80 + ((u32)x >> 3);
    set_mask((u8)(0x80 >> (x & 7)));
    (void)vga_read(off);
    vga_write(off, (u8)(c & 15));
}

/* fast fill / copy of a row of bytes: REP STOSD / MOVSD on the real thing, plain loops on the host that runs the tests */
static inline void fill_bytes(u8 *p, u8 c, u32 n)
{
#ifdef __i386__
    u32 v = (u32)c * 0x01010101u, q = n >> 2;
    __asm__ volatile("cld; rep stosl" : "+D"(p), "+c"(q) : "a"(v) : "memory");
    n &= 3;
    while (n--) *p++ = c;
#else
    for (u32 i = 0; i < n; i++) p[i] = c;
#endif
}
static inline void copy_bytes(u8 *d, const u8 *s, u32 n)
{
#ifdef __i386__
    u32 q = n >> 2;
    __asm__ volatile("cld; rep movsl" : "+D"(d), "+S"(s), "+c"(q) : : "memory");
    n &= 3;
    while (n--) *d++ = *s++;
#else
    for (u32 i = 0; i < n; i++) d[i] = s[i];
#endif
}

static inline void fill_words(u32 *p, u32 v, u32 n)
{
#ifdef __i386__
    __asm__ volatile("cld; rep stosl" : "+D"(p), "+c"(n) : "a"(v) : "memory");
#else
    for (u32 i = 0; i < n; i++) p[i] = v;
#endif
}

void gfx_rect32(int x, int y, int w, int h, u32 px)           /* true colour only: a rectangle of one real colour */
{
    if (g_bpp != 32) return;
    int x1 = x + w, y1 = y + h;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x1 > (int)g_w) x1 = (int)g_w;
    if (y1 > (int)g_h) y1 = (int)g_h;
    if (x >= x1 || y >= y1) return;
    for (int j = y; j < y1; j++) fill_words((u32 *)(g_fb + (u32)j * g_pitch) + x, px, (u32)(x1 - x));
}
void gfx_putpixel32(int x, int y, u32 px)
{
    if (g_bpp != 32 || x < 0 || y < 0 || (u32)x >= g_w || (u32)y >= g_h) return;
    ((u32 *)(g_fb + (u32)y * g_pitch))[x] = px;
}
u32 gfx_getpixel32(int x, int y)
{
    if (g_bpp != 32 || x < 0 || y < 0 || (u32)x >= g_w || (u32)y >= g_h) return 0;
    return ((const u32 *)(g_fb + (u32)y * g_pitch))[x];
}
/* the pixel as it is stored: a palette index in the 8-bit modes, the real pixel in true colour (cursor: save what is under it, put it back) */
u32  gfx_raw_get(int x, int y) { return g_bpp == 32 ? gfx_getpixel32(x, y) : gfx_getpixel(x, y); }
void gfx_raw_put(int x, int y, u32 v) { if (g_bpp == 32) gfx_putpixel32(x, y, v); else gfx_putpixel(x, y, (u8)v); }

/* a picture of 24-bit RGB (3 bytes per pixel, R first) at dx,dy, clipped; true colour only */
void gfx_blit_rgb(const u8 *rgb, int w, int h, int dx, int dy)
{
    if (g_bpp != 32) return;
    int x0 = dx < 0 ? -dx : 0, y0 = dy < 0 ? -dy : 0, x1 = w, y1 = h;
    if (dx + x1 > (int)g_w) x1 = (int)g_w - dx;
    if (dy + y1 > (int)g_h) y1 = (int)g_h - dy;
    for (int j = y0; j < y1; j++) {
        const u8 *s = rgb + ((u32)j * (u32)w + (u32)x0) * 3;
        u32 *d = (u32 *)(g_fb + (u32)(j + dy) * g_pitch) + dx;
        for (int i = x0; i < x1; i++, s += 3) d[i] = gfx_rgb(s[0], s[1], s[2]);
    }
}

void gfx_rect(int x, int y, int w, int h, u8 c)
{
    int x1 = x + w, y1 = y + h;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x1 > (int)g_w) x1 = (int)g_w;
    if (y1 > (int)g_h) y1 = (int)g_h;
    if (x >= x1 || y >= y1) return;

    if (g_bpp == 32) { for (int j = y; j < y1; j++) fill_words((u32 *)(g_fb + (u32)j * g_pitch) + x, pal32[c], (u32)(x1 - x)); return; }
    if (g_planar) { rect_planar(x, y, x1, y1, (u8)(c & 15)); return; }
    for (int j = y; j < y1; j++) {
        fill_bytes(g_fb + (u32)j * g_pitch + (u32)x, c, (u32)(x1 - x));
    }
}

/* A whole picture of palette indices (through `lut` if there is one). Linear: row copies. Planar: per byte of 8 pixels,
 * one write when the pixels share a colour, else one masked write per distinct colour (write mode 2: the bit mask picks
 * the pixels). In VGA 16-colour mode the caller passes the wallpaper's lut so that every value lands in 0..15. */
void gfx_blit_pic_at(const u8 *src, int w, int h, int dx, int dy, const u8 *lut)
{
    if (g_planar) { if (dx == 0 && dy == 0) gfx_blit_pic(src, w, h, lut); return; }
    int x0 = dx < 0 ? -dx : 0, y0 = dy < 0 ? -dy : 0;
    int x1 = w, y1 = h;
    if (dx + x1 > (int)g_w) x1 = (int)g_w - dx;
    if (dy + y1 > (int)g_h) y1 = (int)g_h - dy;
    if (g_bpp == 32) {
        for (int j = y0; j < y1; j++) {
            const u8 *s = src + (u32)j * (u32)w;
            u32 *d = (u32 *)(g_fb + (u32)(j + dy) * g_pitch) + dx;
            if (lut) for (int i = x0; i < x1; i++) d[i] = pal32[lut[s[i]]];
            else     for (int i = x0; i < x1; i++) d[i] = pal32[s[i]];
        }
        return;
    }
    for (int j = y0; j < y1; j++) {
        const u8 *s = src + (u32)j * (u32)w;
        u8 *d = g_fb + (u32)(j + dy) * g_pitch + dx;
        if (lut) for (int i = x0; i < x1; i++) d[i] = lut[s[i]];
        else     copy_bytes(d + x0, s + x0, (u32)(x1 - x0));
    }
}

void gfx_blit_pic(const u8 *src, int w, int h, const u8 *lut)
{
    int cw = w < (int)g_w ? w : (int)g_w, ch = h < (int)g_h ? h : (int)g_h;
    for (int j = 0; j < ch; j++) {
        const u8 *s = src + (u32)j * (u32)w;
        if (g_bpp == 32) {
            u32 *d = (u32 *)(g_fb + (u32)j * g_pitch);
            for (int i = 0; i < cw; i++) d[i] = pal32[lut ? lut[s[i]] : s[i]];
            continue;
        }
        if (!g_planar) {
            u8 *d = g_fb + (u32)j * g_pitch;
            if (lut) for (int i = 0; i < cw; i++) d[i] = lut[s[i]];
            else     for (int i = 0; i < cw; i++) d[i] = s[i];
            continue;
        }
        u32 row = (u32)j * 80;
        int bytes = cw >> 3;
        for (int b = 0; b < bytes; b++) {
            u8 v[8];
            int same = 1;
            for (int k = 0; k < 8; k++) { v[k] = (u8)((lut ? lut[s[b * 8 + k]] : s[b * 8 + k]) & 15); if (v[k] != v[0]) same = 0; }
            if (same) { set_mask(0xFF); vga_write(row + b, v[0]); continue; }
            u8 done = 0;
            for (int k = 0; k < 8; k++) {
                if (done & (0x80 >> k)) continue;
                u8 m = 0;
                for (int q = k; q < 8; q++) if (v[q] == v[k]) m |= (u8)(0x80 >> q);
                done |= m;
                set_mask(m);
                (void)vga_read(row + b);          /* load the latches: pixels outside the mask keep what is there now */
                vga_write(row + b, v[k]);
            }
        }
        for (int i = bytes * 8; i < cw; i++) gfx_putpixel(i, j, lut ? lut[s[i]] : s[i]);
    }
}

/* ---------- double buffering ---------- */

int gfx_backbuffer_init(u8 *mem, u32 bytes)
{
    g_in_frame = 0;
    g_back = 0;
    if (!mem || bytes < g_w * g_h * (g_bpp == 32 ? 4u : 1u)) return 0;     /* not enough memory: keep drawing straight to the screen */
    g_back = mem;
    for (u32 i = 0, n = g_w * g_h * (g_bpp == 32 ? 4u : 1u) / 4u; i < n; i++) ((u32 *)mem)[i] = 0;      /* black, not whatever the loader left in that memory: nothing stray can reach the screen in a first, partly drawn frame */
    return 1;
}

int gfx_backbuffer_active(void) { return g_back != 0; }

void gfx_frame_begin(void)
{
    if (!g_back || g_in_frame) return;
    f_fb = g_fb; f_pitch = g_pitch; f_planar = g_planar;
    g_fb = g_back; g_pitch = g_bpp == 32 ? g_w * 4 : g_w; g_planar = 0;        /* from now on everything lands in the back buffer */
    g_in_frame = 1;
}

/* put the screen's own target back without showing the frame (used by the panic screen, which must draw on the real screen) */
void gfx_frame_abort(void)
{
    if (!g_in_frame) return;
    g_fb = f_fb; g_pitch = f_pitch; g_planar = f_planar;
    g_in_frame = 0;
}

/* linear screen: copy row by row, a dword at a time */
static void copy_row(u8 *d, const u8 *s, u32 n)
{
    u32 dw = n >> 2;
#ifdef HOST_TEST
    for (u32 i = 0; i < dw * 4; i++) d[i] = s[i];
#else
    u32 c = dw;
    __asm__ volatile("cld; rep movsl" : "+D"(d), "+S"(s), "+c"(c) : : "memory");
#endif
    for (u32 i = dw * 4; i < n; i++) *d++ = *s++;
}

void gfx_blit_px32(const u32 *src, int w, int h)
{
    if (g_bpp != 32) return;
    int cw = w < (int)g_w ? w : (int)g_w, ch = h < (int)g_h ? h : (int)g_h;
    for (int j = 0; j < ch; j++) copy_row(g_fb + (u32)j * g_pitch, (const u8 *)(src + (u32)j * (u32)w), (u32)cw * 4u);
}

void gfx_frame_end(void)
{
    if (!g_in_frame) return;
    gfx_frame_abort();                                  /* back to the screen... */
    if (!g_planar) {
        u32 bw = g_bpp == 32 ? g_w * 4 : g_w;
        for (u32 j = 0; j < g_h; j++) copy_row(g_fb + j * g_pitch, g_back + j * bw, bw);   /* ...and show the whole frame at once */
    } else {
        gfx_blit_pic(g_back, (int)g_w, (int)g_h, 0);    /* VGA 16 colours: pack into the planes (the frame already holds 0..15) */
    }
}

void gfx_hatch(int x, int y, int w, int h, u8 c)
{
    if (g_planar && (x & 7) == 0 && (w & 7) == 0 && x >= 0 && y >= 0 &&
        x + w <= (int)g_w && y + h <= (int)g_h) {
        /* the stripe pattern repeats every 8 pixels, so each row is one mask for every byte */
        u8 c4 = (u8)(c & 15);
        for (int j = 0; j < h; j++) {
            u8 m = 0;
            for (int b = 0; b < 8; b++)
                if (((b + j) >> 2) & 1) m |= (u8)(0x80 >> b);
            if (!m) continue;
            set_mask(m);
            u32 row = (u32)(y + j) * 80;
            for (int bx = x >> 3; bx < (x + w) >> 3; bx++) {
                (void)vga_read(row + bx);
                vga_write(row + bx, c4);
            }
        }
        return;
    }
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++)
            if (((i + j) >> 2) & 1) gfx_putpixel(x + i, y + j, c);
}

void gfx_hline(int x, int y, int w, u8 c) { gfx_rect(x, y, w, 1, c); }
void gfx_vline(int x, int y, int h, u8 c) { gfx_rect(x, y, 1, h, c); }

/* ---------- glass style ---------- */

static const u8 r_inset[4] = { 3, 2, 1, 1 };            /* how far row k (from the top or bottom) is cut in: radius 4 */
static const u8 bayer2[4]  = { 0, 2, 3, 1 };            /* 2x2 ordered dither thresholds */

void gfx_vgrad(int x, int y, int w, int h, const u8 *ramp, int n, int corner)
{
    if (w <= 0 || h <= 0 || n <= 0) return;
    if (g_bpp == 32) {                                   /* true colour: every row its own blend, no dither */
        for (int j = 0; j < h; j++) {
            int pos = n > 1 && h > 1 ? (j * (n - 1) * 256) / (h - 1) : 0;
            int k = pos >> 8, fr = pos & 255;
            if (k >= n - 1) { k = n - 1; fr = 0; }
            int ins = 0;
            if (corner) { if (j < 4) ins = r_inset[j]; else if (j >= h - 4) ins = r_inset[h - 1 - j]; }
            u32 px = fr ? gfx_mix(pal32[ramp[k]], pal32[ramp[k + 1]], fr, 256) : pal32[ramp[k]];
            gfx_rect32(x + ins, y + j, w - 2 * ins, 1, px);
        }
        return;
    }
    for (int j = 0; j < h; j++) {
        int pos = n > 1 && h > 1 ? (j * (n - 1) * 4) / (h - 1) : 0;      /* quarter steps between ramp entries */
        int k = pos >> 2, fr = pos & 3;
        if (k >= n - 1) { k = n - 1; fr = 0; }
        int ins = 0;
        if (corner) { if (j < 4) ins = r_inset[j]; else if (j >= h - 4) ins = r_inset[h - 1 - j]; }
        int x0 = x + ins, x1 = x + w - ins;
        if (fr == 0) { gfx_rect(x0, y + j, x1 - x0, 1, ramp[k]); continue; }
        for (int i = x0; i < x1; i++)
            gfx_putpixel(i, y + j, fr > bayer2[((y + j) & 1) * 2 + (i & 1)] ? ramp[k + 1] : ramp[k]);
    }
}

void gfx_rbox(int x, int y, int w, int h, u8 c)
{
    if (w < 10 || h < 10) return;
    gfx_hline(x + 3, y, w - 6, c);              gfx_hline(x + 3, y + h - 1, w - 6, c);
    gfx_putpixel(x + 2, y + 1, c);              gfx_putpixel(x + w - 3, y + 1, c);
    gfx_putpixel(x + 2, y + h - 2, c);          gfx_putpixel(x + w - 3, y + h - 2, c);
    gfx_putpixel(x + 1, y + 2, c);              gfx_putpixel(x + w - 2, y + 2, c);
    gfx_putpixel(x + 1, y + h - 3, c);          gfx_putpixel(x + w - 2, y + h - 3, c);
    gfx_putpixel(x + 1, y + 3, c);              gfx_putpixel(x + w - 2, y + 3, c);
    gfx_putpixel(x + 1, y + h - 4, c);          gfx_putpixel(x + w - 2, y + h - 4, c);
    gfx_vline(x, y + 4, h - 8, c);              gfx_vline(x + w - 1, y + 4, h - 8, c);
}

/* ---- interface pieces shared by the programs; each falls back to the classic flat look ---- */
static const u8 ramp_bar[2] = { C_G_FROST1, C_FACE };
static const u8 ramp_sel_[2] = { C_G_SEL, C_G_DEEP };
static const u8 ramp_btn_[2] = { C_LIGHT, C_FACE };
static const u8 ramp_prim[3] = { C_G_LIGHT, C_G_MID, C_G_DEEP };
void gfx_ui_bar(int x, int y, int w, int h)
{
    if (!gfx_glass()) { gfx_rect(x, y, w, h, C_FACE); return; }
    if (g_theme) {                                              /* dark: the frosted colours are light, so keep the dark face and add a quiet line */
        gfx_rect(x, y, w, h, C_FACE);
        if (h > 3) gfx_hline(x, y + h - 1, w, C_SHADOW);
        return;
    }
    gfx_vgrad(x, y, w, h, ramp_bar, 2, 0);
    if (h > 3) gfx_hline(x, y + h - 1, w, C_G_FROST2);
}
void gfx_ui_select(int x, int y, int w, int h)
{
    if (!gfx_glass()) { gfx_rect(x, y, w, h, C_DARK); return; }
    gfx_vgrad(x, y, w, h, ramp_sel_, 2, 0);
    if (h > 3) gfx_hline(x, y, w, C_G_HI);
}
void gfx_ui_button(int x, int y, int w, int h, int primary)
{
    if (gfx_glass()) {
        if (primary) gfx_vgrad(x + 2, y + 2, w - 4, h - 4, ramp_prim, 3, 0);
        else gfx_vgrad(x + 2, y + 2, w - 4, h - 4, ramp_btn_, 2, 0);
    } else gfx_rect(x, y, w, h, C_FACE);
    gfx_bevel(x, y, w, h, 1);
}

void gfx_ui_window(int x, int y, int w, int h)
{
    if (!gfx_glass() || w < 12 || h < 12) { gfx_rect(x, y, w, h, C_FACE); gfx_bevel(x, y, w, h, 1); return; }
    gfx_vgrad(x, y, w, h, ramp_prim, 3, 1);                      /* blue glass frame, the face-coloured body inside it */
    gfx_rbox(x, y, w, h, C_G_EDGE);
    gfx_hline(x + 3, y + 1, w - 6, C_G_HI);
    gfx_rect(x + 4, y + 4, w - 8, h - 8, C_FACE);
}
void gfx_ui_title(int x, int y, int w, int h, int classic)
{
    if (!gfx_glass()) { gfx_rect(x, y, w, h, classic); return; }
    gfx_vgrad(x, y, w, h, ramp_prim, 3, 0);
    gfx_hline(x, y, w, C_G_HI);
}

static void glass_bevel(int x, int y, int w, int h, int raised)
{
    u8 out = raised ? C_G_EDGE : C_G_FROST2;
    u8 tl  = raised ? C_G_HI : C_G_FROST1;
    u8 br  = raised ? C_G_LIGHT : C_G_FROST1;
    if (w < 6 || h < 6) return;
    /* outline with the four corner pixels left out, then a 1-px inner highlight (top-left) and a soft one (bottom-right) */
    gfx_hline(x + 1, y, w - 2, out);            gfx_hline(x + 1, y + h - 1, w - 2, out);
    gfx_vline(x, y + 1, h - 2, out);            gfx_vline(x + w - 1, y + 1, h - 2, out);
    gfx_hline(x + 1, y + 1, w - 2, tl);         gfx_vline(x + 1, y + 2, h - 3, tl);
    gfx_hline(x + 2, y + h - 2, w - 3, br);     gfx_vline(x + w - 2, y + 2, h - 4, br);
}

void gfx_bevel(int x, int y, int w, int h, int raised)
{
    if (gfx_glass()) { glass_bevel(x, y, w, h, raised); return; }
    u8 tl_out = raised ? C_LIGHT  : C_SHADOW;
    u8 br_out = raised ? C_BLACK  : C_LIGHT;
    u8 tl_in  = raised ? C_FACE   : C_DARK;
    u8 br_in  = raised ? C_SHADOW : C_FACE;
    if (g_theme) {                                   /* dark: light edges where the light theme has white, but softer */
        tl_out = raised ? C_SHADOW : C_LIGHT;
        br_out = raised ? C_LIGHT  : C_SHADOW;
        tl_in  = raised ? C_FACE   : C_LIGHT;
        br_in  = raised ? C_FACE   : C_FACE;
    }

    gfx_hline(x, y, w, tl_out);              gfx_vline(x, y, h, tl_out);
    gfx_hline(x, y + h - 1, w, br_out);      gfx_vline(x + w - 1, y, h, br_out);
    gfx_hline(x + 1, y + 1, w - 2, tl_in);   gfx_vline(x + 1, y + 1, h - 2, tl_in);
    gfx_hline(x + 1, y + h - 2, w - 2, br_in);
    gfx_vline(x + w - 2, y + 1, h - 2, br_in);
}
