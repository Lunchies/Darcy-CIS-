#ifndef DCYC_AHCI_H
#define DCYC_AHCI_H
#include "types.h"
/* SATA through AHCI (the usual mode of a laptop BIOS when it is not set to "IDE / Compatibility"): polled, one command at a time,
 * DMA through a small buffer in low memory, one sector per command. Only used for the disks ata.c hands us. */
struct ata_drive;
int  ahci_find(struct ata_drive *out, int max);                         /* look for the controller and its disks; fills out[0..n-1]; returns n */
int  ahci_rw(struct ata_drive *d, u32 lba, u8 *buf, int write);         /* ATA_OK or an ATA_E* code */
#endif
