#include "gpt.h"

static const u8 ESP_GUID[16] = { 0x28, 0x73, 0x2A, 0xC1, 0x1F, 0xF8, 0xD2, 0x11, 0xBA, 0x4B, 0x00, 0xA0, 0xC9, 0x3E, 0xC9, 0x3B };

static u32 rd32(const u8 *p) { return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24); }
static void wr32(u8 *p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24); }
static void wr64(u8 *p, u32 lo, u32 hi) { wr32(p, lo); wr32(p + 4, hi); }
static void zero(u8 *p, u32 n) { for (u32 i = 0; i < n; i++) p[i] = 0; }

static u32 crc_step(u32 c, const u8 *p, u32 n)
{
    for (u32 i = 0; i < n; i++) {
        c ^= p[i];
        for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return c;
}

u32 gpt_crc32(const u8 *p, u32 n) { return ~crc_step(0xFFFFFFFFu, p, n); }

/* CRC of the whole 16 KB array when only its first sector is non-zero */
static u32 entries_crc(const u8 *e0)
{
    static const u8 z[512];
    u32 c = crc_step(0xFFFFFFFFu, e0, 512);
    for (int i = 1; i < GPT_ENTRY_SECTORS; i++) c = crc_step(c, z, 512);
    return ~c;
}

/* a GUID that depends on the serial and a tag: unique enough for one machine's disk */
static void make_guid(u8 *g, u32 serial, u32 tag)
{
    wr32(g, serial ^ 0xDA2C0000u);
    wr32(g + 4, tag * 0x9E3779B1u ^ serial);
    wr32(g + 8, 0x4D415244u + tag);               /* "DRAM"-ish constant */
    wr32(g + 12, ~serial);
    g[7] = (u8)((g[7] & 0x0F) | 0x40);            /* version 4 */
    g[8] = (u8)((g[8] & 0x3F) | 0x80);            /* RFC 4122 variant */
}

static void header(u8 *h, const struct gpt_layout *l, int primary, u32 ecrc)
{
    u32 last = l->disk_sectors - 1;
    zero(h, 512);
    h[0] = 'E'; h[1] = 'F'; h[2] = 'I'; h[3] = ' '; h[4] = 'P'; h[5] = 'A'; h[6] = 'R'; h[7] = 'T';
    wr32(h + 8, 0x00010000u);
    wr32(h + 12, 92);
    wr64(h + 24, primary ? 1 : last, 0);
    wr64(h + 32, primary ? last : 1, 0);
    wr64(h + 40, GPT_FIRST_USABLE, 0);
    wr64(h + 48, l->disk_sectors - GPT_FIRST_USABLE, 0);
    make_guid(h + 56, l->serial, 1);
    wr64(h + 72, primary ? 2 : l->disk_sectors - 1 - GPT_ENTRY_SECTORS, 0);
    wr32(h + 80, 128);
    wr32(h + 84, 128);
    wr32(h + 88, ecrc);
    wr32(h + 16, 0);
    wr32(h + 16, gpt_crc32(h, 92));
}

int gpt_build(const struct gpt_layout *l, u8 *pmbr, u8 *primary, u8 *backup, u8 *entries0)
{
    if (l->disk_sectors < 2 * GPT_FIRST_USABLE + 64) return -1;
    if (l->part_lba < GPT_FIRST_USABLE || l->part_sectors == 0) return -1;
    if (l->part_lba + l->part_sectors < l->part_lba) return -1;
    if (l->part_lba + l->part_sectors - 1 > l->disk_sectors - GPT_FIRST_USABLE) return -1;

    zero(entries0, 512);
    u8 *e = entries0;
    for (int i = 0; i < 16; i++) e[i] = ESP_GUID[i];
    make_guid(e + 16, l->serial, 2);
    wr64(e + 32, l->part_lba, 0);
    wr64(e + 40, l->part_lba + l->part_sectors - 1, 0);
    static const char name[] = "DARCY";
    for (int i = 0; name[i]; i++) e[56 + i * 2] = (u8)name[i];
    u32 ec = entries_crc(entries0);

    header(primary, l, 1, ec);
    header(backup, l, 0, ec);

    zero(pmbr, 512);
    wr32(pmbr + 440, 0);
    u8 *p = pmbr + 446;
    p[0] = 0x00; p[1] = 0x00; p[2] = 0x02; p[3] = 0x00;
    p[4] = 0xEE;
    p[5] = 0xFF; p[6] = 0xFF; p[7] = 0xFF;
    wr32(p + 8, 1);
    wr32(p + 12, l->disk_sectors - 1);
    pmbr[510] = 0x55; pmbr[511] = 0xAA;
    return 0;
}

int gpt_is_protective(const u8 *s)
{
    if (s[510] != 0x55 || s[511] != 0xAA) return 0;
    for (int i = 0; i < 4; i++) if (s[446 + i * 16 + 4] == 0xEE) return 1;
    return 0;
}

int gpt_header_ok(const u8 *h, u32 disk_sectors, u32 *entries_lba)
{
    static const char sig[8] = { 'E', 'F', 'I', ' ', 'P', 'A', 'R', 'T' };
    for (int i = 0; i < 8; i++) if (h[i] != (u8)sig[i]) return 0;
    u32 size = rd32(h + 12);
    if (size < 92 || size > 512) return 0;
    u8 tmp[512];
    for (u32 i = 0; i < size; i++) tmp[i] = h[i];
    u32 crc = rd32(h + 16);
    wr32(tmp + 16, 0);
    if (gpt_crc32(tmp, size) != crc) return 0;
    if (rd32(h + 24) != 1 || rd32(h + 28) != 0) return 0;               /* this must be the primary header */
    if (rd32(h + 80) == 0 || rd32(h + 84) != 128) return 0;
    if (rd32(h + 76) != 0) return 0;                                    /* the array is below 2 TB */
    u32 el = rd32(h + 72);
    if (el < 2 || (disk_sectors && el + GPT_ENTRY_SECTORS > disk_sectors)) return 0;
    *entries_lba = el;
    return 1;
}

int gpt_find_esp(const u8 *s, u32 disk_sectors, struct part_info *out)
{
    for (int i = 0; i < 4; i++) {
        const u8 *e = s + i * 128;
        int same = 1;
        for (int k = 0; k < 16; k++) if (e[k] != ESP_GUID[k]) same = 0;
        if (!same) continue;
        if (rd32(e + 36) != 0 || rd32(e + 44) != 0) continue;           /* beyond 2 TB */
        u32 first = rd32(e + 32), last = rd32(e + 40);
        if (first == 0 || last < first) continue;
        if (disk_sectors && last >= disk_sectors) continue;
        out->start = first; out->sectors = last - first + 1; out->type = 0xEF;
        return 1;
    }
    return 0;
}
