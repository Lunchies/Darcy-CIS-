#include "acpi.h"

/* Everything read from the firmware is checked before it is used: lengths are capped, every access goes through mem(), so a broken or
 * missing table gives an error code and never a crash. 32-bit only (a 64-bit table address above 4 GB is treated as not found). */

static const u8 *default_reader(u32 phys, u32 len) { (void)len; return (const u8 *)phys; }
static acpi_reader rd = default_reader;
void acpi_set_reader(acpi_reader r) { rd = r ? r : default_reader; }

static const u8 *mem(u32 a, u32 n)
{
    if (n == 0 || a + n < a) return 0;                       /* wrapped around the 4 GB end */
    return rd(a, n);
}
static u32 get16(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8; }
static u32 get32(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }
static int sig(const u8 *p, const char *s) { return p[0] == (u8)s[0] && p[1] == (u8)s[1] && p[2] == (u8)s[2] && p[3] == (u8)s[3]; }
static u8 sum(const u8 *p, u32 n) { u8 s = 0; while (n--) s = (u8)(s + *p++); return s; }

#define HDR 36u                    /* every table starts with a 36-byte header: signature, length at 4 */
#define TABLE_MAX 0x400000u        /* a table longer than 4 MB is not believed */

/* a table at a physical address: its header is read first, then the whole table; 0 if it is not a plausible table */
static const u8 *table(u32 addr, u32 *len)
{
    const u8 *h = mem(addr, HDR);
    if (!h) return 0;
    u32 n = get32(h + 4);
    if (n < HDR || n > TABLE_MAX) return 0;
    const u8 *t = mem(addr, n);
    if (t) *len = n;
    return t;
}

static int rsdp_ok(const u8 *p)
{
    static const char s[8] = { 'R', 'S', 'D', ' ', 'P', 'T', 'R', ' ' };
    for (int i = 0; i < 8; i++) if (p[i] != (u8)s[i]) return 0;
    return sum(p, 20) == 0;
}

/* The RSDP lives in the first KB of the EBDA, or in the BIOS area E0000..FFFFF, on a 16-byte boundary. */
static u32 fw_rsdp;
void acpi_set_rsdp(u32 phys) { fw_rsdp = phys; }
static const u8 *find_rsdp(void)
{
    if (fw_rsdp) { const u8 *p = mem(fw_rsdp, 36); if (p && rsdp_ok(p)) return p; }   /* UEFI: the address comes from the firmware tables */
    const u8 *bda = mem(0x40E, 2);
    u32 ebda = bda ? get16(bda) << 4 : 0;
    if (ebda >= 0x80000 && ebda < 0xA0000) {
        for (u32 a = ebda; a < ebda + 1024; a += 16) { const u8 *p = mem(a, 36); if (p && rsdp_ok(p)) return p; }
    }
    for (u32 a = 0xE0000; a < 0x100000; a += 16) { const u8 *p = mem(a, 36); if (p && rsdp_ok(p)) return p; }
    return 0;
}

/* AML integer (the elements of the _S5 package): ZeroOp, OneOp, BytePrefix, WordPrefix, DWordPrefix. Returns bytes used, 0 if not one. */
static int aml_int(const u8 *p, const u8 *end, u32 *v)
{
    if (p >= end) return 0;
    if (*p == 0x00) { *v = 0; return 1; }
    if (*p == 0x01) { *v = 1; return 1; }
    if (*p == 0x0A && p + 2 <= end) { *v = p[1]; return 2; }
    if (*p == 0x0B && p + 3 <= end) { *v = get16(p + 1); return 3; }
    if (*p == 0x0C && p + 5 <= end) { *v = get32(p + 1) & 0xFFFF; return 5; }
    return 0;
}

/* Name(_S5_, Package() { typeA, typeB, ... }) = 08 "_S5_" 12 <PkgLength 1..4 bytes> <count> <elements>; the name may carry a '\' (5C) */
static int find_s5(const u8 *t, u32 len, u16 *ta, u16 *tb)
{
    if (len < HDR + 10) return 0;
    const u8 *end = t + len;
    for (const u8 *p = t + HDR + 1; p + 5 < end; p++) {
        if (!(p[0] == '_' && p[1] == 'S' && p[2] == '5' && p[3] == '_' && p[4] == 0x12)) continue;
        if (!(p[-1] == 0x08 || (p[-1] == 0x5C && p - 2 >= t + HDR && p[-2] == 0x08))) continue;
        const u8 *q = p + 5;
        q += 1 + (*q >> 6);                              /* PkgLength: the top two bits of the first byte say how many bytes follow it */
        if (q >= end) continue;
        q++;                                             /* the number of elements */
        u32 a, b; int n = aml_int(q, end, &a);
        if (!n) continue;
        q += n;
        if (!aml_int(q, end, &b)) continue;
        *ta = (u16)(a & 7); *tb = (u16)(b & 7);           /* SLP_TYP is three bits wide */
        return 1;
    }
    return 0;
}

const char *acpi_error(int code)
{
    switch (code) {
    case ACPI_OK:         return "ok";
    case ACPI_NO_RSDP:    return "no ACPI tables found";
    case ACPI_NO_TABLES:  return "ACPI table list unreadable";
    case ACPI_NO_FADT:    return "no FADT table";
    case ACPI_BAD_FADT:   return "FADT has no power ports";
    case ACPI_NO_S5:      return "no soft-off (S5) object";
    }
    return "unknown";
}

/* the physical address of table number i in the list (entries of esz bytes); 0 if the entry is empty or above 4 GB */
static u32 entry(const u8 *list, u32 i, u32 esz)
{
    const u8 *e = list + HDR + i * esz;
    if (esz == 8 && get32(e + 4) != 0) return 0;
    return get32(e);
}

int acpi_find(struct acpi_off *out)
{
    const u8 *rsdp = find_rsdp();
    if (!rsdp) return ACPI_NO_RSDP;

    /* the list of tables: the XSDT (8-byte entries; RSDP version 2, address must fit in 32 bits) if it is good, else the RSDT (4-byte entries) */
    const u8 *list = 0; u32 llen = 0, esz = 4;
    if (rsdp[15] >= 2 && get32(rsdp + 28) == 0 && get32(rsdp + 24) != 0) {
        const u8 *x = table(get32(rsdp + 24), &llen);
        if (x && sig(x, "XSDT")) { list = x; esz = 8; }
    }
    if (!list) {
        const u8 *r = table(get32(rsdp + 16), &llen);
        if (r && sig(r, "RSDT")) { list = r; esz = 4; }
    }
    if (!list) return ACPI_NO_TABLES;
    u32 n = (llen - HDR) / esz;
    if (n > 256) n = 256;

    /* the FADT ("FACP"): the DSDT address, the PM1 control ports, and how to switch ACPI mode on */
    const u8 *fadt = 0; u32 flen = 0;
    for (u32 i = 0; i < n && !fadt; i++) {
        u32 a = entry(list, i, esz);
        const u8 *h = a ? mem(a, HDR) : 0;
        if (h && sig(h, "FACP")) fadt = table(a, &flen);
    }
    if (!fadt) return ACPI_NO_FADT;
    if (flen < 72) return ACPI_BAD_FADT;
    u32 pm1a = get32(fadt + 64), pm1b = get32(fadt + 68), dsdt = get32(fadt + 40);
    if (flen >= 148 && get32(fadt + 144) == 0 && get32(fadt + 140) != 0) dsdt = get32(fadt + 140);   /* X_DSDT wins when it is there */
    if (pm1a == 0 || pm1a > 0xFFFF) return ACPI_BAD_FADT;
    if (pm1b > 0xFFFF) pm1b = 0;

    /* _S5_ is normally in the DSDT; some firmware puts it in an SSDT */
    u16 ta = 0, tb = 0; int found = 0;
    u32 dl; const u8 *d = dsdt ? table(dsdt, &dl) : 0;
    if (d && sig(d, "DSDT")) found = find_s5(d, dl, &ta, &tb);
    for (u32 i = 0; i < n && !found; i++) {
        u32 a = entry(list, i, esz), sl;
        const u8 *h = a ? mem(a, HDR) : 0;
        if (h && sig(h, "SSDT")) { const u8 *t = table(a, &sl); if (t) found = find_s5(t, sl, &ta, &tb); }
    }
    if (!found) return ACPI_NO_S5;

    out->pm1a = pm1a; out->pm1b = pm1b; out->typ_a = ta; out->typ_b = tb;
    out->smi_cmd = get32(fadt + 48) <= 0xFFFF ? get32(fadt + 48) : 0;
    out->acpi_enable = fadt[52];
    return ACPI_OK;
}
