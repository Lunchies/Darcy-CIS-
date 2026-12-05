#ifndef DCYC_CALC_H
#define DCYC_CALC_H
#include "types.h"
#include "kbd.h"
/* Calc: the calculator tile, in two modes. Simple: digits, + - * /, sqrt, brackets, +/-, Ans. Scientific: also sin cos tan and their inverses,
 * ln log exp, powers, n!, mod, pi, e and a Deg/Rad switch. Both take a whole expression with the usual precedence (2+3*4 = 14); the result
 * shows when "=" (or Enter) is pressed, a grey preview shows while typing. Keyboard: digits . + - * / ^ ( ) ! %(mod), Enter or = evaluates,
 * Backspace, Delete / Esc clear, M switches the mode, D Deg/Rad; letters spell functions (s c t = sin cos tan, l = ln, g = log, r = sqrt, p = pi, e).
 * The numbers are calcnum.c's decimal floating point (15 digits). The mode and angle unit are remembered through the save hook. */
enum { CALC_SIMPLE = 0, CALC_SCI = 1 };
enum { CR_NONE = 0, CR_REDRAW, CR_RESIZE };           /* what a key / click asks of the caller: nothing, a redraw, a redraw and a tile of the new mode's size */

void calc_reset(void);
int  calc_mode(void);
void calc_set_mode(int mode);                         /* no save call */
int  calc_degrees(void);
void calc_set_degrees(int deg);
void calc_set_save(void (*save)(const char *key, const char *value));   /* called with ("calc","simple"|"sci") and ("calcangle","deg"|"rad") */
const char *calc_mode_name(int mode);
int  calc_mode_from_name(const char *s);              /* -1 if unknown */
void calc_preferred_size(int *w, int *h);             /* the tile size (outer) that shows the current mode well */
int  calc_key(const struct key_event *e);             /* CR_* */
int  calc_click(int rx, int ry, int w, int h);        /* relative to the client rectangle of size w x h; CR_* */
void calc_draw(int x, int y, int w, int h);
/* for tests */
const char *calc_expr(void);
const char *calc_result(void);                        /* the shown result text, "" if none */
const char *calc_error(void);                         /* the error text, "" if none */
#endif
