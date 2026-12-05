#include "fat16.h"

#define SEC 512
#define IS_EOC(x) ((x) >= 0xFFF8)

/* ---------- small helpers (no libc) ---------- */
static u16 rd16(const u8 *p) { return (u16)(p[0] | (p[1] << 8)); }
static u32 rd32(const u8 *p) { return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24); }
static void wr16(u8 *p, u16 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }
static void wr32(u8 *p, u32 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24); }
static void m_copy(void *d, const void *s, u32 n) { u8 *a = d; const u8 *b = s; while (n--) *a++ = *b++; }
static void m_set(void *d, u8 c, u32 n) { u8 *a = d; while (n--) *a++ = c; }
static int  m_cmp(const void *x, const void *y, u32 n)
{
    const u8 *a = x, *b = y;
    while (n--) { if (*a != *b) return (int)*a - (int)*b; a++; b++; }
    return 0;
}

const char *fat_strerror(int c)
{
    switch (c) {
    case FAT_OK: return "ok";                 case FAT_EIO: return "I/O error";
    case FAT_EINVAL: return "invalid";        case FAT_ENOENT: return "not found";
    case FAT_EEXIST: return "already exists"; case FAT_ENOSPC: return "no space";
    case FAT_ENOTDIR: return "not a folder";  case FAT_EISDIR: return "is a folder";
    case FAT_ENOTEMPTY: return "folder not empty"; case FAT_ENAME: return "bad name";
    case FAT_ECORRUPT: return "volume damaged"; case FAT_ENOTFAT16: return "not FAT16";
    case FAT_EPERM: return "read-only";
    }
    return "error";
}

/* ---------- sector I/O ---------- */
static int rd_sec(struct fat_vol *v, u32 lba, u8 *buf)
{
    if (lba >= v->total_sectors) return FAT_EIO;
    return v->dev->read(v->dev->ctx, lba, buf) ? FAT_EIO : FAT_OK;
}
static int wr_sec(struct fat_vol *v, u32 lba, const u8 *buf)
{
    if (lba >= v->total_sectors) return FAT_EIO;
    return v->dev->write(v->dev->ctx, lba, buf) ? FAT_EIO : FAT_OK;
}

static u32 cl_lba(const struct fat_vol *v, u32 cl) { return v->data_lba + (cl - 2) * v->spc; }
static int cl_valid(const struct fat_vol *v, u32 cl) { return cl >= 2 && cl < v->clusters + 2; }

/* ---------- the FAT (one cached sector, write-through to every copy) ---------- */
static int fat_load(struct fat_vol *v, u32 si)
{
    if (v->fat_cached == si) return FAT_OK;
    int r = rd_sec(v, v->fat_lba + si, v->fatbuf);
    if (r) { v->fat_cached = 0xFFFFFFFFu; return r; }
    v->fat_cached = si;
    return FAT_OK;
}

static int fat_get(struct fat_vol *v, u32 cl, u16 *out)
{
    if (cl >= v->clusters + 2) return FAT_ECORRUPT;
    u32 off = cl * 2;
    int r = fat_load(v, off / SEC);
    if (r) return r;
    *out = rd16(v->fatbuf + off % SEC);
    return FAT_OK;
}

static int fat_set(struct fat_vol *v, u32 cl, u16 val)
{
    if (cl >= v->clusters + 2) return FAT_ECORRUPT;
    u32 off = cl * 2, si = off / SEC;
    int r = fat_load(v, si);
    if (r) return r;
    wr16(v->fatbuf + off % SEC, val);
    for (u32 k = 0; k < v->nfats; k++) {
        r = wr_sec(v, v->fat_lba + k * v->fat_sectors + si, v->fatbuf);
        if (r) { v->fat_cached = 0xFFFFFFFFu; return r; }
    }
    return FAT_OK;
}

/* FAT[1] bit 15: 1 = volume was unmounted cleanly. We clear it before the first change. */
static int mark_dirty(struct fat_vol *v)
{
    if (v->dirty_marked) return FAT_OK;
    u16 e;
    int r = fat_get(v, 1, &e);
    if (r) return r;
    r = fat_set(v, 1, (u16)(e & ~0x8000));
    if (r) return r;
    v->dirty_marked = 1;
    return FAT_OK;
}

static int alloc_cluster(struct fat_vol *v, u16 *out)
{
    for (u32 n = 0; n < v->clusters; n++) {
        u32 cl = 2 + (v->hint - 2 + n) % v->clusters;
        u16 e;
        int r = fat_get(v, cl, &e);
        if (r) return r;
        if (e == 0) {
            r = fat_set(v, cl, 0xFFFF);                  /* taken, end of its own chain */
            if (r) return r;
            v->hint = cl + 1 >= v->clusters + 2 ? 2 : cl + 1;
            *out = (u16)cl;
            return FAT_OK;
        }
    }
    return FAT_ENOSPC;
}

static int free_chain(struct fat_vol *v, u16 start)
{
    u32 steps = 0, cl = start;
    while (cl_valid(v, cl)) {
        u16 next;
        int r = fat_get(v, cl, &next);
        if (r) return r;
        r = fat_set(v, cl, 0);
        if (r) return r;
        if (++steps > v->clusters) return FAT_ECORRUPT;
        if (IS_EOC(next)) return FAT_OK;
        cl = next;
    }
    return FAT_ECORRUPT;
}

/* ---------- mount / format ---------- */
static int scavenge(struct fat_vol *v);

int fat_mount(struct fat_vol *v, struct blockdev *dev)
{
    m_set(v, 0, sizeof *v);
    v->dev = dev;
    v->total_sectors = dev->sectors;
    v->fat_cached = 0xFFFFFFFFu;
    if (dev->read(dev->ctx, 0, v->iobuf)) return FAT_EIO;
    const u8 *b = v->iobuf;

    if (b[510] != 0x55 || b[511] != 0xAA) return FAT_EINVAL;
    if (rd16(b + 11) != SEC) return FAT_EINVAL;
    u32 spc = b[13], reserved = rd16(b + 14), nfats = b[16], root_entries = rd16(b + 17);
    u32 total = rd16(b + 19) ? rd16(b + 19) : rd32(b + 32);
    u32 fatsz = rd16(b + 22);
    if (spc == 0 || spc > 128 || (spc & (spc - 1))) return FAT_EINVAL;
    if (reserved < 1 || nfats < 1 || nfats > 2) return FAT_EINVAL;
    if (root_entries == 0 || root_entries % 16) return FAT_EINVAL;
    if (fatsz == 0) return FAT_ENOTFAT16;                              /* FAT32 keeps its FAT size elsewhere */
    if (total == 0 || total > dev->sectors) return FAT_EINVAL;

    u32 root_secs = root_entries / 16;
    if (reserved + nfats * fatsz + root_secs >= total) return FAT_EINVAL;
    u32 clusters = (total - reserved - nfats * fatsz - root_secs) / spc;
    if (clusters < 4085 || clusters > 65524) return FAT_ENOTFAT16;     /* FAT12 or FAT32 by the official rule */
    if (fatsz * SEC < (clusters + 2) * 2) return FAT_ECORRUPT;         /* FAT too small for its clusters */

    v->spc = spc; v->reserved = reserved; v->nfats = nfats; v->root_entries = root_entries;
    v->fat_sectors = fatsz; v->total_sectors = total; v->clusters = clusters;
    v->fat_lba = reserved;
    v->root_lba = reserved + nfats * fatsz;
    v->root_sectors = root_secs;
    v->data_lba = v->root_lba + root_secs;
    v->hint = 2;

    u16 e1;
    int r = fat_get(v, 1, &e1);
    if (r) return r;
    v->was_dirty = !(e1 & 0x8000);
    if (v->was_dirty && nfats == 2) {                    /* a crash may have left the FAT copies different: FAT 1 wins */
        for (u32 si = 0; si < fatsz; si++) {
            r = rd_sec(v, v->fat_lba + si, v->iobuf);
            if (r) return r;
            r = wr_sec(v, v->fat_lba + fatsz + si, v->iobuf);
            if (r) return r;
        }
        v->fat_cached = 0xFFFFFFFFu;
    }
    if (v->was_dirty) {
        v->dirty_marked = 1;                             /* the on-disk flag is already clear; unmount will set it */
        if (scavenge(v)) v->damaged = 1;                 /* give back leaked clusters, or leave everything as it is */
    }
    return FAT_OK;
}

int fat_unmount(struct fat_vol *v)
{
    if (!v->dirty_marked) return FAT_OK;
    u16 e;
    int r = fat_get(v, 1, &e);
    if (r) return r;
    r = fat_set(v, 1, (u16)(e | 0x8000));
    if (r) return r;
    v->dirty_marked = 0;
    return FAT_OK;
}

int fat_format(struct blockdev *dev, const char *label, u32 serial)
{
    u32 T = dev->sectors;
    u32 reserved = 1, nfats = 2, root_entries = 512, root_secs = 32;
    u32 spc, fatsz = 0, clusters = 0;
    if (T < 4200) return FAT_EINVAL;                                   /* too small for 4085 clusters */
    for (spc = 1; spc <= 128; spc *= 2) {
        u32 data = T - reserved - root_secs;
        fatsz = ((data / spc + 2) * 2 + SEC - 1) / SEC;
        clusters = (data - nfats * fatsz) / spc;
        if (clusters <= 65524) break;
    }
    if (spc > 128 || clusters < 4085 || clusters > 65524) return FAT_EINVAL;

    u8 b[SEC];
    m_set(b, 0, SEC);
    b[0] = 0xEB; b[1] = 0x3C; b[2] = 0x90;
    m_copy(b + 3, "DARCY1.0", 8);
    wr16(b + 11, SEC); b[13] = (u8)spc; wr16(b + 14, (u16)reserved); b[16] = (u8)nfats;
    wr16(b + 17, (u16)root_entries);
    if (T < 65536) wr16(b + 19, (u16)T); else wr32(b + 32, T);
    b[21] = 0xF8; wr16(b + 22, (u16)fatsz); wr16(b + 24, 63); wr16(b + 26, 255);
    b[36] = 0x80; b[38] = 0x29; wr32(b + 39, serial);
    m_set(b + 43, ' ', 11);
    if (label) for (int i = 0; i < 11 && label[i]; i++) {
        char c = label[i];
        b[43 + i] = (u8)((c >= 'a' && c <= 'z') ? c - 32 : c);
    } else m_copy(b + 43, "NO NAME", 7);
    m_copy(b + 54, "FAT16   ", 8);
    b[510] = 0x55; b[511] = 0xAA;
    if (dev->write(dev->ctx, 0, b)) return FAT_EIO;

    for (u32 si = 0; si < fatsz; si++) {
        m_set(b, 0, SEC);
        if (si == 0) { wr16(b, 0xFFF8); wr16(b + 2, 0xFFFF); }         /* media, clean flag */
        for (u32 k = 0; k < nfats; k++)
            if (dev->write(dev->ctx, reserved + k * fatsz + si, b)) return FAT_EIO;
    }
    u32 root_lba = reserved + nfats * fatsz;
    for (u32 si = 0; si < root_secs; si++) {
        m_set(b, 0, SEC);
        if (si == 0 && label) {                                        /* volume label entry */
            m_set(b, ' ', 11);
            for (int i = 0; i < 11 && label[i]; i++) {
                char c = label[i];
                b[i] = (u8)((c >= 'a' && c <= 'z') ? c - 32 : c);
            }
            b[11] = 0x08;
            wr16(b + 24, 0x0021);                                      /* 1980-01-01 */
        }
        if (dev->write(dev->ctx, root_lba + si, b)) return FAT_EIO;
    }
    return FAT_OK;
}

/* ---------- directories ---------- */
struct diter { struct fat_vol *v; u16 dir_cl; u32 idx; u16 cl; };

static void diter_init(struct diter *it, struct fat_vol *v, u16 dir_cl)
{
    it->v = v; it->dir_cl = dir_cl; it->idx = 0; it->cl = dir_cl;
}

/* load the next sector of the directory: 1 = loaded, 0 = end, <0 = error */
static int diter_next(struct diter *it, u8 *buf, u32 *lba)
{
    struct fat_vol *v = it->v;
    if (it->dir_cl == 0) {
        if (it->idx >= v->root_sectors) return 0;
        *lba = v->root_lba + it->idx;
    } else {
        if (it->idx > v->clusters * v->spc) return FAT_ECORRUPT;       /* loop in the chain */
        if (it->idx % v->spc == 0) {
            if (it->idx == 0) it->cl = it->dir_cl;
            else {
                u16 nx;
                int r = fat_get(v, it->cl, &nx);
                if (r) return r;
                if (IS_EOC(nx)) return 0;
                if (!cl_valid(v, nx)) return FAT_ECORRUPT;
                it->cl = nx;
            }
            if (!cl_valid(v, it->cl)) return FAT_ECORRUPT;
        }
        *lba = cl_lba(v, it->cl) + it->idx % v->spc;
    }
    it->idx++;
    int r = rd_sec(v, *lba, buf);
    return r ? r : 1;
}

static int e_lfn(const u8 *e)   { return (e[11] & 0x3F) == 0x0F; }
static int e_label(const u8 *e) { return (e[11] & 0x08) && !(e[11] & 0x10); }
static int e_live(const u8 *e)  { return e[0] != 0x00 && e[0] != 0xE5 && !e_lfn(e) && !e_label(e); }

struct hit { u32 lba; u16 off; u8 e[32]; };

static int dir_find(struct fat_vol *v, u16 dir_cl, const u8 *name11, struct hit *h)
{
    struct diter it;
    diter_init(&it, v, dir_cl);
    for (;;) {
        u32 lba;
        int r = diter_next(&it, v->dirbuf, &lba);
        if (r < 0) return r;
        if (r == 0) return FAT_ENOENT;
        for (u16 off = 0; off < SEC; off += 32) {
            const u8 *e = v->dirbuf + off;
            if (e[0] == 0x00) return FAT_ENOENT;                       /* end of the directory */
            if (!e_live(e)) continue;
            if (!m_cmp(e, name11, 11)) {
                h->lba = lba; h->off = off; m_copy(h->e, e, 32);
                return FAT_OK;
            }
        }
    }
}

static int zero_cluster(struct fat_vol *v, u16 cl)
{
    m_set(v->iobuf, 0, SEC);
    for (u32 s = 0; s < v->spc; s++) {
        int r = wr_sec(v, cl_lba(v, cl) + s, v->iobuf);
        if (r) return r;
    }
    return FAT_OK;
}

/* a free 32-byte slot; subdirectories grow by one cluster when full */
static int dir_find_free(struct fat_vol *v, u16 dir_cl, u32 *lba_out, u16 *off_out)
{
    struct diter it;
    diter_init(&it, v, dir_cl);
    for (;;) {
        u32 lba;
        int r = diter_next(&it, v->dirbuf, &lba);
        if (r < 0) return r;
        if (r == 0) break;
        for (u16 off = 0; off < SEC; off += 32) {
            u8 c = v->dirbuf[off];
            if (c == 0x00 || c == 0xE5) { *lba_out = lba; *off_out = off; return FAT_OK; }
        }
    }
    if (dir_cl == 0) return FAT_ENOSPC;                                /* the root directory has a fixed size */
    u16 nc;
    int r = alloc_cluster(v, &nc);                                     /* allocate, clear, and only then link */
    if (r) return r;
    r = zero_cluster(v, nc);
    if (!r) r = fat_set(v, it.cl, nc);
    if (r) { free_chain(v, nc); return r; }
    *lba_out = cl_lba(v, nc); *off_out = 0;
    return FAT_OK;
}

/* ---------- mount-time check: reclaim clusters that no file or folder owns ----------
 * Walks the whole tree and marks every cluster in use. If anything looks wrong (a cluster used twice, a
 * chain into a free cluster, a loop) it stops and frees NOTHING: damaged data is never made worse. */
static u8 scav_map[8192];
static int  map_get(u32 cl) { return (scav_map[cl >> 3] >> (cl & 7)) & 1; }
static void map_set(u32 cl) { scav_map[cl >> 3] |= (u8)(1 << (cl & 7)); }

static int scav_chain(struct fat_vol *v, u32 start)
{
    u32 cl = start, steps = 0;
    for (;;) {
        if (!cl_valid(v, cl) || map_get(cl)) return FAT_ECORRUPT;
        map_set(cl);
        if (++steps > v->clusters) return FAT_ECORRUPT;
        u16 nx;
        int r = fat_get(v, cl, &nx);
        if (r) return r;
        if (IS_EOC(nx)) return FAT_OK;
        if (nx == 0 || nx == 0xFFF7) return FAT_ECORRUPT;
        cl = nx;
    }
}

static int scav_dir(struct fat_vol *v, u16 dir_cl, int depth)
{
    if (depth > 16) return FAT_ECORRUPT;
    u8 buf[SEC];
    struct diter it;
    diter_init(&it, v, dir_cl);
    for (;;) {
        u32 lba;
        int r = diter_next(&it, buf, &lba);
        if (r < 0) return r;
        if (r == 0) return FAT_OK;
        for (u16 off = 0; off < SEC; off += 32) {
            const u8 *e = buf + off;
            if (e[0] == 0x00) return FAT_OK;
            if (!e_live(e)) continue;
            if (dir_cl != 0 && e[0] == '.' && (e[1] == ' ' || (e[1] == '.' && e[2] == ' '))) continue;   /* "." and ".." */
            u32 start = rd16(e + 26);
            if (e[11] & FAT_ATTR_DIR) {
                if (start == 0) return FAT_ECORRUPT;
                r = scav_chain(v, start);
                if (!r) r = scav_dir(v, (u16)start, depth + 1);
                if (r) return r;
            } else if (start) {
                r = scav_chain(v, start);
                if (r) return r;
            }
        }
    }
}

static int scavenge(struct fat_vol *v)
{
    m_set(scav_map, 0, sizeof scav_map);
    int r = scav_dir(v, 0, 0);
    if (r) return r;
    for (u32 cl = 2; cl < v->clusters + 2; cl++) {
        u16 e;
        r = fat_get(v, cl, &e);
        if (r) return r;
        if (e != 0 && e != 0xFFF7 && !map_get(cl)) {
            r = fat_set(v, cl, 0);
            if (r) return r;
            v->reclaimed++;
        }
    }
    return FAT_OK;
}

static void stamp(struct fat_vol *v, u16 *d, u16 *t)
{
    if (v->now) v->now(d, t); else { *d = 0x0021; *t = 0; }
}

static void make_entry(struct fat_vol *v, u8 *e, const u8 *name11, u8 attr, u16 cl, u32 size)
{
    u16 d, t;
    stamp(v, &d, &t);
    m_set(e, 0, 32);
    m_copy(e, name11, 11);
    e[11] = attr;
    wr16(e + 14, t); wr16(e + 16, d); wr16(e + 18, d);
    wr16(e + 22, t); wr16(e + 24, d);
    wr16(e + 26, cl); wr32(e + 28, size);
}

static int put_entry(struct fat_vol *v, u32 lba, u16 off, const u8 *e)
{
    int r = rd_sec(v, lba, v->iobuf);
    if (r) return r;
    m_copy(v->iobuf + off, e, 32);
    return wr_sec(v, lba, v->iobuf);
}

/* mark an entry (and the long-name entries just before it) as deleted; long names go first, so a crash
 * in between leaves a valid file, never an orphan name */
static int dir_remove_entry(struct fat_vol *v, u16 dir_cl, u32 t_lba, u16 t_off)
{
    struct { u32 lba; u16 off; } run[21];
    int n = 0;
    struct diter it;
    diter_init(&it, v, dir_cl);
    for (;;) {
        u32 lba;
        int r = diter_next(&it, v->dirbuf, &lba);
        if (r < 0) return r;
        if (r == 0) return FAT_ECORRUPT;
        for (u16 off = 0; off < SEC; off += 32) {
            const u8 *e = v->dirbuf + off;
            if (lba == t_lba && off == t_off) {
                for (int i = 0; i < n; i++) {
                    r = rd_sec(v, run[i].lba, v->iobuf);
                    if (r) return r;
                    v->iobuf[run[i].off] = 0xE5;
                    r = wr_sec(v, run[i].lba, v->iobuf);
                    if (r) return r;
                }
                r = rd_sec(v, t_lba, v->iobuf);
                if (r) return r;
                v->iobuf[t_off] = 0xE5;
                return wr_sec(v, t_lba, v->iobuf);
            }
            if (e_lfn(e) && e[0] != 0xE5) { if (n < 21) { run[n].lba = lba; run[n].off = off; n++; } }
            else n = 0;
        }
    }
}

/* ---------- paths ---------- */
static int to_name11(const char *s, int len, u8 *out)
{
    m_set(out, ' ', 11);
    if (len == 1 && s[0] == '.') { out[0] = '.'; return FAT_OK; }
    if (len == 2 && s[0] == '.' && s[1] == '.') { out[0] = '.'; out[1] = '.'; return FAT_OK; }
    int base = 0, ext = 0, dot = 0;
    if (len <= 0) return FAT_ENAME;
    for (int i = 0; i < len; i++) {
        char c = s[i];
        if (c == '.') {
            if (dot || i == 0) return FAT_ENAME;
            dot = 1;
            continue;
        }
        if (c >= 'a' && c <= 'z') c = (char)(c - 32);
        int ok = (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
        for (const char *p = "!#$%&'()-@^_`{}~"; *p && !ok; p++) if (*p == c) ok = 1;
        if (!ok) return FAT_ENAME;
        if (!dot) { if (base >= 8) return FAT_ENAME; out[base++] = (u8)c; }
        else      { if (ext >= 3)  return FAT_ENAME; out[8 + ext++] = (u8)c; }
    }
    return base ? FAT_OK : FAT_ENAME;
}

static int next_comp(const char **pp, char *comp, int *len)
{
    const char *p = *pp;
    while (*p == '/' || *p == '\\') p++;
    if (!*p) { *pp = p; return 0; }
    int n = 0;
    while (*p && *p != '/' && *p != '\\') { if (n < 15) comp[n] = *p; n++; p++; }
    *pp = p;
    *len = n;
    return 1;
}

struct pwalk { u16 parent_cl; u8 leaf[11]; int has_leaf; };

/* resolve every component except the last (those must be folders) */
static int path_walk(struct fat_vol *v, const char *path, struct pwalk *w)
{
    u16 cur = 0;
    const char *p = path;
    char comp[16], c2[16];
    int len, l2;
    if (!next_comp(&p, comp, &len)) { w->has_leaf = 0; w->parent_cl = 0; return FAT_OK; }
    for (;;) {
        u8 n11[11];
        if (len > 12) return FAT_ENAME;
        int r = to_name11(comp, len, n11);
        if (r) return r;
        if (!next_comp(&p, c2, &l2)) {
            m_copy(w->leaf, n11, 11); w->parent_cl = cur; w->has_leaf = 1;
            return FAT_OK;
        }
        struct hit h;
        r = dir_find(v, cur, n11, &h);
        if (r) return r;
        if (!(h.e[11] & FAT_ATTR_DIR)) return FAT_ENOTDIR;
        cur = rd16(h.e + 26);                                          /* 0 = the root */
        m_copy(comp, c2, 16);
        len = l2;
    }
}

#define NOLEAF 1      /* lookup(): the folders exist, only the last name is missing (w is valid) */

/* FAT_OK: exists (h filled unless the path is the root); NOLEAF: only the last name is missing;
 * negative: error, including FAT_ENOENT when a folder on the way is missing */
static int lookup(struct fat_vol *v, const char *path, struct pwalk *w, struct hit *h)
{
    int r = path_walk(v, path, w);
    if (r) return r;
    if (!w->has_leaf) return FAT_OK;
    r = dir_find(v, w->parent_cl, w->leaf, h);
    return r == FAT_ENOENT ? NOLEAF : r;
}

static void fmt_info(struct fat_info *o, const u8 *e)
{
    int n = 0;
    for (int i = 0; i < 8 && e[i] != ' '; i++) o->name[n++] = (char)e[i];
    if (e[8] != ' ') {
        o->name[n++] = '.';
        for (int i = 8; i < 11 && e[i] != ' '; i++) o->name[n++] = (char)e[i];
    }
    o->name[n] = 0;
    o->attr = e[11]; o->size = rd32(e + 28); o->cluster = rd16(e + 26);
    o->date = rd16(e + 24); o->time = rd16(e + 22);
}

/* ---------- public operations ---------- */
int fat_stat(struct fat_vol *v, const char *path, struct fat_info *out)
{
    struct pwalk w; struct hit h;
    int r = lookup(v, path, &w, &h);
    if (r == NOLEAF) return FAT_ENOENT;
    if (r) return r;
    if (!w.has_leaf) {
        m_set(out, 0, sizeof *out);
        out->name[0] = '/'; out->attr = FAT_ATTR_DIR;
        return FAT_OK;
    }
    fmt_info(out, h.e);
    return FAT_OK;
}

int fat_readdir(struct fat_vol *v, const char *path, u32 index, struct fat_info *out)
{
    struct pwalk w; struct hit h;
    int r = lookup(v, path, &w, &h);
    if (r == NOLEAF) return FAT_ENOENT;
    if (r) return r;
    u16 dir_cl = 0;
    if (w.has_leaf) {
        if (!(h.e[11] & FAT_ATTR_DIR)) return FAT_ENOTDIR;
        dir_cl = rd16(h.e + 26);
    }
    struct diter it;
    diter_init(&it, v, dir_cl);
    u32 n = 0;
    for (;;) {
        u32 lba;
        r = diter_next(&it, v->dirbuf, &lba);
        if (r < 0) return r;
        if (r == 0) return 0;
        for (u16 off = 0; off < SEC; off += 32) {
            const u8 *e = v->dirbuf + off;
            if (e[0] == 0x00) return 0;
            if (!e_live(e)) continue;
            if (n++ == index) { fmt_info(out, e); return 1; }
        }
    }
}

int fat_read(struct fat_vol *v, const char *path, u32 offset, void *buf, u32 len)
{
    struct pwalk w; struct hit h;
    int r = lookup(v, path, &w, &h);
    if (r == NOLEAF) return FAT_ENOENT;
    if (r) return r;
    if (!w.has_leaf || (h.e[11] & FAT_ATTR_DIR)) return FAT_EISDIR;
    u32 size = rd32(h.e + 28), first = rd16(h.e + 26);
    if (offset >= size || len == 0) return 0;
    if (len > size - offset) len = size - offset;
    if (!cl_valid(v, first)) return FAT_ECORRUPT;

    u32 cb = v->spc * SEC, cl = first;
    for (u32 i = 0; i < offset / cb; i++) {                            /* skip whole clusters */
        u16 nx;
        r = fat_get(v, cl, &nx);
        if (r) return r;
        if (IS_EOC(nx) || !cl_valid(v, nx)) return FAT_ECORRUPT;
        cl = nx;
    }
    u8 *dst = buf;
    u32 done = 0, pos = offset % cb;
    while (done < len) {
        r = rd_sec(v, cl_lba(v, cl) + pos / SEC, v->iobuf);
        if (r) return r;
        u32 so = pos % SEC, n = SEC - so;
        if (n > len - done) n = len - done;
        m_copy(dst + done, v->iobuf + so, n);
        done += n; pos += n;
        if (pos >= cb && done < len) {
            u16 nx;
            r = fat_get(v, cl, &nx);
            if (r) return r;
            if (IS_EOC(nx) || !cl_valid(v, nx)) return FAT_ECORRUPT;   /* the size claims more than the chain holds */
            cl = nx; pos = 0;
        }
    }
    return (int)done;
}

/* Replace-whole-file. Order: new data and chain first, then the one directory sector that switches over,
 * then the old chain is freed. A crash leaves the old file, the new file, or leaked clusters, never a mix. */
int fat_write_file(struct fat_vol *v, const char *path, const void *data, u32 len)
{
    struct pwalk w; struct hit h;
    int r = lookup(v, path, &w, &h);
    int exists = (r == FAT_OK);
    if (r < 0) return r;                                               /* e.g. a folder on the way does not exist */
    if (!w.has_leaf) return FAT_EISDIR;
    if (exists && (h.e[11] & FAT_ATTR_DIR)) return FAT_EISDIR;
    if (exists && (h.e[11] & FAT_ATTR_RO)) return FAT_EPERM;
    if (w.leaf[0] == '.') return FAT_ENAME;
    r = mark_dirty(v);
    if (r) return r;

    u32 slot_lba = 0; u16 slot_off = 0;
    if (!exists) {
        r = dir_find_free(v, w.parent_cl, &slot_lba, &slot_off);
        if (r) return r;
    }

    u32 cb = v->spc * SEC, need = (len + cb - 1) / cb;
    u16 first = 0, prev = 0;
    for (u32 i = 0; i < need; i++) {
        u16 c;
        r = alloc_cluster(v, &c);
        if (r) { if (first) free_chain(v, first); return r; }            /* e.g. disk full: give everything back */
        if (prev) {
            r = fat_set(v, prev, c);
            if (r) { fat_set(v, c, 0); free_chain(v, first); return r; }
        } else first = c;
        prev = c;
    }

    const u8 *src = data;
    u32 left = len;
    u16 cl = first;
    while (left) {
        for (u32 s = 0; s < v->spc && left; s++) {
            u32 n = left < SEC ? left : SEC;
            m_copy(v->iobuf, src, n);
            if (n < SEC) m_set(v->iobuf + n, 0, SEC - n);
            r = wr_sec(v, cl_lba(v, cl) + s, v->iobuf);
            if (r) { free_chain(v, first); return r; }
            src += n; left -= n;
        }
        if (left) {
            u16 nx;
            r = fat_get(v, cl, &nx);
            if (r) { free_chain(v, first); return r; }
            cl = nx;
        }
    }

    u8 e[32];
    if (exists) {
        u16 d, t;
        stamp(v, &d, &t);
        m_copy(e, h.e, 32);
        wr16(e + 26, first); wr32(e + 28, len); wr16(e + 20, 0);
        wr16(e + 22, t); wr16(e + 24, d); wr16(e + 18, d);
        e[11] |= FAT_ATTR_ARC;
        r = put_entry(v, h.lba, h.off, e);
    } else {
        make_entry(v, e, w.leaf, FAT_ATTR_ARC, first, len);
        r = put_entry(v, slot_lba, slot_off, e);
    }
    if (r) { if (first) free_chain(v, first); return r; }

    if (exists && rd16(h.e + 26)) {
        r = free_chain(v, rd16(h.e + 26));                             /* old data: only now */
        if (r) return r;
    }
    return FAT_OK;
}

int fat_delete(struct fat_vol *v, const char *path)
{
    struct pwalk w; struct hit h;
    int r = lookup(v, path, &w, &h);
    if (r == NOLEAF) return FAT_ENOENT;
    if (r) return r;
    if (!w.has_leaf || (h.e[11] & FAT_ATTR_DIR)) return FAT_EISDIR;
    if (h.e[11] & FAT_ATTR_RO) return FAT_EPERM;
    r = mark_dirty(v);
    if (r) return r;
    u16 first = rd16(h.e + 26);
    r = dir_remove_entry(v, w.parent_cl, h.lba, h.off);                /* the name first ... */
    if (r) return r;
    return first ? free_chain(v, first) : FAT_OK;                      /* ... then the space */
}

int fat_mkdir(struct fat_vol *v, const char *path)
{
    struct pwalk w; struct hit h;
    int r = lookup(v, path, &w, &h);
    if (r == FAT_OK) return FAT_EEXIST;
    if (r < 0) return r;
    if (w.leaf[0] == '.') return FAT_ENAME;
    r = mark_dirty(v);
    if (r) return r;

    u32 slot_lba; u16 slot_off;
    r = dir_find_free(v, w.parent_cl, &slot_lba, &slot_off);
    if (r) return r;
    u16 nc;
    r = alloc_cluster(v, &nc);
    if (r) return r;
    r = zero_cluster(v, nc);
    if (r) { free_chain(v, nc); return r; }

    u8 dot[11], dotdot[11];
    m_set(dot, ' ', 11); dot[0] = '.';
    m_set(dotdot, ' ', 11); dotdot[0] = '.'; dotdot[1] = '.';
    m_set(v->iobuf, 0, SEC);
    make_entry(v, v->iobuf, dot, FAT_ATTR_DIR, nc, 0);
    make_entry(v, v->iobuf + 32, dotdot, FAT_ATTR_DIR, w.parent_cl, 0);
    r = wr_sec(v, cl_lba(v, nc), v->iobuf);
    if (r) { free_chain(v, nc); return r; }

    u8 e[32];
    make_entry(v, e, w.leaf, FAT_ATTR_DIR, nc, 0);
    r = put_entry(v, slot_lba, slot_off, e);                           /* the folder appears last */
    if (r) free_chain(v, nc);
    return r;
}

int fat_rmdir(struct fat_vol *v, const char *path)
{
    struct pwalk w; struct hit h;
    int r = lookup(v, path, &w, &h);
    if (r == NOLEAF) return FAT_ENOENT;
    if (r) return r;
    if (!w.has_leaf || !(h.e[11] & FAT_ATTR_DIR)) return FAT_ENOTDIR;
    if (w.leaf[0] == '.') return FAT_ENAME;
    u16 dcl = rd16(h.e + 26);

    struct diter it;
    diter_init(&it, v, dcl);
    for (;;) {                                                         /* must contain only "." and ".." */
        u32 lba;
        r = diter_next(&it, v->dirbuf, &lba);
        if (r < 0) return r;
        if (r == 0) break;
        int end = 0;
        for (u16 off = 0; off < SEC && !end; off += 32) {
            const u8 *e = v->dirbuf + off;
            if (e[0] == 0x00) { end = 1; break; }
            if (!e_live(e)) continue;
            if (e[0] == '.' && (e[1] == ' ' || (e[1] == '.' && e[2] == ' '))) continue;
            return FAT_ENOTEMPTY;
        }
        if (end) break;
    }
    r = mark_dirty(v);
    if (r) return r;
    r = dir_remove_entry(v, w.parent_cl, h.lba, h.off);
    if (r) return r;
    return dcl ? free_chain(v, dcl) : FAT_OK;
}

int fat_free_clusters(struct fat_vol *v, u32 *free_out)
{
    u32 n = 0;
    for (u32 cl = 2; cl < v->clusters + 2; cl++) {
        u16 e;
        int r = fat_get(v, cl, &e);
        if (r) return r;
        if (e == 0) n++;
    }
    *free_out = n;
    return FAT_OK;
}
