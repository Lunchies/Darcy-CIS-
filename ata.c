#include "ata.h"

/* Hardware access. The host tests replace these by a software model of an IDE controller. */
#ifdef HOST_TEST
extern void ata_hw_outb(u16 port, u8 v);
extern u8   ata_hw_inb(u16 port);
extern void ata_hw_insw(u16 port, u16 *buf, int words);
extern void ata_hw_outsw(u16 port, const u16 *buf, int words);
#define HW_OUTB(p, v)     ata_hw_outb((p), (v))
#define HW_INB(p)         ata_hw_inb(p)
#define HW_INSW(p, b, n)  ata_hw_insw((p), (u16 *)(b), (n))
#define HW_OUTSW(p, b, n) ata_hw_outsw((p), (const u16 *)(b), (n))
#else
#include "io.h"
#define HW_OUTB(p, v)     outb((p), (v))
#define HW_INB(p)         inb(p)
#define HW_INSW(p, b, n)  insw((p), (b), (n))
#define HW_OUTSW(p, b, n) outsw((p), (b), (n))
#endif

#define ST_ERR 0x01
#define ST_DRQ 0x08
#define ST_DF  0x20
#define ST_BSY 0x80

#define WAIT_N  400000          /* status polls before giving up (a spun-up drive answers within a few) */
#define FLUSH_N 4000000         /* FLUSH CACHE can take a while on a real drive */

#ifndef HOST_TEST
#include "ahci.h"
#include "usb.h"
#endif
#define MAX_DRIVES 8
static struct ata_drive drives[MAX_DRIVES];
static int ndrives;

static void delay400(const struct ata_drive *d)        /* 400 ns: four reads of the alternate status */
{
    for (int i = 0; i < 4; i++) (void)HW_INB(d->ctrl);
}

/* wait until BSY clears; returns the status or -1 on timeout */
static int wait_idle(const struct ata_drive *d, int n)
{
    for (int i = 0; i < n; i++) {
        u8 st = HW_INB(d->ctrl);
        if (!(st & ST_BSY)) return st;
    }
    return -1;
}

static void select_drive(const struct ata_drive *d, u8 extra)
{
    HW_OUTB(d->base + 6, (u8)((d->lba ? 0xE0 : 0xA0) | (d->slave << 4) | extra));
}

/* program the address registers for one sector */
static void set_address(const struct ata_drive *d, u32 lba)
{
    HW_OUTB(d->base + 2, 1);
    if (d->lba) {
        HW_OUTB(d->base + 3, (u8)lba);
        HW_OUTB(d->base + 4, (u8)(lba >> 8));
        HW_OUTB(d->base + 5, (u8)(lba >> 16));
        select_drive(d, (u8)((lba >> 24) & 0x0F));
    } else {
        u32 sector = lba % d->spt + 1, track = lba / d->spt;
        u32 head = track % d->heads, cyl = track / d->heads;
        HW_OUTB(d->base + 3, (u8)sector);
        HW_OUTB(d->base + 4, (u8)cyl);
        HW_OUTB(d->base + 5, (u8)(cyl >> 8));
        select_drive(d, (u8)head);
    }
}

/* begin a command for one sector: returns ATA_OK, or an error */
static int start(const struct ata_drive *d, u32 lba, u8 cmd)
{
    if (lba >= d->sectors) return ATA_EINVAL;
    select_drive(d, 0);
    delay400(d);
    int st = wait_idle(d, WAIT_N);
    if (st < 0) return ATA_ETIMEOUT;
    set_address(d, lba);
    HW_OUTB(d->base + 7, cmd);
    delay400(d);
    return ATA_OK;
}

static int finish_status(int st)                        /* error bits of a status byte */
{
    return (st & (ST_ERR | ST_DF)) ? ATA_EIO : ATA_OK;
}

int ata_read(struct ata_drive *d, u32 lba, u8 *buf)
{
#ifndef HOST_TEST
    if (d->kind == 2) return usb_msc_rw(d, lba, buf, 0);
    if (d->kind) return ahci_rw(d, lba, buf, 0);
#endif
    int r = start(d, lba, 0x20);                        /* READ SECTORS */
    if (r) return r;
    int st = wait_idle(d, WAIT_N);
    if (st < 0) return ATA_ETIMEOUT;
    if (finish_status(st)) return ATA_EIO;
    if (!(st & ST_DRQ)) return ATA_EIO;
    HW_INSW(d->base, buf, 256);
    st = wait_idle(d, WAIT_N);
    if (st < 0) return ATA_ETIMEOUT;
    return finish_status(st);
}

int ata_write(struct ata_drive *d, u32 lba, const u8 *buf)
{
#ifndef HOST_TEST
    if (d->kind == 2) return usb_msc_rw(d, lba, (u8 *)buf, 1);
    if (d->kind) return ahci_rw(d, lba, (u8 *)buf, 1);
#endif
    int r = start(d, lba, 0x30);                        /* WRITE SECTORS */
    if (r) return r;
    int st = wait_idle(d, WAIT_N);
    if (st < 0) return ATA_ETIMEOUT;
    if (finish_status(st) || !(st & ST_DRQ)) return ATA_EIO;
    HW_OUTSW(d->base, buf, 256);
    st = wait_idle(d, WAIT_N);
    if (st < 0) return ATA_ETIMEOUT;
    if (finish_status(st)) return ATA_EIO;

    HW_OUTB(d->base + 7, 0xE7);                         /* FLUSH CACHE: a drive may reorder cached writes,
                                                           and the file system relies on the order */
    delay400(d);
    st = wait_idle(d, FLUSH_N);
    if (st < 0) return ATA_ETIMEOUT;
    return finish_status(st);
}

/* ---------- finding the drives ---------- */

static void clean_model(struct ata_drive *d, const u16 *w)
{
    int n = 0;
    for (int i = 27; i <= 46; i++) { d->model[n++] = (char)(w[i] >> 8); d->model[n++] = (char)(w[i] & 0xFF); }
    while (n > 0 && (d->model[n - 1] == ' ' || d->model[n - 1] == 0)) n--;
    d->model[n] = 0;
    for (int i = 0; i < n; i++) if (d->model[i] < 32 || d->model[i] > 126) d->model[i] = '?';
}

/* is there a disk at this position? fills *d when there is */
static int probe(struct ata_drive *d)
{
    HW_OUTB(d->base + 6, (u8)(0xA0 | (d->slave << 4)));
    delay400(d);
    u8 st = HW_INB(d->base + 7);
    if (st == 0xFF || st == 0x00) return 0;             /* nothing on the cable */
    if (wait_idle(d, WAIT_N) < 0) return 0;
    u8 mid = HW_INB(d->base + 4), hi = HW_INB(d->base + 5);
    if (mid == 0x14 && hi == 0xEB) return 0;            /* ATAPI (CD/DVD): not a disk for us */
    if (mid == 0x69 && hi == 0x96) return 0;            /* ATAPI behind a port multiplier */
    /* No test for the ATA signature (0/0): without a reset these registers still hold the address of the last command
     * (the BIOS just read the kernel from this disk), not the signature. IDENTIFY below tells ATA from anything else. */

    HW_OUTB(d->base + 7, 0xEC);                         /* IDENTIFY DEVICE */
    delay400(d);
    st = HW_INB(d->base + 7);
    if (st == 0) return 0;
    int s = wait_idle(d, WAIT_N);
    if (s < 0 || (s & (ST_ERR | ST_DF)) || !(s & ST_DRQ)) return 0;
    u16 w[256];
    HW_INSW(d->base, w, 256);

    if (w[0] & 0x8000) return 0;                        /* not an ATA device */
    clean_model(d, w);
    u32 total28 = (u32)w[60] | ((u32)w[61] << 16);
    d->cyls = w[1]; d->heads = w[3]; d->spt = w[6];
    if ((w[53] & 1) && w[54] && w[55] && w[56]) { d->cyls = w[54]; d->heads = w[55]; d->spt = w[56]; }   /* current geometry */
    if (w[49] & 0x0200) {                               /* the drive says it can do LBA */
        if (total28 == 0) return 0;                     /* ... but reports no size: do not trust it */
        d->lba = 1;
        d->sectors = total28 > 0x0FFFFFFFu ? 0x0FFFFFFFu : total28;
    } else {                                            /* an old drive: CHS only */
        d->lba = 0;
        if (!d->cyls || !d->heads || !d->spt || d->heads > 16 || d->spt > 255) return 0;
        d->sectors = (u32)d->cyls * d->heads * d->spt;
    }
    return d->sectors != 0;
}

int ata_init(void)
{
    ndrives = 0;
    for (int ch = 0; ch < 2; ch++) {
        u16 base = ch ? 0x170 : 0x1F0, ctrl = ch ? 0x376 : 0x3F6;
        HW_OUTB(base + 6, 0xA0);
        delay400(&(struct ata_drive){ .base = base, .ctrl = ctrl });
        if (HW_INB(base + 7) == 0xFF) continue;         /* no controller on this channel (floating bus) */
        HW_OUTB(ctrl, 0x02);                            /* nIEN: no interrupts from the drives, we poll */
        for (int sl = 0; sl < 2; sl++) {
            struct ata_drive d;
            for (unsigned i = 0; i < sizeof d; i++) ((u8 *)&d)[i] = 0;
            d.base = base; d.ctrl = ctrl; d.slave = sl;
            if (probe(&d) && ndrives < 4) drives[ndrives++] = d;
        }
    }
#ifndef HOST_TEST
    ndrives += ahci_find(&drives[ndrives], MAX_DRIVES - ndrives);      /* SATA disks behind an AHCI controller */
    ndrives += usb_msc_find(&drives[ndrives], MAX_DRIVES - ndrives);   /* USB flash drives (found by usb_init at boot) */
#endif
    return ndrives;
}

struct ata_drive *ata_drive(int i) { return (i >= 0 && i < ndrives) ? &drives[i] : 0; }
