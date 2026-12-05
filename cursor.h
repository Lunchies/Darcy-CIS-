#ifndef DCYC_CURSOR_H
#define DCYC_CURSOR_H
void cursor_move(int x, int y);               /* restore old background, draw at new position */
void cursor_after_repaint(int x, int y);      /* screen was redrawn: draw cursor without restoring */
#endif
