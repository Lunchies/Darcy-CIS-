#ifndef DCYC_ACCOUNT_H
#define DCYC_ACCOUNT_H
#include "types.h"
/* The one account of this computer (the Log In screen, login.c). It lives in /DARCY.CFG:
 *   account=on   user=<name>   pwsalt=<16 hex>   pwhash=<32 hex>   hint=<text>
 * The password is never stored: pwhash = the first 16 bytes of SHA-256 applied 2000 times to salt + name + password. No pwhash = an account
 * without a password (Log In just needs OK). This is a door lock, not a safe: the files themselves are not encrypted. */
#define ACCT_PW_MAX   16
#define ACCT_HINT_MAX 30
int  account_exists(void);
int  account_has_password(void);
const char *account_name(void);                                     /* the user name of the account ("" if none) */
int  account_create(const char *user, const char *pw, const char *hint, u32 seed);   /* 0 = saved; <0 no disk. Empty pw = no password */
int  account_check(const char *user, const char *pw);               /* 1 = this name (any case) and password open it */
int  account_hint(char *out, int n);                                /* 1 if there is a hint */
int  account_change(const char *old_pw, const char *new_pw, const char *hint, u32 seed);   /* 0 ok, 1 wrong password, <0 no disk */
int  account_remove(const char *pw);                                /* 0 ok, 1 wrong password, <0 no disk */
void account_hash(const char *salt, const char *user, const char *pw, char out[33]);   /* exposed for tests */
#endif
