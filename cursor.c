#include "cursor.h"
#include "gfx.h"

#define CW 12
#define CH 19

/* '#' black outline, '.' white fill, ' ' transparent. Hot spot = top-left pixel. */
static const char *const shape[CH] = {
    "#           ",
    "##          ",
    "#.#         ",
    "#..#        ",
    "#...#       ",
    "#....#      ",
    "#.....#     ",
    "#......#    ",
    "#.......#   ",
    "#........#  ",
    "#.....#####",
    "#..#..#     ",
    "#.# #..#    ",
    "##  #..#    ",
    "#    #..#   ",
    "     #..#   ",
    "      #..#  ",
    "      #..#  ",
    "       ##   ",
};

static u32 under[CW * CH];                  /* what is under the pointer: indices, or real pixels in true colour (gfx_raw_*) */
static int cx, cy, shown;

static void save(void)
{
    for (int j = 0; j < CH; j++)
        for (int i = 0; i < CW; i++)
            under[j * CW + i] = gfx_raw_get(cx + i, cy + j);
}

static void restore(void)
{
    for (int j = 0; j < CH; j++)
        for (int i = 0; i < CW; i++)
            gfx_raw_put(cx + i, cy + j, under[j * CW + i]);
}

static void draw(void)
{
    for (int j = 0; j < CH; j++)
        for (int i = 0; i < CW && shape[j][i]; i++) {
            char c = shape[j][i];
            if (c == '#') gfx_putpixel(cx + i, cy + j, C_BLACK);
            else if (c == '.') gfx_putpixel(cx + i, cy + j, C_LIGHT);
        }
}

void cursor_move(int x, int y)
{
    if (shown) restore();
    cx = x; cy = y;
    save(); draw();
    shown = 1;
}

void cursor_after_repaint(int x, int y)
{
    cx = x; cy = y;
    save(); draw();
    shown = 1;
}
