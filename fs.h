#ifndef DCYC_FS_H
#define DCYC_FS_H
#include "fat16.h"

enum { FS_NONE = 0, FS_RAM = 1, FS_IDE = 2 };

/* Why no IDE volume was mounted (fs_info.ide_why): shown in the boot log so "disk: none found" always says what went wrong. */
enum { FW_NONE = 0,      /* nothing to explain (a disk was mounted, or the demo never looks) */
       FW_NO_SIG,        /* the boot sector in memory has no disk signature */
       FW_NO_DISK,       /* no IDE / AHCI disk answered at all */
       FW_OTHER_DISK,    /* disks answered, but none has the signature of the disk we booted from */
       FW_NO_PART,       /* our disk was found, but it has no FAT16 partition entry */
       FW_BAD_FS };      /* our partition was found, but fat_mount refused it (fs_info.mount_err) */

struct fs_info {
    int  kind;              /* FS_IDE: the FAT16 partition of the boot disk; FS_RAM: a RAM disk (nothing is saved) */
    char model[41];         /* IDE: the drive's model name */
    u32  kb;                /* size of the volume */
    int  was_dirty;         /* it had not been unmounted cleanly: it was repaired */
    u32  reclaimed;         /* clusters given back by that repair */
    int  damaged;           /* the mount-time check found damage it would not touch */
    int  ide_why;           /* FW_*: why there is no FS_IDE volume (FW_NONE when there is one) */
    int  ide_disks;         /* how many disks answered (ata_init) */
    int  mount_err;         /* FW_BAD_FS: the FAT_E* code from fat_mount */
};

/* Looks for the boot disk on the IDE channels (the one whose MBR signature equals the one in boot_sector, i.e. the
 * boot sector still sitting in memory) and mounts its FAT16 partition. If there is none, falls back to a RAM disk in
 * ram_base (needs ext_kb of memory above 1 MB) with a few sample files. Returns 0 if a volume is mounted. */
void fs_set_uefi(int on);                 /* call before fs_init when the UEFI loader started us (see try_uefi in fs.c) */
int  fs_init(u32 ext_kb, const u8 *boot_sector, void *ram_base);
struct fat_vol *fs_vol(void);             /* the mounted volume, or 0 */
const struct fs_info *fs_get_info(void);
int  fs_kind(void);
int  fs_bootcfg_read(u8 *sector);         /* the boot settings sector (bootcfg.h): raw sector BOOTCFG_LBA of the boot disk; 0 = ok. Only with FS_IDE */
int  fs_bootcfg_write(const u8 *sector);  /* 0 = ok. Only that one sector outside the partition can be reached this way */
void fs_shutdown(void);                   /* mark the volume clean (call before power off / reboot) */
#endif
