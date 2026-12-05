#ifndef DCYC_ATA_H
#define DCYC_ATA_H
#include "types.h"

/* IDE / ATA hard disks, PIO mode, polled (interrupts are switched off in the drive).
 * LBA28 when the drive has it, classic CHS otherwise (old 386/486-era drives). 512-byte sectors. */
#define ATA_OK        0
#define ATA_EIO      -1      /* the drive reported an error */
#define ATA_ETIMEOUT -2      /* the drive did not answer in time */
#define ATA_EINVAL   -3      /* sector number beyond the end of the disk */

struct ata_drive {
    u16 base, ctrl;          /* command and control ports of its channel */
    int slave;
    int lba;                 /* 1: LBA28 addressing, 0: CHS */
    u32 sectors;
    u16 cyls, heads, spt;    /* geometry used for CHS addressing */
    char model[41];
    int kind;                /* 0: IDE ports (base/ctrl), 1: SATA through AHCI (base = the port number), 2: USB Mass Storage (base = index in usb.c) */
};

int  ata_init(void);                                            /* look for disks (IDE ports, then AHCI); returns how many */
struct ata_drive *ata_drive(int i);                             /* 0 .. ata_init()-1: primary master, primary slave, secondary master, secondary slave */
int  ata_read(struct ata_drive *d, u32 lba, u8 *buf);           /* one sector */
int  ata_write(struct ata_drive *d, u32 lba, const u8 *buf);    /* one sector, then FLUSH CACHE (so write order really reaches the platters) */
#endif
