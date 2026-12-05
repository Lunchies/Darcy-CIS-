#ifndef DCYC_BASIC_H
#define DCYC_BASIC_H
#include "types.h"
/* The Basic interpreter (M36): QBasic-style programs, run straight from the text (nothing is compiled, so a wrong program can only stop itself).
 * Statements: PRINT (? ; , TAB SPC), INPUT, LINE INPUT, LET / assignment, IF..THEN..ELSE (one line and block, ELSEIF), FOR..NEXT (STEP, EXIT FOR),
 *   WHILE..WEND, DO..LOOP (WHILE / UNTIL, EXIT DO), SELECT CASE (a, a TO b, IS > a, ELSE), GOTO, GOSUB..RETURN (line numbers and labels), DIM [SHARED]
 *   (up to 3 dimensions), CONST, SWAP, DATA / READ / RESTORE, SUB / FUNCTION / CALL / DECLARE (arguments by reference, local variables), END, STOP,
 *   CLS, LOCATE, COLOR, BEEP, SLEEP, RANDOMIZE, REM and '.
 * Types: INTEGER % LONG & SINGLE ! DOUBLE # STRING $ ("x AS INTEGER" too). Numbers are decimal floating point made of integers (calcnum.c: 15 digits,
 *   no FPU), so 0.1 + 0.2 is exactly 0.3.
 * Operators: ^ - * / \ MOD + - = <> < > <= >= NOT AND OR XOR.
 * Functions: ABS SGN INT FIX CINT CLNG CSNG CDBL SQR SIN COS TAN ATN EXP LOG RND TIMER LEN LEFT$ RIGHT$ MID$ INSTR UCASE$ LCASE$ LTRIM$ RTRIM$ STR$ VAL
 *   CHR$ ASC SPACE$ STRING$ HEX$ INKEY$ CSRLIN POS UBOUND LBOUND.
 * The program runs in steps (bas_step), so the desktop stays alive: the host gives a budget of statements, the interpreter stops when it is used up,
 * when the program waits for a line (INPUT) or a time (SLEEP), and when it ends. All the memory it needs is one block given to bas_start. */

enum { BS_IDLE = 0, BS_RUN, BS_INPUT, BS_SLEEP, BS_END, BS_ERROR, BS_STOP };

struct bas_io {                                   /* what the program writes on and reads from; the host (the Basic tile) implements it */
    void (*put)(char c);                          /* one character at the cursor: the host handles '\n', wrapping and scrolling */
    void (*cls)(void);
    void (*locate)(int row, int col);             /* 1-based */
    void (*color)(int fg, int bg);                /* QBasic colours 0..15; -1 = leave */
    void (*beep)(void);
    int  (*row)(void);                            /* the cursor, 0-based */
    int  (*col)(void);
    int  (*cols)(void);                           /* the size of the screen in characters */
    int  (*rows)(void);
    unsigned (*ms)(void);                         /* a clock in milliseconds */
    int  (*inkey)(void);                          /* a key waiting (its character), or 0 */
    int  (*poll_break)(void);                     /* 1 = the user wants the program to stop (asked now and then inside a FUNCTION, where the program cannot yield) */
};

u32  bas_mem_needed(void);                        /* bytes of memory the interpreter needs */
/* src must end with a 0 byte (src[len] == 0). mem: bas_mem_needed() bytes, 4-byte aligned. 0 = started, -1 = no room / program too long (bas_error says). */
int  bas_start(const char *src, int len, const struct bas_io *io, void *mem, u32 memsize);
int  bas_step(int budget);                        /* runs up to `budget` statements; returns the state (BS_*) */
int  bas_state(void);
void bas_stop(void);                              /* Break: the program stops (state BS_STOP) */
const char *bas_error(void);                      /* the text of the error ("Syntax error"), "" if none */
int  bas_error_line(void);                        /* 1-based line of the error, 0 if none */
int  bas_input_prompt(char *out, int max);        /* state BS_INPUT: copies the prompt that was printed (for redoing); returns its length */
int  bas_input_is_line(void);                     /* the pending INPUT is LINE INPUT (commas stay in the text) */
void bas_input(const char *line);                 /* state BS_INPUT: answers the INPUT (the host echoed the typing); may stay in BS_INPUT ("Redo from start") */
void bas_seed(unsigned seed);
#endif
