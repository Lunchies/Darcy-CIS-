#ifndef DCYC_GAMES_H
#define DCYC_GAMES_H
#include "types.h"
#include "kbd.h"
/* Two small games for the tiles (M27).
 *   TicTacToe: you are X and the computer is O (it starts every second game). Click a square, or press the numpad digits (7 8 9 / 4 5 6 / 1 2 3 as
 *     on the pad), or move with the arrows and press Enter / Space. N starts a new game; the score of the session is kept. The computer wins or blocks
 *     when it can, otherwise takes the centre or a corner, and now and then plays a random square: it can be beaten.
 *   Miner: a small robot digs down a shaft of 9 columns and 400 rows. Dirt is dug at once, stone needs two hits, bedrock at the bottom cannot be dug.
 *     Gold = 1 point, diamond = 2, emerald = 5; the deeper the richer. 999 points win. Arrows / WASD (or a click: the robot goes towards the click)
 *     dig and move, Up goes back only through dug places. N starts a new mine.
 * Both are turn based (no timer). The colours are real colours in true colour mode; in the 256-colour and VGA modes the same pictures use the interface colours. */
enum { GR_NONE = 0, GR_REDRAW, GR_BAD, GR_GOOD, GR_WIN };     /* what a key / click asks of the caller: nothing, a redraw, a redraw + a low buzz (nothing happened), + a beep (ore), + a fanfare */

void game_seed(u32 v);                                     /* mixes v (the timer ticks, at every key and click) into the random numbers */

void ttt_reset(void);                                      /* a new game, the score stays */
int  ttt_key(const struct key_event *e);                   /* GR_* */
int  ttt_click(int rx, int ry, int w, int h);              /* relative to the client rectangle of size w x h */
void ttt_draw(int x, int y, int w, int h);

void miner_reset(void);                                    /* a new mine (a new random seed) */
int  miner_key(const struct key_event *e);
int  miner_click(int rx, int ry, int w, int h);
void miner_draw(int x, int y, int w, int h);

/* for tests */
int  ttt_cell(int i);                                      /* 0 empty, 1 X, 2 O */
int  ttt_status(void);                                     /* 0 playing, 1 you won, 2 the computer won, 3 draw */
void ttt_score(int *wins, int *losses, int *draws);
void miner_start(u32 seed);                                /* a new mine from this seed */
int  miner_score(void);
int  miner_x(void);
int  miner_y(void);
int  miner_won(void);
int  miner_kind(int x, int y);                             /* 0 air, 1 tunnel, 2 dirt, 3 stone, 4 gold, 5 diamond, 6 emerald, 7 bedrock */
enum { MK_AIR = 0, MK_TUNNEL, MK_DIRT, MK_STONE, MK_GOLD, MK_DIAMOND, MK_EMERALD, MK_BEDROCK };
enum { MINER_W = 9, MINER_DEPTH = 400, MINER_GOAL = 999 };
int  miner_move(int dx, int dy);                           /* one step / dig towards (dx,dy): GR_* */
#endif
