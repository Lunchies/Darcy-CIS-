#ifndef DCYC_DESKTOP_H
#define DCYC_DESKTOP_H
#include "kbd.h"

/* The whole screen is the desktop: no grid, no sidebar, no taskbar. Everything else is reached from the
 * right-click list (programs, Turn Off, Reboot). The clock is an ordinary program ("Clock"). */

void desktop_draw(void);
void desktop_set_clock(int day, int month, int hour, int min);
void desktop_set_now(unsigned ms);              /* the time base of the clock animations (kmain gives it before drawing) */
int  desktop_clock_style(void);                 /* CLK_DIGITAL..CLK_BALLS (clockface.h) of the Clock window */
void desktop_set_clock_style(int style);
int  desktop_clock_animating(void);             /* 1 while the face moves: redraw every CLK_STEP_MS */

/* Right-click menu (an empty spot, or F10): the header "Darcy!", the groups Games / System Programs / Basic Programs (each opens a submenu of its
 * programs, kernel/programs.c), a separator, Darsset (opens Darsset), a separator, Turn Off, Reboot. Main rows: 0..group_count-1 are the groups,
 * then setup_item, turn_off_item, reboot_item. */
void desktop_ctx_open(int x, int y);
int  desktop_ctx_is_open(void);
void desktop_ctx_close(void);
void desktop_ctx_move(int dir);               /* -1 up, +1 down in the main list (wraps; closes a submenu) */
int  desktop_ctx_selected(void);              /* the selected main row */
void desktop_ctx_select(int index);
int  desktop_hit_ctx_item(int x, int y);      /* main row under (x,y) or -1 (the header is not a row) */
int  desktop_hit_ctx_sub(int x, int y);       /* row of the open submenu under (x,y) or -1 */
int  desktop_ctx_hit_panel(int x, int y);     /* 1 on the menu or its submenu at all (header and gaps too) */
int  desktop_ctx_count(void);                 /* main rows: groups + 3 */
int  desktop_ctx_group_count(void);
int  desktop_ctx_sub(void);                   /* the group whose submenu is open, -1 none */
int  desktop_ctx_sub_selected(void);          /* the selected row in it */
int  desktop_ctx_sub_program(void);           /* program index of that row, -1 if none */
void desktop_ctx_open_sub(int group);         /* select the group and open its submenu (first row selected) */
void desktop_ctx_close_sub(void);
void desktop_ctx_sub_move(int dir);           /* in the submenu, wraps */
int  desktop_ctx_hover(int x, int y, unsigned now_ms);   /* the pointer is at (x,y): select / open; another main row while a submenu is open waits 250 ms. 1 = redraw */
int  desktop_ctx_tick(unsigned now_ms);       /* finishes that wait; call every pass of the main loop. 1 = redraw */
int  desktop_ctx_setup_item(void);
int  desktop_ctx_turn_off_item(void);
int  desktop_ctx_reboot_item(void);
void desktop_ctx_point(int *x, int *y);       /* where the list was opened (a new tile opens near it) */

/* Program menu (right-click on a program, or F9 for the focused one): the program's name on top, then these items. */
enum { PCTX_MOVE = 0, PCTX_SIZE, PCTX_RESET, PCTX_CLOSE, PCTX_N,
       PCTX_SAVEAS = PCTX_N, PCTX_CLEAN, PCTX_NEW,      /* these three only in the Notes menu, above the standard items */
       PCTX_FULL, PCTX_MAX };                       /* Full Screen ("Exit Full Screen" while it is on): between Reset Size and Close Program */
void desktop_pctx_open(int tile, int x, int y);
int  desktop_pctx_is_open(void);
void desktop_pctx_close(void);
int  desktop_pctx_tile(void);                 /* tile index the menu belongs to */
void desktop_pctx_move(int dir);              /* -1 up, +1 down (wraps) */
int  desktop_pctx_selected(void);             /* PCTX_* */
void desktop_pctx_select(int item);
int  desktop_hit_pctx_item(int x, int y);     /* PCTX_* under (x,y) or -1 (the name header is not an item) */

/* Full screen (M26, F11 or the program menu): one program fills the whole screen, nothing else is drawn. The tile keeps its place
 * and size underneath, so leaving full screen puts everything back exactly as it was. */
int  desktop_fullscreen_tile(void);           /* tile index of the full-screen program, or -1 */
void desktop_fullscreen_toggle(int tile);     /* on for `tile` (or off when it is the full-screen one; another full-screen program is replaced) */
void desktop_fullscreen_exit(void);

void desktop_notes_set(const char *text, int len);         /* replace the Notes text (an opened file) */
int  desktop_notes_get(char *dst, int max);                 /* copy the Notes text out; returns its length */
void desktop_set_view(const char *title, void (*draw)(int x, int y, int w, int h));   /* what a tile shows (Files, dcysh) */
void desktop_tile_client(int idx, int *x, int *y, int *w, int *h);       /* client rectangle of tile idx, in pixels */
int  desktop_notes_key(const struct key_event *e);   /* typed text goes to the Notes tile; 1 = changed */
/* A message box in the middle of the screen, over everything (a new screen size must be confirmed in it, or the old one comes back).
 * DLG_CONFIRM: two buttons, 1 = Keep, 2 = Revert, and "Reverting in N s" under the text (secs); DLG_INFO: one button, 1 = OK. */
enum { DLG_NONE = 0, DLG_CONFIRM, DLG_INFO };
void desktop_dialog(int kind, const char *line1, const char *line2, int secs);
void desktop_dialog_secs(int secs);
void desktop_dialog_close(void);
int  desktop_dialog_kind(void);
int  desktop_dialog_hit(int x, int y);               /* 1 = left button (Keep / OK), 2 = right button (Revert), 0 = elsewhere */
void desktop_safe_screen(void);                      /* "It is now safe to turn off your computer" */
#endif
