#ifndef DCYC_INSTALL_H
#define DCYC_INSTALL_H
#include "types.h"
#include "fat16.h"
#include "pack.h"
#include "gpt.h"

/* The installer engine: puts darcy! on a whole disk. It works in small steps (install_step) so the setup screen can draw a
 * progress bar and react to the mouse between them. The boot sector is written LAST: a disk whose installation was cut short
 * (power loss, unplugged) either still boots what it had before, or does not boot at all, but never boots half a system.
 * Disk layout (same as tools/mkimage.sh): MBR (LBA 0), kernel from LBA 1, the boot settings sector at LBA 2040,
 * one FAT16 partition from LBA 2048.
 * UEFI mode (install_set_uefi(1), when the UEFI loader started us): a GPT disk instead. Protective MBR, header at LBA 1, entries
 * at LBA 2-33, ONE EFI System Partition (FAT16, from LBA 2048, up to the sector before the backup table) that holds the loaders
 * \\EFI\\BOOT\\BOOTX64.EFI / BOOTIA32.EFI and the system as the file \\DARCY\\KERNEL.BIN. No boot sector and no raw kernel:
 * the firmware reads the file system. The tables are written LAST, so a half installed disk is not a GPT disk at all. */
#define MBR_SECTORS_OFF   436      /* u16: kernel sector count (boot/stage1.S, sectors_var) */
#define MBR_SIG_OFF       440      /* u32: disk signature */
#define MBR_PART_OFF      446      /* the partition entry */
#define INST_PART_LBA     2048u
#define INST_PART_MAX     8000000u /* about 3.8 GB: the most FAT16 can use */
#define INST_MIN_SECTORS  16384u   /* 8 MB: smaller disks are refused */

enum { INS_START, INS_KERNEL, INS_CLEAR, INS_FORMAT, INS_TREE, INS_KFILE, INS_CONFIG, INS_VERIFY, INS_MBR, INS_DONE };

#define INS_OK        0
#define INS_EPACK    -100   /* the pack is damaged or has no kernel / boot sector */
#define INS_ESMALL   -101   /* the disk is too small */
#define INS_EIO      -102   /* the disk failed */
#define INS_EVERIFY  -103   /* what was written does not read back */
#define INS_EFS      -104   /* the file system step failed (the code is in fs_err) */
#define INST_UEFI_TAIL  GPT_FIRST_USABLE   /* sectors kept free at the end of a UEFI disk for the backup tables */

struct install {
    struct blockdev *disk;
    const struct pack *pack;
    int step;               /* INS_* */
    u32 pos;                /* position inside the step */
    int err;                /* 0 or INS_E* */
    int fs_err;             /* the FAT_E* behind INS_EFS */
    u32 serial;             /* volume serial and disk signature */
    u32 part_sectors;
    u32 kernel_sectors;
    u32 kraw;               /* kernel sectors copied raw to LBA 1 (BIOS mode); 0 in UEFI mode */
    int uefi;               /* UEFI mode: GPT + EFI System Partition */
    u32 kv;                 /* UEFI verify: sectors of /DARCY/KERNEL.BIN checked so far */
    int kernel_idx, stage1_idx;
    u32 nfiles;             /* entries of type DIR/FILE */
    struct fat_vol vol;
    u8 buf[512];
};

void install_set_uefi(int on);                     /* call before install_begin: install a UEFI (GPT) disk; kmain does it when started by the UEFI loader */
/* extra: text for /DARCY.CFG (e.g. "oobe=pending\n"), copied into the new system (may be 0) */
int  install_begin(struct install *s, struct blockdev *disk, const struct pack *pack, u32 serial, const char *cfg_text);
int  install_step(struct install *s);              /* 1 = more to do, 0 = finished, <0 = failed (s->err) */
int  install_percent(const struct install *s);     /* 0..100 */
const char *install_step_name(const struct install *s);
const char *install_strerror(int code);
#endif
