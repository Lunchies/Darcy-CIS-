#include "account.h"
#include "config.h"
#include "sha256.h"

static char nm[CFG_VAL];

static int slen(const char *s) { int n = 0; while (s[n]) n++; return n; }
static int same_ci(const char *a, const char *b)
{
    for (;; a++, b++) {
        char x = *a, y = *b;
        if (x >= 'A' && x <= 'Z') x = (char)(x + 32);
        if (y >= 'A' && y <= 'Z') y = (char)(y + 32);
        if (x != y) return 0;
        if (!x) return 1;
    }
}

void account_hash(const char *salt, const char *user, const char *pw, char out[33])
{
    u8 buf[96], d[32];
    u32 n = 0;
    for (int i = 0; salt[i] && n < 40; i++) buf[n++] = (u8)salt[i];
    buf[n++] = 0;
    for (int i = 0; user[i] && n < 70; i++) buf[n++] = (u8)((user[i] >= 'A' && user[i] <= 'Z') ? user[i] + 32 : user[i]);
    buf[n++] = 0;
    for (int i = 0; pw[i] && n < 90; i++) buf[n++] = (u8)pw[i];
    sha256(buf, n, d);
    for (int r = 1; r < 2000; r++) {                               /* a slow hash makes guessing slower, too */
        u8 t[64 + 32];
        for (int i = 0; i < 32; i++) t[i] = d[i];
        for (int i = 0; i < 32; i++) t[32 + i] = buf[i % (int)n];
        sha256(t, 64, d);
    }
    static const char hex[] = "0123456789abcdef";
    for (int i = 0; i < 16; i++) { out[2 * i] = hex[d[i] >> 4]; out[2 * i + 1] = hex[d[i] & 15]; }
    out[32] = 0;
}

static void make_salt(u32 seed, char out[17])
{
    u8 d[32], in[8];
    for (int i = 0; i < 4; i++) { in[i] = (u8)(seed >> (8 * i)); in[4 + i] = (u8)(0x5a ^ (seed >> (8 * i))); }
    sha256(in, 8, d);
    static const char hex[] = "0123456789abcdef";
    for (int i = 0; i < 8; i++) { out[2 * i] = hex[d[i] >> 4]; out[2 * i + 1] = hex[d[i] & 15]; }
    out[16] = 0;
}

int account_exists(void) { char v[CFG_VAL]; return cfg_get("account", v, sizeof v) && v[0] == 'o' && v[1] == 'n'; }
int account_has_password(void) { char v[CFG_VAL]; return account_exists() && cfg_get("pwhash", v, sizeof v) && v[0]; }
const char *account_name(void) { nm[0] = 0; if (account_exists()) cfg_get("user", nm, sizeof nm); return nm; }
int account_hint(char *out, int n) { out[0] = 0; return account_exists() && cfg_get("hint", out, n) && out[0]; }

static int store(const char *user, const char *pw, const char *hint, u32 seed)
{
    int r = 0;
    if (user && *user) r |= cfg_set("user", user);
    if (pw && *pw) {
        char salt[17], h[33];
        make_salt(seed, salt);
        account_hash(salt, user, pw, h);
        r |= cfg_set("pwsalt", salt); r |= cfg_set("pwhash", h);
        r |= cfg_set("hint", hint && *hint ? hint : 0);
    } else { r |= cfg_set("pwsalt", 0); r |= cfg_set("pwhash", 0); r |= cfg_set("hint", 0); }
    r |= cfg_set("account", "on");
    return r ? -1 : 0;
}

int account_create(const char *user, const char *pw, const char *hint, u32 seed) { return store(user, pw, hint, seed); }

int account_check(const char *user, const char *pw)
{
    if (!account_exists()) return 0;
    char n[CFG_VAL];
    n[0] = 0; cfg_get("user", n, sizeof n);
    if (!same_ci(n, user)) return 0;
    char hv[CFG_VAL], salt[CFG_VAL], h[33];
    if (!cfg_get("pwhash", hv, sizeof hv) || !hv[0]) return pw[0] == 0;       /* no password: only the empty one fits */
    if (!cfg_get("pwsalt", salt, sizeof salt)) return 0;
    account_hash(salt, n, pw, h);
    int diff = 0;
    for (int i = 0; i < 32; i++) diff |= h[i] ^ hv[i];
    return diff == 0 && slen(hv) == 32;
}

int account_change(const char *old_pw, const char *new_pw, const char *hint, u32 seed)
{
    char n[CFG_VAL];
    n[0] = 0; cfg_get("user", n, sizeof n);
    if (!account_check(n, old_pw)) return 1;
    return store(n, new_pw, hint, seed);
}

int account_remove(const char *pw)
{
    char n[CFG_VAL];
    n[0] = 0; cfg_get("user", n, sizeof n);
    if (!account_check(n, pw)) return 1;
    int r = cfg_set("account", 0) | cfg_set("pwsalt", 0) | cfg_set("pwhash", 0) | cfg_set("hint", 0);
    return r ? -1 : 0;
}
