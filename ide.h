#ifndef DCYC_IDE_H
#define DCYC_IDE_H
#include "types.h"
#include "kbd.h"
/* Pcodixed (M36): a small offline IDE for QBasic programs, run by the interpreter in basic.c. It is driven by COMMANDS typed on the command line at
 * the bottom, not by buttons:
 *   new            a new program (asks to repeat the command when the old one is not saved)
 *   open NAME      open NAME.BAS from the folder Files shows            open  (alone) / dir   list the programs of that folder
 *   save           save under the current name                          save as NAME  (or save NAME)   save under another name
 *   run            run the program (F5); Esc or Ctrl+C stops it         edit   write code (Esc does the same)
 *   clear          clear the output                                     help   the list of commands          exit   close Pcodixed
 * Two places take the keyboard: the command line (the first one, Esc switches) and the code. The output of a running program fills the lower part of
 * the window (the screen of a program: PRINT, INPUT, LOCATE, COLOR, CLS); a program's error is shown with its line highlighted in the code.
 * The program text is at most IDE_MAX characters and 700 lines. The memory (text, output, interpreter) comes from the kernel heap the first time it is used. */
#define IDE_MAX 8000

struct ide_io {
    int  (*read)(const char *path, char *buf, int max);              /* bytes read, -1 = no such file */
    int  (*write)(const char *path, const char *data, int len);      /* 0 = saved */
    int  (*exists)(const char *path);
    const char *(*folder)(void);                                      /* the folder Files shows: "/" or "/DOCS" */
    int  (*list)(const char *folder, int index, char *name, int max); /* the index-th file name of the folder (8.3, no folders); 0 = no more */
    void (*saved)(void);                                              /* a file was written (Files refreshes) */
    void (*sound)(int ok);                                            /* 1 = done / a beep for the program, 0 = refused */
    void (*close)(void);                                              /* the exit command */
    int  (*break_pressed)(void);                                      /* a program stuck inside a FUNCTION asks: did the user press Esc / Ctrl+C? */
};
enum { IDE_CMD = 0, IDE_EDIT = 1 };

void ide_set_io(const struct ide_io *io);
int  ide_key(const struct key_event *e);                   /* 1 = redraw */
int  ide_click(int rx, int ry);                            /* relative to the client rectangle; 1 = redraw */
void ide_draw(int x, int y, int w, int h, int focused);
int  ide_tick(unsigned now_ms);                            /* steps the running program; 1 = redraw (rate limited) */
int  ide_running(void);                                    /* a program is running (not waiting): the main loop must not sleep */
int  ide_active(void);                                     /* a program is running, waiting for input or sleeping */
void ide_abort(void);                                      /* the window was closed: stop the program */
int  ide_blink_changed(unsigned now_ms);                   /* the caret should be redrawn */
void ide_set_now(unsigned ms);
void ide_open_text(const char *text, int len, const char *file);   /* a .BAS file opened from Files: becomes the program */
int  ide_command(const char *line);                        /* runs one command line as if typed; 1 = redraw */
int  ide_make_name(const char *in, char *out);             /* "hello" -> "HELLO.BAS"; 1 = a usable name */
/* for tests */
int  ide_mode(void);
const char *ide_text(void);
int  ide_text_len(void);
int  ide_dirty(void);
const char *ide_path(void);
const char *ide_message(void);
int  ide_error_line(void);
int  ide_out_cols(void);
int  ide_out_rows(void);
void ide_out_row(int r, char *dst, int max);              /* the characters of an output row */
int  ide_output_shown(void);
void ide_set_text(const char *text, int len);
#endif
