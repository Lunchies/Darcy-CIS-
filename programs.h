#ifndef DCYC_PROGRAMS_H
#define DCYC_PROGRAMS_H
/* The programs a tile can show. One table: the Menu, the right-click list and dcysh all read it. */
enum { PG_GAMES = 0, PG_SYSTEM, PG_BASIC, PG_COUNT };       /* the groups of the right-click menu, in the order shown */
struct program { const char *title; int w, h; int hidden; int group; };   /* title = tile title = name; w x h = default size in pixels;
                                                                  hidden = not in the right-click list (Darsset: it has its own item) */

int  program_group_count(void);                       /* PG_COUNT */
const char *program_group_name(int g);                /* "Games", "System Programs", "Basic Programs" ("" if out of range) */
int  program_group_size(int g);                       /* listed (not hidden) programs of the group */
int  program_group_member(int g, int k);              /* program index of the k-th listed program of group g (table order), -1 if none */
int  programs_count(void);
const struct program *program_get(int i);
int  program_find(const char *name);                  /* case-insensitive, a trailing "!" is ignored; -1 if unknown */
int  program_is_open(int i);
int  program_open(int i, int near_x, int near_y);   /* 1 opened (and focused) with its top-left corner as near (near_x,near_y) as a free place allows,
                                                          0 already open (focused), -1 no room */
int  program_close(int i);                            /* 1 closed, 0 it was not open */
#endif
