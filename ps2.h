#ifndef DCYC_PS2_H
#define DCYC_PS2_H
void ps2_init(void);      /* enables the PS/2 mouse (if present) */
void ps2_service(void);   /* drain pending bytes: keyboard -> kbd_feed, mouse -> mouse_feed */
#endif
