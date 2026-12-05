#ifndef DCYC_SB16_H
#define DCYC_SB16_H
#include "types.h"
#include "speaker.h"            /* struct note, struct sound_backend */

/* Sound Blaster 16 (M32). The card is an ISA device: the DSP sits at port 0x220/0x240/0x260/0x280, the sound goes out through the 16-bit DMA channel
 * (5, 6 or 7: the 8237 in the slave controller) and the card says "done" with an IRQ (2, 5, 7 or 10). The system sounds are the same note lists the PC
 * speaker plays: sb16_render turns them into 22050 Hz mono 16-bit samples (sine, with a short fade in and out so nothing clicks), sb16_play puts them
 * in the DMA buffer and starts one single-cycle transfer. Without a card (or without a buffer) nothing here is active and the PC speaker plays as before.
 *
 * The buffer must be reachable by ISA DMA: below 16 MB and aligned to 128 KB (a 16-bit transfer must not cross a 128 KB line). kmain finds such a place. */

#define SB16_RATE        22050u
#define SB16_BUF_BYTES   0x20000u              /* 128 KB: 65536 samples, 2.97 seconds */
#define SB16_VOLUME_DEF  80                    /* percent */

struct sb16_info { u16 base; u8 irq, dma16, major, minor; };

int  sb16_probe(void);                                 /* looks for a card at the usual ports; 1 = found (the DSP is reset and its version is >= 4: a SB16) */
int  sb16_found(void);                                 /* the last probe found a card */
const struct sb16_info *sb16_info(void);               /* what the probe found (valid after a successful probe) */
int  sb16_set_buffer(u32 phys, u32 bytes);             /* the DMA buffer; 1 = taken (aligned, below 16 MB, big enough), 0 = refused. Needed before sb16_play. */
int  sb16_ready(void);                                 /* a card is there and has a buffer */
int  sb16_play(const struct note *seq, int n);         /* renders and starts; 1 = started, 0 = not (the caller can use the speaker) */
void sb16_stop(void);
int  sb16_busy(void);                                  /* 1 while the card is playing */
void sb16_set_volume(int percent);                     /* 0..100: master and voice of the mixer */
int  sb16_volume(void);
void sb16_irq(void);                                   /* the card's interrupt (irq_install(sb16_info()->irq, sb16_irq)): acknowledges the card */

/* the pure part, for the tests: notes -> samples. Returns the number of samples written (at most max). */
u32  sb16_render(const struct note *seq, int n, s16 *out, u32 max);

extern const struct sound_backend sb16_backend;        /* what speaker_set_backend takes */
#endif
