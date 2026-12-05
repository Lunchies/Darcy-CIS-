#ifndef DCYC_SPEAKER_H
#define DCYC_SPEAKER_H
#include "types.h"

/* PC speaker: PIT channel 2 makes the tone, port 0x61 bits 0-1 connect it to the speaker.
 * Notes are played in the background: speaker_tick() is called by the 100 Hz timer IRQ. */
struct note { u16 hz; u16 ms; };           /* hz = 0 is a rest */

void speaker_init(void);                   /* silence, sound on */
void speaker_play(const struct note *seq, int n);   /* replaces whatever is playing (max 16 notes) */
void speaker_beep(u16 hz, u16 ms);
void speaker_stop(void);
int  speaker_busy(void);                   /* 1 while a sequence is still playing */
void speaker_set_muted(int muted);
int  speaker_muted(void);
void speaker_tick(void);                   /* from the timer IRQ, TIMER_HZ times per second */

/* A sound card can take over the playing (M32: the Sound Blaster 16): when a backend is set, speaker_play / speaker_beep / sound_play give the notes to
 * it first; if its play() answers 0 (no buffer, no card) the PC speaker plays them as before. Mute, stop and busy go to both. */
struct sound_backend { int (*play)(const struct note *seq, int n); void (*stop)(void); int (*busy)(void); };
void speaker_set_backend(const struct sound_backend *b);      /* 0 = back to the PC speaker only */

/* the sounds of the system */
enum { SND_STARTUP, SND_WARNING, SND_LOCKED, SND_SHUTDOWN, SND_UNMUTE };
void sound_play(int id);
#endif
