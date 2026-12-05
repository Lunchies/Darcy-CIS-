#ifndef DCYC_FAT16_H
#define DCYC_FAT16_H
#include "types.h"

/* FAT16 driver: 512-byte sectors, 8.3 names (long-name entries are skipped), write-through,
 * crash-safe write order, "clean shutdown" flag. Paths use '/' or '\\' and are case-insensitive. */

#define FAT_OK          0
#define FAT_EIO        -1     /* the block device failed */
#define FAT_EINVAL     -2     /* bad argument, or not a usable volume */
#define FAT_ENOENT     -3
#define FAT_EEXIST     -4
#define FAT_ENOSPC     -5
#define FAT_ENOTDIR    -6
#define FAT_EISDIR     -7
#define FAT_ENOTEMPTY  -8
#define FAT_ENAME      -9     /* not a valid 8.3 name */
#define FAT_ECORRUPT  -10     /* the volume structures are damaged */
#define FAT_ENOTFAT16 -11     /* valid FAT, but FAT12 or FAT32 */
#define FAT_EPERM     -12     /* read-only file */

#define FAT_ATTR_RO   0x01
#define FAT_ATTR_HID  0x02
#define FAT_ATTR_SYS  0x04
#define FAT_ATTR_DIR  0x10
#define FAT_ATTR_ARC  0x20

struct blockdev {
    u32 sectors;
    int (*read)(void *ctx, u32 lba, u8 *buf);            /* 0 = ok */
    int (*write)(void *ctx, u32 lba, const u8 *buf);     /* 0 = ok */
    void *ctx;
};

struct fat_info {
    char name[13];          /* "NAME.EXT" */
    u8   attr;
    u32  size;
    u16  cluster;
    u16  date, time;        /* DOS format */
};

struct fat_vol {
    struct blockdev *dev;
    void (*now)(u16 *date, u16 *time);                   /* optional clock (DOS date/time) */
    u32 spc, reserved, nfats, root_entries, fat_sectors, total_sectors;
    u32 fat_lba, root_lba, root_sectors, data_lba, clusters;
    u32 hint;               /* next-fit search start */
    int was_dirty;          /* the volume had not been unmounted cleanly (it was repaired on mount) */
    u32 reclaimed;          /* clusters given back on mount (leaked by a crash) */
    int damaged;            /* the mount-time check found damage it would not touch (cross-links, loops) */
    int dirty_marked;       /* "dirty" flag written for this session */
    u32 fat_cached;
    u8  fatbuf[512], dirbuf[512], iobuf[512];
};

int  fat_format(struct blockdev *dev, const char *label, u32 serial);
int  fat_mount(struct fat_vol *v, struct blockdev *dev);
int  fat_unmount(struct fat_vol *v);                     /* sets the clean flag */
int  fat_stat(struct fat_vol *v, const char *path, struct fat_info *out);
int  fat_readdir(struct fat_vol *v, const char *path, u32 index, struct fat_info *out);   /* 1 ok, 0 end, <0 error */
int  fat_read(struct fat_vol *v, const char *path, u32 offset, void *buf, u32 len);       /* bytes read or <0 */
int  fat_write_file(struct fat_vol *v, const char *path, const void *data, u32 len);      /* create or replace */
int  fat_delete(struct fat_vol *v, const char *path);
int  fat_mkdir(struct fat_vol *v, const char *path);
int  fat_rmdir(struct fat_vol *v, const char *path);
int  fat_free_clusters(struct fat_vol *v, u32 *free_out);
const char *fat_strerror(int code);
#endif
