#include "ahci.h"
#include "ata.h"
#include "pci.h"

#define AHCI_MEM   0x92000u      /* per port: 4 KB. 0 command list (1 KB), 400h received FIS, 500h command table (+80h: one PRD), 800h data (512 B) */
#define PORT_STEP  0x1000u
#define TRIES      3000000

static volatile u32 *hba;                         /* the controller's registers */
static u32  R(u32 off) { return hba[off / 4]; }
static void W(u32 off, u32 v) { hba[off / 4] = v; }
static u32  PR(int n, u32 off) { return R(0x100 + 0x80u * (u32)n + off); }
static void PW(int n, u32 off, u32 v) { W(0x100 + 0x80u * (u32)n + off, v); }

static void zero(void *p, u32 n) { u8 *b = p; for (u32 i = 0; i < n; i++) b[i] = 0; }
static u32 base_of(int n) { return AHCI_MEM + PORT_STEP * (u32)n; }

static int wait_clear(int n, u32 off, u32 mask)
{
    for (int i = 0; i < TRIES; i++) if (!(PR(n, off) & mask)) return 1;
    return 0;
}

static int stop_port(int n)
{
    PW(n, 0x18, PR(n, 0x18) & ~1u);                                 /* ST off */
    if (!wait_clear(n, 0x18, 0x8000)) return 0;                     /* CR */
    PW(n, 0x18, PR(n, 0x18) & ~0x10u);                              /* FRE off */
    return wait_clear(n, 0x18, 0x4000);                             /* FR */
}

static int start_port(int n)
{
    u32 b = base_of(n);
    zero((void *)b, 0x1000);
    PW(n, 0x00, b); PW(n, 0x04, 0);                                 /* command list */
    PW(n, 0x08, b + 0x400); PW(n, 0x0C, 0);                         /* received FIS */
    PW(n, 0x30, 0xFFFFFFFFu); PW(n, 0x10, 0xFFFFFFFFu);             /* clear errors and interrupt flags */
    PW(n, 0x14, 0);                                                 /* no interrupts: we poll */
    PW(n, 0x18, PR(n, 0x18) | 0x10u);                               /* FRE */
    PW(n, 0x18, PR(n, 0x18) | 0x1u);                                /* ST */
    return 1;
}

/* one command in slot 0. write: data goes from the port's buffer to the disk; nbytes 0 = no data. 0 = ok */
static int command(int n, u8 cmd, u32 lba, u32 count, u32 nbytes, int write, int lba_mode)
{
    u32 b = base_of(n);
    volatile u32 *hdr = (volatile u32 *)b;
    volatile u8 *ct = (volatile u8 *)(b + 0x500);
    zero((void *)(b + 0x500), 0x80);
    hdr[0] = 5u | (write ? 0x40u : 0u) | (nbytes ? (1u << 16) : 0u);   /* 5 dwords of FIS, PRDTL */
    hdr[1] = 0; hdr[2] = b + 0x500; hdr[3] = 0;
    ct[0] = 0x27; ct[1] = 0x80; ct[2] = cmd; ct[3] = 0;                /* register FIS, host to device, command */
    ct[4] = (u8)lba; ct[5] = (u8)(lba >> 8); ct[6] = (u8)(lba >> 16);
    ct[7] = lba_mode ? 0x40 : 0;
    ct[8] = (u8)(lba >> 24); ct[9] = 0; ct[10] = 0;                    /* the 48-bit address: bits 32..47 are zero */
    ct[12] = (u8)count; ct[13] = (u8)(count >> 8);
    if (nbytes) {
        volatile u32 *prd = (volatile u32 *)(b + 0x500 + 0x80);
        prd[0] = b + 0x800; prd[1] = 0; prd[2] = 0; prd[3] = nbytes - 1;
    }
    for (int i = 0; i < TRIES; i++) if (!(PR(n, 0x20) & 0x88)) break;   /* TFD: not BSY, not DRQ */
    if (PR(n, 0x20) & 0x88) return ATA_ETIMEOUT;
    PW(n, 0x10, 0xFFFFFFFFu);
    PW(n, 0x38, 1);                                                    /* CI: go */
    for (int i = 0; i < TRIES; i++) {
        if (!(PR(n, 0x38) & 1)) break;
        if (PR(n, 0x10) & (1u << 30)) return ATA_EIO;                  /* task file error */
    }
    if (PR(n, 0x38) & 1) return ATA_ETIMEOUT;
    if (PR(n, 0x10) & (1u << 30)) return ATA_EIO;
    if (PR(n, 0x20) & 0x01) return ATA_EIO;                            /* ERR */
    return ATA_OK;
}

int ahci_rw(struct ata_drive *d, u32 lba, u8 *buf, int write)
{
    int n = d->base;                                                   /* for an AHCI drive, base holds the port number */
    if (lba >= d->sectors) return ATA_EINVAL;
    u8 *data = (u8 *)(base_of(n) + 0x800);
    if (write) for (int i = 0; i < 512; i++) data[i] = buf[i];
    int r = command(n, write ? 0x35 : 0x25, lba, 1, 512, write, 1);    /* WRITE / READ DMA EXT */
    if (r) return r;
    if (write) return command(n, 0xEA, 0, 0, 0, 0, 0);                 /* FLUSH CACHE EXT: the file system relies on write order */
    for (int i = 0; i < 512; i++) buf[i] = data[i];
    return ATA_OK;
}

static void fill(struct ata_drive *d, const u16 *w)
{
    int k = 0;
    for (int i = 27; i <= 46; i++) { d->model[k++] = (char)(w[i] >> 8); d->model[k++] = (char)(w[i] & 0xFF); }
    while (k > 0 && (d->model[k - 1] == ' ' || d->model[k - 1] == 0)) k--;
    d->model[k] = 0;
    for (int i = 0; i < k; i++) if (d->model[i] < 32 || d->model[i] > 126) d->model[i] = '?';
    unsigned long long total = (w[83] & 0x400) ? ((unsigned long long)w[100] | ((unsigned long long)w[101] << 16) | ((unsigned long long)w[102] << 32)) : ((unsigned long long)w[60] | ((unsigned long long)w[61] << 16));
    d->sectors = total > 0xFFFFFFFFull ? 0xFFFFFFFFu : (u32)total;
}

int ahci_find(struct ata_drive *out, int max)
{
    int bus, dev, fn, found = 0;
    if (!pci_find_class(0x01, 0x06, 0x01, &bus, &dev, &fn)) return 0;       /* mass storage / SATA / AHCI */
    u32 bar = pci_read32(bus, dev, fn, 0x24);                               /* BAR5 = ABAR */
    if (bar & 1) return 0;                                                  /* an I/O port BAR: not AHCI */
    if (((bar >> 1) & 3) == 2 && pci_read32(bus, dev, fn, 0x28)) return 0;  /* 64-bit address above 4 GB: out of reach */
    u32 addr = bar & ~0xFu;
    if (!addr) return 0;
    pci_write32(bus, dev, fn, 0x04, pci_read32(bus, dev, fn, 0x04) | 0x6);  /* memory space + bus master */
    hba = (volatile u32 *)addr;
    W(0x04, R(0x04) | 0x80000000u);                                         /* GHC.AE: AHCI mode on */
    if (R(0x28) & 1) { W(0x28, R(0x28) | 2); for (int i = 0; i < TRIES && (R(0x28) & 1); i++) ; }   /* BIOS hands the controller over */
    u32 pi = R(0x0C);
    for (int n = 0; n < 32 && found < max && n < 4; n++) {                  /* four ports are enough (4 KB of low memory each) */
        if (!(pi & (1u << n))) continue;
        u32 ssts = PR(n, 0x28);
        if ((ssts & 0xF) != 3 || ((ssts >> 8) & 0xF) != 1) continue;        /* a device that talks (DET 3, active) */
        if (!stop_port(n)) continue;
        if (PR(n, 0x24) != 0x00000101u) continue;                           /* SATA disk (not ATAPI, port multiplier, enclosure) */
        if (!start_port(n)) continue;
        struct ata_drive *d = &out[found];
        for (unsigned i = 0; i < sizeof *d; i++) ((u8 *)d)[i] = 0;
        d->kind = 1; d->base = (u16)n; d->lba = 1; d->sectors = 0xFFFFFFFFu;   /* provisional, so that a command is allowed */
        int r = command(n, 0xEC, 0, 0, 512, 0, 0);                          /* IDENTIFY DEVICE */
        if (r) continue;
        u16 w[256]; const u16 *src = (const u16 *)(base_of(n) + 0x800);
        for (int i = 0; i < 256; i++) w[i] = src[i];
        if (w[0] & 0x8000) continue;
        fill(d, w);
        if (d->sectors) found++;
    }
    return found;
}
