#ifndef DCYC_RAMDISK_H
#define DCYC_RAMDISK_H
#include "fat16.h"
#define RAMDISK_BASE     0x100000u        /* 1 MB: just above the low memory the kernel lives in */
#define RAMDISK_SECTORS  5120u            /* 2.5 MB: the smallest size that is FAT16 with 512-byte clusters */
#define RAMDISK_KB       (RAMDISK_SECTORS / 2)
void ramdisk_init(struct blockdev *d, void *base, u32 sectors);
#endif
