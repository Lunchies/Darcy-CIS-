#include "reset.h"
#include "config.h"

static int same(const char *a, const char *b)
{
    for (;; a++, b++) {
        char x = *a, y = *b;
        if (x >= 'a' && x <= 'z') x = (char)(x - 32);
        if (y >= 'a' && y <= 'z') y = (char)(y - 32);
        if (x != y) return 0;
        if (!x) return 1;
    }
}

static int join(char *out, int cap, const char *dir, const char *name)
{
    int k = 0;
    for (int i = 0; dir[i] && k < cap - 2; i++) out[k++] = dir[i];
    if (k == 0 || out[k - 1] != '/') out[k++] = '/';
    for (int i = 0; name[i] && k < cap - 1; i++) out[k++] = name[i];
    out[k] = 0;
    return k;
}

/* erase what is inside dir; keep_wall: the root's WALL folder stays. Scans from the start after every deletion (indexes move). */
static int wipe(struct fat_vol *v, const char *dir, int root, int depth)
{
    int err = 0;
    for (int guard = 0; guard < 4096; guard++) {
        struct fat_info fi;
        int found = 0;
        for (u32 i = 0;; i++) {
            int r = fat_readdir(v, dir, i, &fi);
            if (r <= 0) break;
            if (fi.name[0] == '.') continue;
            if (root && (fi.attr & FAT_ATTR_DIR) && same(fi.name, "WALL")) continue;
            found = 1; break;
        }
        if (!found) break;
        char p[64];
        join(p, sizeof p, dir, fi.name);
        int r;
        if (fi.attr & FAT_ATTR_DIR) {
            if (depth < 8) r = wipe(v, p, 0, depth + 1); else r = -1;
            if (r < 0) err = r;
            r = fat_rmdir(v, p);
        } else r = fat_delete(v, p);
        if (r < 0) { err = r; break; }                      /* something that cannot go (read-only...): stop instead of looping */
    }
    return err;
}

int factory_reset(struct fat_vol *v)
{
    if (!v) return FAT_EINVAL;
    int e = wipe(v, "/", 1, 0);
    int w = fat_write_file(v, CFG_FILE, "oobe=pending\n", 13);
    return e < 0 ? e : (w < 0 ? w : 0);
}
