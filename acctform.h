#ifndef DCYC_ACCTFORM_H
#define DCYC_ACCTFORM_H
#include "types.h"
#include "kbd.h"
/* The account form inside the Darsset tile (the Account row): with no account it makes one (password, again, hint - the name is the user name
 * of the computer); with one it offers Change password and Remove account, both asking for the current password first. It takes the keys and
 * clicks while it is open and draws over the whole Darsset client area. */
void acctform_set_seed_fn(u32 (*fn)(void));        /* a changing number for the salt (the timer) */
void acctform_open(void);
int  acctform_active(void);
int  acctform_key(const struct key_event *e);      /* 1 = redraw */
int  acctform_click(int rx, int ry);               /* relative to the client rectangle */
void acctform_draw(int x, int y, int w, int h);
const char *acctform_summary(void);                /* "none", "Ann (password)", "Ann (no password)" for the Account row */
const char *acctform_message(void);                /* the last result ("Account created."...), "" if none; cleared by the next open */
#endif
