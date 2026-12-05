#ifndef DCYC_CONFIG_H
#define DCYC_CONFIG_H
#include "types.h"
/* /DARCY.CFG: "key=value" lines. Keys in use: wallpaper, wallmode (wallstore.c), oobe (pending / done), user, computer (first-start questions).
 * Unknown keys are kept when a key is changed. At most CFG_MAX bytes. */
#define CFG_FILE "/DARCY.CFG"
#define CFG_MAX  480
#define CFG_VAL  40

/* on a text in memory (testable without a disk) */
int cfg_text_get(const char *text, int len, const char *key, char *out, int n);      /* 1 = found; out is NUL terminated, trailing blanks cut */
int cfg_text_set(char *text, int len, int cap, const char *key, const char *val);    /* new length, or -1 if it does not fit; val 0 removes the key */

/* on the disk */
int cfg_get(const char *key, char *out, int n);        /* 1 = found */
int cfg_set(const char *key, const char *val);         /* 0 = saved; <0 = no disk to save on (a RAM disk forgets) or the write failed */
#endif
