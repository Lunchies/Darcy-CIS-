#include "programs.h"
#include "tiles.h"

static const struct program table[] = {
    { "Calc",    184, 192, 0, PG_BASIC },
    { "Notes",  144,  96, 0, PG_BASIC },
    { "Files",   248, 200, 0, PG_SYSTEM },
    { "dcysh",  288, 192, 0, PG_SYSTEM },
    { "Clock",   96,  96, 0, PG_BASIC },
    { "Pictures", 240, 192, 0, PG_BASIC },
    { "Pcodixed", 360, 280, 0, PG_BASIC },
    { "TicTacToe", 168, 192, 0, PG_GAMES },
    { "Miner",  232, 288, 0, PG_GAMES },
    { "Darsset", 288, 208, 1, PG_SYSTEM },
};
#define NPROG ((int)(sizeof table / sizeof table[0]))

static const char *const group_names[PG_COUNT] = { "Games", "System Programs", "Basic Programs" };
int program_group_count(void) { return PG_COUNT; }
const char *program_group_name(int g) { return (g >= 0 && g < PG_COUNT) ? group_names[g] : ""; }
int program_group_member(int g, int k)
{
    if (g < 0 || g >= PG_COUNT || k < 0) return -1;
    for (int i = 0; i < NPROG; i++) if (!table[i].hidden && table[i].group == g && k-- == 0) return i;
    return -1;
}
int program_group_size(int g) { int c = 0; while (program_group_member(g, c) >= 0) c++; return c; }

int programs_count(void) { return NPROG; }
const struct program *program_get(int i) { return (i >= 0 && i < NPROG) ? &table[i] : 0; }

static char lower(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c; }

/* compare ignoring case and a trailing '!' */
static int same_name(const char *a, const char *b)
{
    int la = 0, lb = 0;
    while (a[la]) la++;
    while (b[lb]) lb++;
    if (la && a[la - 1] == '!') la--;
    if (lb && b[lb - 1] == '!') lb--;
    if (la != lb || la == 0) return 0;
    for (int i = 0; i < la; i++) if (lower(a[i]) != lower(b[i])) return 0;
    return 1;
}

int program_find(const char *name)
{
    for (int i = 0; i < NPROG; i++) if (same_name(name, table[i].title)) return i;
    return -1;
}

int program_is_open(int i) { return i >= 0 && i < NPROG && tiles_find(table[i].title) >= 0; }

int program_open(int i, int nx, int ny)
{
    if (i < 0 || i >= NPROG) return -1;
    int idx = tiles_find(table[i].title);
    if (idx >= 0) { tiles_set_focus(idx); return 0; }
    idx = tiles_open_at(table[i].title, table[i].w, table[i].h, nx, ny);
    if (idx < 0) return -1;
    tiles_set_focus(idx);
    return 1;
}

int program_close(int i)
{
    if (i < 0 || i >= NPROG) return 0;
    int idx = tiles_find(table[i].title);
    if (idx < 0) return 0;
    tiles_close(idx);
    return 1;
}
