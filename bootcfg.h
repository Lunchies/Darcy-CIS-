#ifndef DCYC_BOOTCFG_H
#define DCYC_BOOTCFG_H
#include "types.h"

/* The boot settings sector: ONE raw sector of the boot disk at BOOTCFG_LBA (inside the gap before the FAT16 partition, which starts at
 * 2048), read by stage2 BEFORE the kernel exists, so it cannot live in a file. It says which screen mode stage2 should set.
 *   0  "DRES"            4  width (16 bits)   6  height (16 bits)   8  state (8 bits)   10  check = width + height + state + 0xD5 (16 bits)
 * state: BC_CONFIRMED: use width x height.  BC_TRIAL: use it ONCE: stage2 first writes BC_TRIED, then tries the mode, and the kernel asks
 * the user "Keep this?". BC_TRIED: the last trial was never confirmed (the screen stayed black, the power was cut...): stage2 ignores the
 * size and uses 640x480, and the kernel cleans the sector up. 640x480 is the safe mode: it is what stage2 always falls back to. */
#define BOOTCFG_LBA 2040
enum { BC_CONFIRMED = 0, BC_TRIAL = 1, BC_TRIED = 2 };

/* what stage2 reports in the boot info (flags) */
#define BF_TRIAL       1     /* the screen mode is a trial: ask the user */
#define BF_REVERTED    2     /* the last trial was never confirmed: stage2 used 640x480 */
#define BF_UNSUPPORTED 4     /* the wanted mode does not exist on this video card: stage2 used 640x480 */
#define BF_UEFI        8     /* started by the UEFI loader (uefi/loader.c), not by stage 1/2: the screen comes from the firmware (GOP, true colour, no mode change), no BIOS ever ran */

/* colour depth, byte 9 of the sector (stage2 reads it): BD_AUTO true colour (32 bits) where the card and the RAM allow it, BD_TRUE asked for
 * whatever the RAM (a trial, like a new size: if it is never confirmed stage2 goes back to 256 colours), BD_256 256 colours. The check word
 * includes it; an old sector has 0 = BD_AUTO there. */
enum { BD_AUTO = 0, BD_TRUE = 1, BD_256 = 2 };
struct bootcfg { int w, h, state, depth; };
int  bootcfg_parse(const u8 *sector, struct bootcfg *c);        /* 1 = a valid sector */
void bootcfg_build(u8 *sector, int w, int h, int state);        /* depth BD_AUTO */
void bootcfg_build_d(u8 *sector, int w, int h, int state, int depth);

/* The screens Darsset offers (VBE, 8 bits): 640x480, 800x600, 1024x768. */
int  bootcfg_mode_count(void);
int  bootcfg_mode_w(int i);
int  bootcfg_mode_h(int i);
int  bootcfg_mode_find(int w, int h);                            /* index or -1 */
void bootcfg_init(u32 ext_kb);                                   /* RAM above 1 MB: a mode whose back buffer would not fit is not offered */
int  bootcfg_mode_ok(int i);                                     /* 1 if the mode may be chosen (enough RAM) */
void bootcfg_set_uefi(int on);                                   /* UEFI boot: the screen size cannot be changed from here (the firmware owns the mode) */
int  bootcfg_available(void);                                    /* 1 if the resolution can be changed here: VBE mode, a real IDE disk with the settings sector */
int  bootcfg_current(void);                                      /* index of the mode in use, -1 if it is not in the list */
int  bootcfg_next(void);                                         /* index of the mode that the next boot will use (= current if nothing is pending) */
int  bootcfg_depth_next(void);                                    /* BD_*: what the next boot will use (BD_AUTO if nothing is saved) */
int  bootcfg_depth_boot(void);                                    /* BD_*: what this boot was asked for */
int  bootcfg_depth_request(int depth);                            /* ask for a depth at the next boot; 1 = saved */
int  bootcfg_request(int mode);                                  /* ask for a mode at the next boot; 1 = saved */

enum { BE_NONE = 0, BE_TRIAL, BE_REVERTED, BE_UNSUPPORTED };
int  bootcfg_boot(u32 flags);                                    /* at start: what happened at this boot (cleans the sector up); BE_* */
int  bootcfg_keep(void);                                         /* the trial screen is accepted: 1 = saved */
int  bootcfg_reject(void);                                       /* go back to 640x480 (then the caller reboots): 1 = saved */
#endif
