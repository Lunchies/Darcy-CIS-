#ifndef DCYC_RECOVERY_H
#define DCYC_RECOVERY_H
#include "types.h"
#include "kbd.h"
/* The boot manager and the recovery mode (M33), drawn like the setup screen of an old PC BIOS (kernel/textgrid.c): blue screen, grey title and key bars,
 * double frames, a red selection bar. Nothing here touches the machine: kmain.c gives the screens their data and carries out what they ask for.
 *
 * The boot manager is the choice before the system starts: Load into Darcy! / Go into recovery / Shut Down / Reboot. A countdown starts the system
 * by itself (unattended boots still work); any key stops it.
 * The recovery mode: System Information, Boot Log, Disk and File System, Boot Options, Safe Video Mode, Factory Reset, Exit. */

#define REC_LW       76          /* characters in a line of a page */
#define REC_MAXLINES 96

/* ---------- the boot manager ---------- */
enum { BM_NONE = -1, BM_BOOT = 0, BM_RECOVERY, BM_SHUTDOWN, BM_REBOOT };
void bootmenu_start(u32 now, int seconds, const char *info1, const char *info2, const char *warning);   /* seconds 0 = no countdown; info lines and warning may be 0 */
int  bootmenu_key(const struct key_event *ev, u32 now);        /* BM_NONE, or what was chosen */
int  bootmenu_tick(u32 now);                                   /* the countdown: BM_BOOT when it runs out, else BM_NONE */
int  bootmenu_dirty(void);                                     /* 1 once after something changed on the screen */
void bootmenu_draw(void);
int  bootmenu_selected(void);
int  bootmenu_counting(void);                                  /* 1 while the countdown runs */
int  bootmenu_seconds_left(void);

/* ---------- the recovery mode ---------- */
enum { RP_INFO, RP_LOG, RP_DISK };                              /* the text pages */
enum { RO_MENU, RO_TIMEOUT, RO_LOG, RO_COUNT };                 /* the boot options */
struct rec_env {
    int  (*page_lines)(int page, char lines[][REC_LW + 1], int max);   /* fills the lines of a page (RP_*), returns how many */
    int  (*opt_get)(int opt);                  /* RO_MENU 0/1, RO_TIMEOUT seconds (0 = wait for a key), RO_LOG 0/1 */
    int  (*opt_set)(int opt, int val);         /* 0 = saved, < 0 = not saved (no disk) */
    int  (*video_safe_available)(void);        /* 1 if the screen size can be changed from here */
    int  (*video_safe)(void);                  /* ask for 640x480 at the next start; 1 = saved */
    int  (*disk_present)(void);                /* 1 if there is a real disk to erase */
    int  (*factory_reset)(void);               /* 0 = done, < 0 = failed */
};
enum { REC_NONE = 0, REC_EXIT, REC_REBOOT };
void recovery_start(const struct rec_env *env);
int  recovery_key(const struct key_event *ev);                 /* REC_EXIT: back to the boot manager; REC_REBOOT: restart now */
int  recovery_dirty(void);
void recovery_draw(void);
int  recovery_state(void);                                     /* for the tests: RS_* */
enum { RS_MAIN, RS_PAGE, RS_OPTIONS, RS_VIDEO, RS_RESET, RS_MSG };

/* a full-screen message (power off failed, ...): title bar, a framed text, a key bar */
void bios_message(const char *title, const char *line1, const char *line2, const char *hint);
#endif
