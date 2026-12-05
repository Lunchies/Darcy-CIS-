#ifndef DCYC_RESET_H
#define DCYC_RESET_H
#include "types.h"
#include "fat16.h"
/* Factory reset ("Forgot password..." on the Log In screen): everything the person saved is erased - every file and folder in the root
 * except the system folder /WALL, and /DARCY.CFG is rewritten as "oobe=pending" only (no account, no user name, no theme...), so the
 * next start is the first-start questions again. Returns 0, or <0 (a FAT error) if something could not be erased. */
int factory_reset(struct fat_vol *v);
#endif
