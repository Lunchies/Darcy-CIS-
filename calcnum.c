#include "calcnum.h"

typedef unsigned long long u64;
typedef unsigned int u32;
#define LIM  1000000000000000ULL       /* 1e15 */
#define LOW  100000000000000ULL        /* 1e14 */
static int err;                        /* first error of an evaluation */
static void fail(int e) { if (!err) err = e; }

/* ---------- 64 by 32 bit division without libgcc: the CPU's own divl ---------- */
static u32 divl(u32 hi, u32 lo, u32 d, u32 *rem)             /* (hi:lo) / d, needs hi < d */
{
    u32 q, r;
    __asm__("divl %4" : "=a"(q), "=d"(r) : "0"(lo), "1"(hi), "r"(d) : "cc");
    *rem = r;
    return q;
}
static u64 divu(u64 n, u32 d, u32 *rem)
{
    u32 hi = (u32)(n >> 32), lo = (u32)n, r1 = hi % d, qh = hi / d, r2;
    u32 ql = divl(r1, lo, d, &r2);
    if (rem) *rem = r2;
    return ((u64)qh << 32) | ql;
}

/* ---------- normalised numbers ---------- */
static void norm(cn *r, u64 mag, int neg, int e)
{
    if (mag == 0) { r->m = 0; r->e = 0; return; }
    while (mag >= LIM) { u32 rem; mag = divu(mag, 10, &rem); if (rem >= 5) mag++; e++; }
    while (mag < LOW) { mag *= 10; e--; }
    if (mag >= LIM) { mag = LOW; e++; }
    if (e + 15 > 100) { fail(CE_RANGE); r->m = LOW; r->e = 85; return; }
    if (e + 15 < -100) { r->m = 0; r->e = 0; return; }
    r->m = neg ? -(long long)mag : (long long)mag; r->e = e;
}
static u64 mag(const cn *a) { return a->m < 0 ? (u64)(-a->m) : (u64)a->m; }
int cn_is_zero(const cn *v) { return v->m == 0; }
void cn_set_int(cn *r, long long v) { norm(r, v < 0 ? (u64)(-v) : (u64)v, v < 0, 0); }
static cn mk(long long m, int e) { cn r; norm(&r, m < 0 ? (u64)(-m) : (u64)m, m < 0, e); return r; }
static cn neg(cn a) { a.m = -a.m; return a; }
static int sgn(const cn *a) { return a->m > 0 ? 1 : a->m < 0 ? -1 : 0; }
static int mx(const cn *a) { return a->e + 15; }            /* |a| < 10^mx */

static cn add(cn a, cn b)
{
    if (a.m == 0) return b;
    if (b.m == 0) return a;
    if (a.e < b.e) { cn t = a; a = b; b = t; }
    int diff = a.e - b.e;
    if (diff > 19) return a;
    long long am = a.m; int ae = a.e;
    for (int i = 0; i < 3 && diff > 0; i++) { am *= 10; ae--; diff--; }
    long long bm = b.m;
    while (diff > 0) { u32 rem; u64 q = divu((u64)(bm < 0 ? -bm : bm), 10, &rem); if (rem >= 5) q++; bm = bm < 0 ? -(long long)q : (long long)q; diff--; }
    long long s = am + bm;
    cn r; norm(&r, s < 0 ? (u64)(-s) : (u64)s, s < 0, ae);
    return r;
}
static cn sub(cn a, cn b) { return add(a, neg(b)); }

static cn mul(cn a, cn b)
{
    if (a.m == 0 || b.m == 0) { cn z = { 0, 0 }; return z; }
    u64 ma = mag(&a), mb = mag(&b);
    u64 a0 = ma & 0xffffffffULL, a1 = ma >> 32, b0 = mb & 0xffffffffULL, b1 = mb >> 32;
    u64 p00 = a0 * b0, p01 = a0 * b1, p10 = a1 * b0, p11 = a1 * b1;
    u64 mid = (p00 >> 32) + (p01 & 0xffffffffULL) + (p10 & 0xffffffffULL);
    u64 lo = (p00 & 0xffffffffULL) | (mid << 32);
    u64 hi = p11 + (p01 >> 32) + (p10 >> 32) + (mid >> 32);
    int e = a.e + b.e;
    while (hi != 0 || lo >= 1000000000000000000ULL) {                    /* divide the 128 bits by 10 until they fit */
        u32 l[4] = { (u32)(hi >> 32), (u32)hi, (u32)(lo >> 32), (u32)lo }, rem = 0;
        for (int i = 0; i < 4; i++) { u32 q = divl(rem, l[i], 10u, &rem); l[i] = q; }
        hi = ((u64)l[0] << 32) | l[1]; lo = ((u64)l[2] << 32) | l[3]; e += 1;
    }
    cn r; norm(&r, lo, (a.m < 0) != (b.m < 0), e);
    return r;
}

static cn dvd(cn a, cn b)
{
    cn z = { 0, 0 };
    if (b.m == 0) { fail(CE_DIV0); return z; }
    if (a.m == 0) return z;
    u64 rem = mag(&a), d = mag(&b), q = 0;
    while (rem >= d) { rem -= d; q++; }
    for (int i = 0; i < 16; i++) { rem *= 10; u64 dg = 0; while (rem >= d) { rem -= d; dg++; } q = q * 10 + dg; }
    if (rem * 2 >= d) q++;
    cn r; norm(&r, q, (a.m < 0) != (b.m < 0), a.e - b.e - 16);
    return r;
}

static int cmp(cn a, cn b) { cn d = sub(a, b); return sgn(&d); }
static int tiny(cn delta, cn ref)                         /* delta no longer matters next to ref */
{
    if (delta.m == 0) return 1;
    if (ref.m == 0) return mx(&delta) < -100;
    return mx(&delta) <= mx(&ref) - 16;
}
static cn absn(cn a) { if (a.m < 0) a.m = -a.m; return a; }

/* integer part of a (as long as |a| < 1e18); *exact = 1 when a is a whole number */
static long long to_ll(cn a, int *exact)
{
    if (exact) *exact = 1;
    if (a.m == 0) return 0;
    u64 m = mag(&a); int e = a.e;
    if (e > 3) { if (exact) *exact = 1; fail(CE_RANGE); return 0; }
    while (e > 0) { m *= 10; e--; }
    while (e < 0) { if (m == 0) break; u32 rem; m = divu(m, 10, &rem); if (rem && exact) *exact = 0; e++; }
    return a.m < 0 ? -(long long)m : (long long)m;
}
static cn round_n(cn a) { cn h = mk(5, -1); int ex; long long v = to_ll(a.m < 0 ? sub(a, h) : add(a, h), &ex); return mk(v, 0); }

/* ---------- constants (15 digits) ---------- */
static cn PI_, TWO_PI_, HALF_PI_, LN2_, LN10_, ONE_, TWO_, ZERO_;
static void consts(void)
{
    ONE_ = mk(1, 0); TWO_ = mk(2, 0); ZERO_.m = 0; ZERO_.e = 0;
    PI_ = mk(314159265358979LL, -14); TWO_PI_ = mk(628318530717959LL, -14); HALF_PI_ = mk(157079632679490LL, -14);
    LN2_ = mk(693147180559945LL, -15); LN10_ = mk(230258509299405LL, -14);
}

/* ---------- functions ---------- */
static cn f_sqrt(cn a)
{
    if (a.m < 0) { fail(CE_DOMAIN); return ZERO_; }
    if (a.m == 0) return a;
    int h = mx(&a); h = h >= 0 ? h / 2 : -((-h + 1) / 2);
    cn x = mk(1, h);
    for (int i = 0; i < 80; i++) {
        cn xn = mul(add(x, dvd(a, x)), mk(5, -1));
        cn d = sub(xn, x); x = xn;
        if (tiny(d, x)) break;
    }
    return x;
}

static cn f_exp(cn x)
{
    if (cmp(x, mk(230, 0)) > 0) { fail(CE_RANGE); return ZERO_; }
    if (cmp(x, mk(-230, 0)) < 0) return ZERO_;
    int ex; long long k = to_ll(round_n(dvd(x, LN2_)), &ex);
    cn r = sub(x, mul(mk(k, 0), LN2_));
    cn term = ONE_, sum = ONE_;
    for (int i = 1; i < 60; i++) { term = dvd(mul(term, r), mk(i, 0)); sum = add(sum, term); if (tiny(term, sum)) break; }
    cn two = k >= 0 ? TWO_ : mk(5, -1);
    for (long long i = k < 0 ? -k : k; i > 0; i--) sum = mul(sum, two);
    return sum;
}

static cn f_ln(cn x)
{
    if (x.m <= 0) { fail(CE_DOMAIN); return ZERO_; }
    int n10 = mx(&x) - 1;
    cn y = mk(x.m, x.e - n10);                              /* 1 <= y < 10 */
    int k = 0;
    while (cmp(y, mk(15, -1)) > 0) { y = mul(y, mk(5, -1)); k++; }
    cn z = dvd(sub(y, ONE_), add(y, ONE_)), z2 = mul(z, z), p = z, sum = z;
    for (int i = 1; i < 80; i++) { p = mul(p, z2); cn t = dvd(p, mk(2 * i + 1, 0)); sum = add(sum, t); if (tiny(t, sum)) break; }
    sum = mul(sum, TWO_);
    return add(add(sum, mul(mk(k, 0), LN2_)), mul(mk(n10, 0), LN10_));
}

static cn ipow(cn x, long long n)
{
    int inv = n < 0; if (inv) n = -n;
    cn r = ONE_;
    while (n > 0) { if (n & 1) r = mul(r, x); n >>= 1; if (n) x = mul(x, x); }
    return inv ? dvd(ONE_, r) : r;
}
static cn f_pow(cn x, cn y)
{
    if (y.m == 0) return ONE_;
    int ex; long long n = 0;
    if (mx(&y) <= 7) n = to_ll(y, &ex); else ex = 0;
    if (ex && n >= -100000 && n <= 100000) { if (x.m == 0 && n < 0) { fail(CE_DIV0); return ZERO_; } return ipow(x, n); }
    if (x.m == 0) { if (sgn(&y) > 0) return ZERO_; fail(CE_DIV0); return ZERO_; }
    if (x.m < 0) { fail(CE_DOMAIN); return ZERO_; }
    return f_exp(mul(y, f_ln(x)));
}

static cn f_fact(cn x)
{
    int ex; long long n = to_ll(x, &ex);
    if (!ex || n < 0 || n > 69) { fail(n > 69 ? CE_RANGE : CE_DOMAIN); return ZERO_; }
    cn r = ONE_;
    for (long long i = 2; i <= n; i++) r = mul(r, mk(i, 0));
    return r;
}

static void sincos_rad(cn x, cn *s, cn *c)                  /* x in radians */
{
    if (x.m == 0) { *s = ZERO_; *c = ONE_; return; }
    if (mx(&x) > 9) { fail(CE_RANGE); *s = *c = ZERO_; return; }
    int ex; long long n = to_ll(round_n(dvd(x, TWO_PI_)), &ex);
    cn r = sub(x, mul(mk(n, 0), TWO_PI_)), r2 = mul(r, r);
    cn t = r, sum = r;
    for (int i = 1; i < 60; i++) { t = dvd(mul(t, neg(r2)), mk((2 * i) * (2 * i + 1), 0)); sum = add(sum, t); if (tiny(t, sum)) break; }
    *s = sum;
    t = ONE_; sum = ONE_;
    for (int i = 1; i < 60; i++) { t = dvd(mul(t, neg(r2)), mk((2 * i - 1) * (2 * i), 0)); sum = add(sum, t); if (tiny(t, sum)) break; }
    *c = sum;
}
/* sin and cos of an angle in the current unit; whole quarter turns are exact in degrees */
static void trig(cn x, int deg, cn *s, cn *c)
{
    if (!deg) { sincos_rad(x, s, c); return; }
    int ex; cn h = mk(360, 0);
    long long n = to_ll(dvd(x, h), &ex);
    cn r = sub(x, mul(mk(n, 0), h));
    if (r.m < 0) r = add(r, h);
    long long q = to_ll(r, &ex);
    if (ex && q % 90 == 0) {
        static const int S[4] = { 0, 1, 0, -1 }, C[4] = { 1, 0, -1, 0 };
        *s = mk(S[(q / 90) & 3], 0); *c = mk(C[(q / 90) & 3], 0);
        return;
    }
    sincos_rad(dvd(mul(r, PI_), mk(180, 0)), s, c);
}
static cn f_atan(cn x)                                       /* radians */
{
    int neg_ = x.m < 0; if (neg_) x = neg(x);
    int inv = cmp(x, ONE_) > 0;
    if (inv) x = dvd(ONE_, x);
    for (int i = 0; i < 3; i++) x = dvd(x, add(ONE_, f_sqrt(add(ONE_, mul(x, x)))));
    cn x2 = mul(x, x), p = x, sum = x;
    for (int i = 1; i < 60; i++) { p = mul(p, neg(x2)); cn t = dvd(p, mk(2 * i + 1, 0)); sum = add(sum, t); if (tiny(t, sum)) break; }
    sum = mul(sum, mk(8, 0));
    if (inv) sum = sub(HALF_PI_, sum);
    return neg_ ? neg(sum) : sum;
}
static cn f_asin(cn x)
{
    cn a = absn(x); int c = cmp(a, ONE_);
    if (c > 0) { fail(CE_DOMAIN); return ZERO_; }
    if (c == 0) return x.m < 0 ? neg(HALF_PI_) : HALF_PI_;
    return f_atan(dvd(x, f_sqrt(sub(ONE_, mul(x, x)))));
}

/* ---------- the parser ---------- */
static const char *p;
static int deg_mode, depth;
static cn ans_v;

static int lc(char c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
static void skip(void) { while (*p == ' ') p++; }
static int word(const char *w)                              /* the word at p (case-insensitive, not followed by a letter) */
{
    int i = 0;
    while (w[i]) { if (lc(p[i]) != w[i]) return 0; i++; }
    char c = lc(p[i]);
    if (c >= 'a' && c <= 'z') return 0;
    p += i; return 1;
}
static cn expr(void);
static cn unary(void);

static int starts_factor(void)
{
    skip();
    char c = lc(*p);
    return (c >= '0' && c <= '9') || c == '.' || c == '(' || (c >= 'a' && c <= 'z' && !(c == 'm' && lc(p[1]) == 'o' && lc(p[2]) == 'd'));
}

static cn number(void)
{
    u64 m = 0; int e = 0, digits = 0, seen = 0, dot = 0;
    while ((*p >= '0' && *p <= '9') || *p == '.') {
        if (*p == '.') { if (dot) { fail(CE_SYNTAX); break; } dot = 1; p++; continue; }
        seen = 1;
        if (digits < 17) { m = m * 10 + (u64)(*p - '0'); if (m) digits++; if (dot) e--; }
        else if (!dot) e++;
        p++;
    }
    if (!seen) { fail(CE_SYNTAX); return ZERO_; }
    cn r; norm(&r, m, 0, e);
    return r;
}

static cn primary(void)
{
    cn z = ZERO_;
    skip();
    if (++depth > 30) { fail(CE_SYNTAX); depth--; return z; }
    cn r = z;
    char c = lc(*p);
    if ((c >= '0' && c <= '9') || c == '.') r = number();
    else if (c == '(') {
        p++; r = expr(); skip();
        if (*p == ')') p++;                                  /* a missing ) at the end is forgiven */
        else if (*p) fail(CE_SYNTAX);
    } else if (c >= 'a' && c <= 'z') {
        static const char *fn[] = { "asin", "acos", "atan", "sqrt", "sin", "cos", "tan", "log", "ln", "exp", "abs" };
        int k = -1;
        for (int i = 0; i < 11 && k < 0; i++) { const char *w = fn[i]; int j = 0; while (w[j] && lc(p[j]) == w[j]) j++; if (!w[j] && lc(p[j]) < 'a') { k = i; p += j; } else if (!w[j] && (lc(p[j]) < 'a' || lc(p[j]) > 'z')) { k = i; p += j; } }
        if (k >= 0) {
            skip();
            if (*p != '(') { fail(CE_SYNTAX); depth--; return z; }
            p++; cn a = expr(); skip();
            if (*p == ')') p++; else if (*p) fail(CE_SYNTAX);
            cn s, co;
            switch (k) {
            case 0: r = f_asin(a); if (deg_mode) r = dvd(mul(r, mk(180, 0)), PI_); break;
            case 1: r = sub(HALF_PI_, f_asin(a)); if (deg_mode) r = dvd(mul(r, mk(180, 0)), PI_); break;
            case 2: r = f_atan(a); if (deg_mode) r = dvd(mul(r, mk(180, 0)), PI_); break;
            case 3: r = f_sqrt(a); break;
            case 4: trig(a, deg_mode, &s, &co); r = s; break;
            case 5: trig(a, deg_mode, &s, &co); r = co; break;
            case 6: trig(a, deg_mode, &s, &co); if (mx(&co) < -10 || co.m == 0) { fail(CE_DOMAIN); r = ZERO_; } else r = dvd(s, co); break;
            case 7: r = dvd(f_ln(a), LN10_); break;
            case 8: r = f_ln(a); break;
            case 9: r = f_exp(a); break;
            default: r = absn(a); break;
            }
        } else if (word("pi")) r = PI_;
        else if (word("ans")) r = ans_v;
        else if (word("e")) r = f_exp(ONE_);
        else fail(CE_SYNTAX);
    } else fail(CE_SYNTAX);
    for (;;) {                                               /* factorial */
        skip();
        if (*p == '!') { p++; r = f_fact(r); } else break;
    }
    depth--;
    return r;
}

static cn power(void)
{
    cn b = primary(); skip();
    if (*p == '^') { p++; if (++depth > 30) { fail(CE_SYNTAX); depth--; return b; } cn e = unary(); depth--; return f_pow(b, e); }
    return b;
}
static cn unary(void)
{
    skip();
    if (*p == '-') { p++; if (++depth > 30) { fail(CE_SYNTAX); depth--; return ZERO_; } cn r = unary(); depth--; return neg(r); }
    if (*p == '+') { p++; return unary(); }
    return power();
}
static cn modn(cn a, cn b)
{
    if (b.m == 0) { fail(CE_DIV0); return ZERO_; }
    int ex; long long q = to_ll(dvd(a, b), &ex);
    return sub(a, mul(mk(q, 0), b));
}
static cn term(void)
{
    cn a = unary();
    for (;;) {
        skip();
        if (*p == '*') { p++; a = mul(a, unary()); }
        else if (*p == '/') { p++; a = dvd(a, unary()); }
        else if (*p == '%') { p++; a = modn(a, unary()); }
        else if (word("mod")) a = modn(a, unary());
        else if (*p && *p != ')' && *p != '+' && *p != '-' && starts_factor()) a = mul(a, power());     /* 2pi, 3(4+5) */
        else break;
        if (err) break;
    }
    return a;
}
static cn expr(void)
{
    cn a = term();
    for (;;) {
        skip();
        if (*p == '+') { p++; a = add(a, term()); }
        else if (*p == '-') { p++; a = sub(a, term()); }
        else break;
        if (err) break;
    }
    return a;
}

int calc_eval(const char *s, int degrees, const cn *ans, cn *out)
{
    consts();
    err = 0; depth = 0; p = s; deg_mode = degrees; ans_v = ans ? *ans : ZERO_;
    skip();
    if (!*p) { *out = ans_v; return CE_OK; }
    cn r = expr(); skip();
    if (!err && *p) fail(CE_SYNTAX);
    if (err) { out->m = 0; out->e = 0; return err; }
    *out = r;
    return CE_OK;
}

const char *calc_error_text(int e)
{
    switch (e) {
    case CE_SYNTAX: return "Syntax error";
    case CE_DIV0:   return "Cannot divide by 0";
    case CE_DOMAIN: return "Not defined";
    case CE_RANGE:  return "Number too big";
    }
    return "";
}

/* ---------- text ---------- */
void cn_format(const cn *v, char *out, int max, int digits)
{
    if (max < 2) { if (max > 0) out[0] = 0; return; }
    if (digits < 4) digits = 4;
    if (digits > 12) digits = 12;
    if (v->m == 0) { out[0] = '0'; out[1] = 0; return; }
    u64 m = mag(v); char d[20]; int nd = 15;
    int x10 = v->e + 14;                                     /* value = d.dddd * 10^x10 */
    for (int i = 14; i >= 0; i--) { u32 r; m = divu(m, 10, &r); d[i] = (char)('0' + r); }
    if (nd > digits) {                                       /* round to `digits` digits */
        int up = d[digits] >= '5';
        nd = digits;
        if (up) { int i = nd - 1; while (i >= 0) { if (d[i] == '9') { d[i] = '0'; i--; } else { d[i]++; break; } } if (i < 0) { d[0] = '1'; for (int j = 1; j < nd; j++) d[j] = '0'; x10++; } }
    }
    while (nd > 1 && d[nd - 1] == '0') nd--;
    char b[48]; int n = 0;
    if (v->m < 0) b[n++] = '-';
    if ((x10 >= -5 && x10 <= 11) || (x10 >= 0 && x10 <= 14 && nd <= x10 + 1)) {
        if (x10 < 0) { b[n++] = '0'; b[n++] = '.'; for (int i = 0; i < -x10 - 1; i++) b[n++] = '0'; for (int i = 0; i < nd; i++) b[n++] = d[i]; }
        else {
            for (int i = 0; i <= x10; i++) b[n++] = i < nd ? d[i] : '0';
            if (nd > x10 + 1) { b[n++] = '.'; for (int i = x10 + 1; i < nd; i++) b[n++] = d[i]; }
        }
    } else {
        b[n++] = d[0];
        if (nd > 1) { b[n++] = '.'; for (int i = 1; i < nd; i++) b[n++] = d[i]; }
        b[n++] = 'e'; int ex = x10; if (ex < 0) { b[n++] = '-'; ex = -ex; } else b[n++] = '+';
        if (ex >= 100) b[n++] = (char)('0' + ex / 100);
        if (ex >= 10) b[n++] = (char)('0' + (ex / 10) % 10);
        b[n++] = (char)('0' + ex % 10);
    }
    b[n] = 0;
    int i = 0; for (; b[i] && i < max - 1; i++) out[i] = b[i];
    out[i] = 0;
}

/* ---------- the same arithmetic for other programs (M36: the Basic interpreter, kernel/basic.c) ---------- */
void cn_begin(void) { consts(); err = 0; }
int  cn_fault(void) { int e = err; err = 0; return e; }
cn   cn_make(long long m, int e) { return mk(m, e); }
cn   cn_add(cn a, cn b) { return add(a, b); }
cn   cn_sub(cn a, cn b) { return sub(a, b); }
cn   cn_mul(cn a, cn b) { return mul(a, b); }
cn   cn_div(cn a, cn b) { return dvd(a, b); }
cn   cn_neg(cn a) { return neg(a); }
int  cn_cmp(cn a, cn b) { return cmp(a, b); }
int  cn_to_ll(cn a, long long *v)
{
    if (a.m == 0) { *v = 0; return 0; }
    if (a.e > 3) return -1;
    int ex; *v = to_ll(a, &ex);
    return ex ? 0 : 1;
}
cn   cn_sqrt(cn a) { return f_sqrt(a); }
cn   cn_exp(cn a) { return f_exp(a); }
cn   cn_ln(cn a) { return f_ln(a); }
cn   cn_pow(cn a, cn b) { return f_pow(a, b); }
cn   cn_atn(cn a) { return f_atan(a); }
cn   cn_sin(cn a) { cn s, c; sincos_rad(a, &s, &c); return s; }
cn   cn_cos(cn a) { cn s, c; sincos_rad(a, &s, &c); return c; }
cn   cn_tan(cn a) { cn s, c; sincos_rad(a, &s, &c); return dvd(s, c.m == 0 ? mk(1, -90) : c); }
