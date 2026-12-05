#include "config.h"
#include "fat16.h"
#include "fs.h"

static int keyat(const char *t, int len, int i, const char *key)           /* does the line at i start with "key=" ? */
{
    int k = 0;
    for (; key[k]; k++) if (i + k >= len || t[i + k] != key[k]) return 0;
    return i + k < len && t[i + k] == '=';
}

int cfg_text_get(const char *t, int len, const char *key, char *out, int n)
{
    for (int i = 0; i < len;) {
        if (keyat(t, len, i, key)) {
            int j = i; while (key[j - i]) j++;
            j++;                                                      /* past '=' */
            int k = 0;
            while (j < len && t[j] != '\n' && t[j] != '\r' && k < n - 1) out[k++] = t[j++];
            while (k > 0 && out[k - 1] == ' ') k--;
            out[k] = 0;
            return 1;
        }
        while (i < len && t[i] != '\n') i++;
        i++;
    }
    return 0;
}

int cfg_text_set(char *t, int len, int cap, const char *key, const char *val)
{
    char tmp[CFG_MAX + 1]; int m = 0;
    for (int i = 0; i < len;) {                                       /* copy every line except the key's */
        int e = i; while (e < len && t[e] != '\n') e++;
        int skip = keyat(t, len, i, key);
        if (!skip && e > i) { for (int j = i; j < e && m < CFG_MAX; j++) tmp[m++] = t[j]; if (m < CFG_MAX) tmp[m++] = '\n'; }
        i = e + 1;
    }
    if (val) {
        for (int j = 0; key[j] && m < CFG_MAX; j++) tmp[m++] = key[j];
        if (m < CFG_MAX) tmp[m++] = '=';
        for (int j = 0; val[j] && val[j] != '\n' && m < CFG_MAX; j++) tmp[m++] = val[j];
        if (m < CFG_MAX) tmp[m++] = '\n';
    }
    if (m > cap || m >= CFG_MAX) return -1;
    for (int j = 0; j < m; j++) t[j] = tmp[j];
    return m;
}

static int load(char *text)                                            /* the file, or 0 bytes */
{
    struct fat_vol *v = fs_vol();
    if (!v) return 0;
    int got = fat_read(v, CFG_FILE, 0, text, CFG_MAX);
    return got > 0 ? got : 0;
}

int cfg_get(const char *key, char *out, int n)
{
    char text[CFG_MAX + 1];
    int len = load(text);
    return cfg_text_get(text, len, key, out, n);
}

int cfg_set(const char *key, const char *val)
{
    if (fs_kind() != FS_IDE) return -1;
    struct fat_vol *v = fs_vol();
    if (!v) return -1;
    char text[CFG_MAX + 1];
    int len = load(text);
    len = cfg_text_set(text, len, CFG_MAX, key, val);
    if (len < 0) return -2;
    return fat_write_file(v, CFG_FILE, text, (u32)len) == FAT_OK ? 0 : -3;
}
