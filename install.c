#include "install.h"
#include "bootcfg.h"
#include "gpt.h"

static const char *cfg_store;
static u32 cfg_len;
static int uefi_mode;
void install_set_uefi(int on) { uefi_mode = on != 0; }

static u32 slen(const char *p) { u32 n = 0; while (p && p[n]) n++; return n; }
static void zero(u8 *p, u32 n) { for (u32 i = 0; i < n; i++) p[i] = 0; }

int install_begin(struct install *s, struct blockdev *disk, const struct pack *pack, u32 serial, const char *cfg_text)
{
    s->disk = disk; s->pack = pack; s->step = INS_START; s->pos = 0; s->err = 0; s->fs_err = 0; s->serial = serial;
    cfg_store = cfg_text; cfg_len = slen(cfg_text);
    s->uefi = uefi_mode; s->kv = 0;
    s->kernel_idx = pack_find(pack, PK_KERNEL, 0);
    s->stage1_idx = pack_find(pack, PK_STAGE1, 0);
    if (s->kernel_idx < 0 || s->stage1_idx < 0) return s->err = INS_EPACK;
    struct pack_entry k, b;
    pack_entry_get(pack, (u32)s->kernel_idx, &k);
    pack_entry_get(pack, (u32)s->stage1_idx, &b);
    s->kernel_sectors = (k.size + 511) / 512;
    s->kraw = s->uefi ? 0 : s->kernel_sectors;
    if (b.size != 512 || s->kernel_sectors == 0 || s->kernel_sectors > 1000) return s->err = INS_EPACK;
    s->nfiles = 0;
    for (u32 i = 0; i < pack->count; i++) {
        struct pack_entry e; pack_entry_get(pack, i, &e);
        if (e.type == PK_DIR || e.type == PK_FILE) s->nfiles++;
    }
    if (disk->sectors < INST_MIN_SECTORS) return s->err = INS_ESMALL;
    s->part_sectors = disk->sectors - INST_PART_LBA - (s->uefi ? INST_UEFI_TAIL : 0);
    if (s->part_sectors > INST_PART_MAX) s->part_sectors = INST_PART_MAX;
    return INS_OK;
}

struct sub { struct blockdev dev; struct blockdev *base; u32 start; };
static struct sub sub_store;
static int sub_read(void *c, u32 lba, u8 *b) { struct sub *p = c; return p->base->read(p->base->ctx, p->start + lba, b); }
static int sub_write(void *c, u32 lba, const u8 *b) { struct sub *p = c; return p->base->write(p->base->ctx, p->start + lba, b); }
static struct blockdev part_dev;

static int rd(struct install *s, u32 lba, u8 *b) { return s->disk->read(s->disk->ctx, lba, b); }
static int wr(struct install *s, u32 lba, const u8 *b) { return s->disk->write(s->disk->ctx, lba, b); }

static int fail(struct install *s, int e) { s->err = e; return e; }

static int kernel_sector(struct install *s, u32 i, u8 *out)       /* sector i of the kernel, padded with zeros */
{
    struct pack_entry k; pack_entry_get(s->pack, (u32)s->kernel_idx, &k);
    const u8 *d = pack_data(s->pack, &k);
    for (u32 j = 0; j < 512; j++) out[j] = (i * 512 + j < k.size) ? d[i * 512 + j] : 0;
    return 0;
}

static void put16(u8 *p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }
static void put32(u8 *p, u32 v) { put16(p, v & 0xFFFF); put16(p + 2, v >> 16); }

/* the boot sector: the prebuilt template with this disk's numbers patched in (offsets: see boot/stage1.S) */
static void make_mbr(struct install *s, u8 *m)
{
    struct pack_entry b; pack_entry_get(s->pack, (u32)s->stage1_idx, &b);
    const u8 *t = pack_data(s->pack, &b);
    for (u32 i = 0; i < 512; i++) m[i] = t[i];
    put16(m + MBR_SECTORS_OFF, s->kernel_sectors);
    put32(m + MBR_SIG_OFF, s->serial);
    u8 *e = m + MBR_PART_OFF;
    e[0] = 0x80; e[1] = 0xFE; e[2] = 0xFF; e[3] = 0xFF; e[4] = 0x06; e[5] = 0xFE; e[6] = 0xFF; e[7] = 0xFF;
    put32(e + 8, INST_PART_LBA); put32(e + 12, s->part_sectors);
    for (u32 i = 16; i < 64; i++) e[i] = 0;                      /* no other entries */
    m[510] = 0x55; m[511] = 0xAA;
}

/* UEFI: the GPT, written last: zeroed entry arrays, backup, then the primary header, and the protective MBR as the very last write */
static int uefi_tables(struct install *s)
{
    static u8 pm[512], hp[512], hb[512], e0[512], z[512], chk[512];
    struct gpt_layout l = { s->disk->sectors, INST_PART_LBA, s->part_sectors, s->serial };
    if (gpt_build(&l, pm, hp, hb, e0)) return fail(s, INS_ESMALL);
    zero(z, 512);
    u32 last = s->disk->sectors - 1, bkent = last - GPT_ENTRY_SECTORS;
    for (u32 i = 1; i < GPT_ENTRY_SECTORS; i++) if (wr(s, 2 + i, z) || wr(s, bkent + i, z)) return fail(s, INS_EIO);
    if (wr(s, bkent, e0) || wr(s, last, hb)) return fail(s, INS_EIO);
    if (wr(s, 2, e0) || wr(s, 1, hp)) return fail(s, INS_EIO);
    if (wr(s, 0, pm)) return fail(s, INS_EIO);
    /* read the tables back the way the kernel and the firmware will */
    u32 el; struct part_info pi;
    if (rd(s, 0, chk) || !gpt_is_protective(chk)) return fail(s, INS_EVERIFY);
    if (rd(s, 1, chk) || !gpt_header_ok(chk, s->disk->sectors, &el) || el != 2) return fail(s, INS_EVERIFY);
    if (rd(s, el, chk) || !gpt_find_esp(chk, s->disk->sectors, &pi) || pi.start != INST_PART_LBA || pi.sectors != s->part_sectors) return fail(s, INS_EVERIFY);
    s->step = INS_DONE;
    return 0;
}

int install_step(struct install *s)
{
    if (s->err) return s->err;
    switch (s->step) {
    case INS_START:
        s->step = s->kraw ? INS_KERNEL : INS_CLEAR; s->pos = 0;
        return 1;
    case INS_KERNEL: {
        u32 n = s->kernel_sectors - s->pos; if (n > 16) n = 16;
        for (u32 i = 0; i < n; i++) {
            kernel_sector(s, s->pos + i, s->buf);
            if (wr(s, 1 + s->pos + i, s->buf)) return fail(s, INS_EIO);
        }
        s->pos += n;
        if (s->pos >= s->kernel_sectors) { s->step = INS_CLEAR; s->pos = 0; }
        return 1;
    }
    case INS_CLEAR:                       /* the boot settings sector (LBA 2040) must be empty: 640x480, nothing pending */
        zero(s->buf, 512);
        if (!s->uefi && wr(s, BOOTCFG_LBA, s->buf)) return fail(s, INS_EIO);
        s->step = INS_FORMAT;
        return 1;
    case INS_FORMAT: {
        sub_store.base = s->disk; sub_store.start = INST_PART_LBA;
        part_dev.sectors = s->part_sectors; part_dev.read = sub_read; part_dev.write = sub_write; part_dev.ctx = &sub_store;
        int r = fat_format(&part_dev, "DARCY", s->serial);
        if (r) { s->fs_err = r; return fail(s, INS_EFS); }
        r = fat_mount(&s->vol, &part_dev);
        if (r) { s->fs_err = r; return fail(s, INS_EFS); }
        s->step = INS_TREE; s->pos = 0;
        return 1;
    }
    case INS_TREE: {
        /* skip the kernel / boot sector entries; one DIR or FILE per step */
        while (s->pos < s->pack->count) {
            struct pack_entry e; pack_entry_get(s->pack, s->pos, &e);
            s->pos++;
            if (e.type != PK_DIR && e.type != PK_FILE) continue;
            int r = e.type == PK_DIR ? fat_mkdir(&s->vol, e.path) : fat_write_file(&s->vol, e.path, pack_data(s->pack, &e), e.size);
            if (r) { s->fs_err = r; return fail(s, INS_EFS); }
            return 1;
        }
        s->step = s->uefi ? INS_KFILE : INS_CONFIG;
        return 1;
    }
    case INS_KFILE: {                     /* UEFI: the system itself is a file the loader reads: \DARCY\KERNEL.BIN */
        struct pack_entry k; pack_entry_get(s->pack, (u32)s->kernel_idx, &k);
        int r = fat_mkdir(&s->vol, "/DARCY");
        if (r && r != FAT_EEXIST) { s->fs_err = r; return fail(s, INS_EFS); }
        r = fat_write_file(&s->vol, "/DARCY/KERNEL.BIN", pack_data(s->pack, &k), k.size);
        if (r) { s->fs_err = r; return fail(s, INS_EFS); }
        s->step = INS_CONFIG;
        return 1;
    }
    case INS_CONFIG:
        if (cfg_len) {
            int r = fat_write_file(&s->vol, "/DARCY.CFG", cfg_store, cfg_len);
            if (r) { s->fs_err = r; return fail(s, INS_EFS); }
        }
        if (fat_unmount(&s->vol)) { s->fs_err = FAT_EIO; return fail(s, INS_EFS); }
        s->step = INS_VERIFY; s->pos = 0;
        return 1;
    case INS_VERIFY: {                    /* read back the kernel and every file */
        if (s->pos < s->kraw) {
            u8 want[512];
            kernel_sector(s, s->pos, want);
            if (rd(s, 1 + s->pos, s->buf)) return fail(s, INS_EIO);
            for (u32 i = 0; i < 512; i++) if (s->buf[i] != want[i]) return fail(s, INS_EVERIFY);
            s->pos++;
            return 1;
        }
        u32 idx = s->pos - s->kraw;
        if (idx == 0) {
            int r = fat_mount(&s->vol, &part_dev);
            if (r) { s->fs_err = r; return fail(s, INS_EFS); }
        }
        while (idx < s->pack->count) {
            struct pack_entry e; pack_entry_get(s->pack, idx, &e);
            s->pos++; idx++;
            if (e.type != PK_FILE) continue;
            const u8 *d = pack_data(s->pack, &e);
            u32 off = 0;
            while (off < e.size) {
                u32 n = e.size - off; if (n > 512) n = 512;
                int r = fat_read(&s->vol, e.path, off, s->buf, n);
                if (r != (int)n) { s->fs_err = r; return fail(s, INS_EVERIFY); }
                for (u32 i = 0; i < n; i++) if (s->buf[i] != d[off + i]) return fail(s, INS_EVERIFY);
                off += n;
            }
            return 1;
        }
        if (s->uefi && s->kv < s->kernel_sectors) {            /* the kernel file reads back, one sector per step */
            u8 want[512];
            kernel_sector(s, s->kv, want);
            int r = fat_read(&s->vol, "/DARCY/KERNEL.BIN", s->kv * 512, s->buf, 512);
            struct pack_entry k; pack_entry_get(s->pack, (u32)s->kernel_idx, &k);
            u32 n = k.size - s->kv * 512; if (n > 512) n = 512;
            if (r != (int)n) { s->fs_err = r; return fail(s, INS_EVERIFY); }
            for (u32 i = 0; i < n; i++) if (s->buf[i] != want[i]) return fail(s, INS_EVERIFY);
            s->kv++;
            return 1;
        }
        s->step = INS_MBR;
        return 1;
    }
    case INS_MBR: {
        if (s->uefi) return uefi_tables(s);
        u8 m[512], back[512];
        make_mbr(s, m);
        if (wr(s, 0, m) || rd(s, 0, back)) return fail(s, INS_EIO);
        for (u32 i = 0; i < 512; i++) if (m[i] != back[i]) return fail(s, INS_EVERIFY);
        s->step = INS_DONE;
        return 0;
    }
    }
    return 0;
}

int install_percent(const struct install *s)
{
    u32 k = s->kraw ? s->kraw : 1, f = s->pack ? s->pack->count : 1;
    switch (s->step) {
    case INS_START: return 0;
    case INS_KERNEL: return (int)(s->pos * 20 / k);
    case INS_CLEAR: return 20;
    case INS_FORMAT: return 22;
    case INS_TREE: return (int)(25 + s->pos * 45 / (f ? f : 1));
    case INS_KFILE: case INS_CONFIG: return 70;
    case INS_VERIFY: return (int)(72 + (s->pos * 26) / ((s->kraw ? s->kraw : 0) + f + 1));
    case INS_MBR: return 99;
    default: return 100;
    }
}

const char *install_step_name(const struct install *s)
{
    switch (s->step) {
    case INS_START: return "Getting ready";
    case INS_KERNEL: return "Copying the system";
    case INS_CLEAR: case INS_FORMAT: return "Preparing the disk";
    case INS_TREE: case INS_KFILE: case INS_CONFIG: return "Copying programs and files";
    case INS_VERIFY: return "Checking everything";
    case INS_MBR: return "Making the disk bootable";
    default: return "Done";
    }
}

const char *install_strerror(int c)
{
    switch (c) {
    case INS_EPACK: return "The installer data is damaged";
    case INS_ESMALL: return "The disk is too small (8 MB at least)";
    case INS_EIO: return "The disk did not answer";
    case INS_EVERIFY: return "What was written does not read back";
    case INS_EFS: return "The file system failed";
    default: return "Unknown error";
    }
}
