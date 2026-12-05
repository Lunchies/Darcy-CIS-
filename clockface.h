#ifndef DCYC_CLOCKFACE_H
#define DCYC_CLOCKFACE_H
#include "types.h"
/* The faces of the Clock program. Five styles; the style belongs to the Clock window (there is only one for now).
 *   digital  HH:MM large, the date under it
 *   analog   a classic dial: 12 ticks, hour and minute hands
 *   text     the time in English words ("quarter past nine"; "just after" / "almost" for the minutes in between)
 *   balls    binary-coded decimal: four columns (tens of hours, hours, tens of minutes, minutes), lit ball = 1
 *   segments HH:MM as the sticks of an old digital clock (seven segments per digit, unlit ones faintly visible), the date under it
 * Nothing moves every second. When the minute (or hour) changes, the new time is shown with a short animation
 * (CLK_ANIM_MS): the minute hand glides, the balls grow and shrink, the text is typed, the changed digits drop in.
 * A tile too small for the chosen style shows the digital one. */
enum { CLK_DIGITAL = 0, CLK_ANALOG, CLK_TEXT, CLK_BALLS, CLK_SEGMENTS, CLK_STYLES };   /* new styles are added at the end: /DARCY.CFG keeps the names */
#define CLK_ANIM_MS 500
#define CLK_STEP_MS 100                                /* redraw interval while an animation runs */

void clockface_set_time(int day, int month, int hour, int min, u32 now_ms);   /* a changed hour / minute starts the animation */
int  clockface_animating(u32 now_ms);                                       /* 1 while the picture still moves (needs redraws) */
void clockface_draw(int style, int x, int y, int w, int h, u32 now_ms);     /* draw into a client rectangle (falls back to digital) */
int  clockface_shown_style(int style, int w, int h);                        /* the style really drawn in a w x h client area */
int  clockface_next(int style);                                             /* the style after this one (wraps) */
const char *clockface_style_name(int style);                                /* "digital", "analog", "text", "balls", "segments" */
int  clockface_style_from_name(const char *name);                           /* CLK_*, or -1 */
void clockface_phrase(char *out, int n, int hour, int min);                 /* "Quarter past nine", "Almost midnight" */
#endif
