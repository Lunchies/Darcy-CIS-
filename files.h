#ifndef DCYC_FILES_H
#define DCYC_FILES_H
#include "types.h"
#include "kbd.h"
#include "fat16.h"
/* The Files tile (M34): the current folder as a grid of squares. Every item is a square picture (a folder, a text, a picture, any other file), its
 * name under it and, one line lower, its format (TXT file, PNG file, Folder). A click selects, a second click on the same item (or Enter) opens it:
 * a folder is entered, a text goes to Notes, a picture to the viewer. Ctrl+C or the Copy button remembers the selected file, Ctrl+V or the Paste
 * button puts a copy of it into the folder that is open (into any folder: go there and paste); when the name is taken the copy gets a new one
 * (NOTE.TXT -> NOTE~1.TXT). Folders cannot be copied yet. Keys: arrows, Home/End, PgUp/PgDn, Enter, Backspace (one level up), F5 (read again). */
void files_set_open_cb(void (*cb)(const char *text, int len, const char *path, int truncated));   /* the (cleaned) text of an opened file, its full path, 1 if it was longer than 8192 */
void files_set_image_cb(void (*cb)(const char *path));            /* a .PNG / .JPG was opened: its full path (instead of the text open callback) */
void files_refresh(void);                                        /* re-read the current folder (the selection stays on the same name if it is still there) */
void files_draw(int x, int y, int w, int h);                     /* draw into the tile's client rectangle */
int  files_click(int rx, int ry, u32 now_ms);                    /* click relative to that rectangle; 1 = redraw needed. now_ms: for the double click */
int  files_key(const struct key_event *ev);                      /* 1 = redraw needed */
const char *files_path(void);

int  files_copy(void);                                           /* remember the selected file; 1 = done (a folder or no selection: 0, and the message says why) */
int  files_paste(void);                                          /* copy it into the open folder; 1 = done, 0 = the message says why */
int  files_can_paste(void);                                      /* 1 if something was copied */
const char *files_message(void);                                 /* the last thing the tile told the person (bottom line), "" if nothing */

/* the list, for the tests */
int  files_count(void);
const struct fat_info *files_entry(int i);
int  files_selected(void);                                       /* index or -1 */
void files_select(int i);
#endif
