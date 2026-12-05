#include "ramdisk.h"

static int rd_read(void *ctx, u32 lba, u8 *buf)
{
    const u8 *p = (const u8 *)ctx + (lba << 9);
    for (int i = 0; i < 512; i++) buf[i] = p[i];
    return 0;
}

static int rd_write(void *ctx, u32 lba, const u8 *buf)
{
    u8 *p = (u8 *)ctx + (lba << 9);
    for (int i = 0; i < 512; i++) p[i] = buf[i];
    return 0;
}

void ramdisk_init(struct blockdev *d, void *base, u32 sectors)
{
    d->sectors = sectors;
    d->read = rd_read;
    d->write = rd_write;
    d->ctx = base;
}
