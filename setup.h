#ifndef DCYC_SETUP_H
#define DCYC_SETUP_H
#include "types.h"
#include "kbd.h"
#include "fat16.h"
#include "pack.h"

/* The installer's full-screen program (the live "Install darcy!" experience). It owns the screen until the person picks "Try" or restarts.
 * Screens: hello (greetings, Install / Try) -> disks -> "type DARCY" confirmation -> installing (progress, quips) -> done (confetti) or a failure.
 * Everything that touches hardware comes in through setup_start, so the host tests drive it with RAM disks. */
struct setup_disk {
    char model[41];
    u32  sectors;
    int  is_installer;          /* the disk darcy! is running from: never offered as a target */
    struct blockdev dev;
};

enum { SA_NONE = 0, SA_TRY, SA_RESTART };                      /* what kmain must do after a call */
enum { SU_HELLO, SU_DISKS, SU_CONFIRM, SU_INSTALL, SU_DONE, SU_FAIL };
enum { SS_MOVE, SS_PICK, SS_BAD, SS_GO, SS_DONE };            /* sounds asked for through the hook */

void setup_start(const struct pack *pack, struct setup_disk *disks, int ndisks, u32 serial, void (*sound)(int));
int  setup_key(const struct key_event *e);
int  setup_click(int x, int y);
int  setup_tick(u32 ticks);                 /* call often: animation, and the installation work itself */
void setup_draw(void);                      /* one whole frame (the caller brackets it with gfx_frame_begin/end) */
int  setup_screen(void);                    /* SU_* */
int  setup_selected(void);                  /* index of the chosen disk */
int  setup_wants_frame(void);               /* 1 when something moved since the last draw */
#endif
