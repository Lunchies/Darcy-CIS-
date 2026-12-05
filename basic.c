#include "basic.h"
#include "calcnum.h"

/* The Basic interpreter (see basic.h). The program text is never changed or compiled: every statement is read from the text each time it runs.
 * Position = (line number, pointer into the text). Block statements (IF / FOR / WHILE / DO / SELECT) find their other end by scanning forward
 * statement by statement; loops remember where they started. All state lives in one struct handed over by the host. */

#define MAXLINES 700
#define MAXVARS  160
#define POOL     8192          /* string variables */
#define TMPSZ    4096          /* temporary strings of one statement */
#define ARENA    (28 * 1024)   /* arrays */
#define MAXCTL   48
#define MAXFRM   24
#define MAXPROC  48
#define MAXSEL   8
#define MAXARG   8
#define STRMAX   512
#define MAXDEPTH 16            /* FUNCTION calls inside expressions (each one uses the real stack) */

enum { VT_INT = 0, VT_LNG, VT_SNG, VT_DBL, VT_STR };
enum { F_GOSUB = 1, F_SUB, F_FUNC };
enum { CT_FOR = 1, CT_WHILE, CT_DO };

typedef struct { char *s; u16 len, cap; } sref;
typedef struct { u8 t, dbl; u16 len; const char *s; cn n; } val;      /* t: 0 number, 1 string (s, len: not necessarily 0-terminated) */

struct var {
    char name[17];                 /* upper case; a suffix $ % & # stays, ! is dropped */
    u8 ty, shared, arr, nd;
    u16 dim[3];                    /* upper bounds */
    union { cn n; sref r; } v;     /* scalar value */
    void *data;                    /* array elements */
    u32 total;
};
struct frame {
    u8 kind, nback;
    int proc, ret_line;
    const char *ret_p;
    int vbase, ctl, sel;
    u32 amark;
    u8 bidx[MAXARG];
    u16 bvar[MAXARG];
};
struct ctl { u8 kind; u16 var; int line; const char *p; cn lim, step; };
struct proc { char name[17]; u8 kind; int line; };
struct selv { u8 isstr; cn n; u8 len; char s[64]; };
struct pdesc { int n; char name[MAXARG][20]; u8 ty[MAXARG], arr[MAXARG]; };
struct cscratch { struct pdesc pd; val av[MAXARG]; int avar[MAXARG]; };

struct bas {
    const char *src; int len;
    u16 ls[MAXLINES + 1]; int nl;
    int cl; const char *p; int jumped;
    int state; const char *err; int errline;
    struct bas_io io;
    unsigned wake;
    u32 seed; cn lastrnd;
    int nested, count;
    struct var vars[MAXVARS]; int nvars, vbase, gend;
    struct frame frm[MAXFRM]; int nfrm;
    struct ctl ctl[MAXCTL]; int nctl;
    struct proc procs[MAXPROC]; int nproc;
    struct selv sel[MAXSEL]; int nsel;
    char pool[POOL]; int ptop;
    char tmp[TMPSZ]; int ttop;
    char arena[ARENA]; u32 atop;
    const char *dp; int dl;                 /* the DATA pointer: line, position (0 = not started) */
    int dstarted;
    char prompt[84]; int inp_cl; const char *inp_p; int inp_line;
    val retval; char retbuf[STRMAX + 1];
    int curproc;
    struct cscratch cs[MAXDEPTH + 3]; int csd;
};
static struct bas *S;
static void step_one(void);

u32 bas_mem_needed(void) { return (u32)sizeof(struct bas); }

/* ---------- small helpers ---------- */
static int up(int c) { return (c >= 'a' && c <= 'z') ? c - 32 : c; }
static int isal(int c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }
static int isdg(int c) { return c >= '0' && c <= '9'; }
static int isid(int c) { return isal(c) || isdg(c) || c == '_' || c == '.'; }
static int issuf(int c) { return c == '$' || c == '%' || c == '&' || c == '!' || c == '#'; }
static int eolp(const char *q) { return *q == 0 || *q == '\n'; }
static void sp(void) { while (*S->p == ' ' || *S->p == '\t' || *S->p == '\r') S->p++; }
static const char *spq(const char *q) { while (*q == ' ' || *q == '\t' || *q == '\r') q++; return q; }
static int slen_(const char *s) { int n = 0; while (s[n]) n++; return n; }
static void mmove(char *d, const char *s, u32 n)
{
    if (d < s) for (u32 i = 0; i < n; i++) d[i] = s[i];
    else for (u32 i = n; i > 0; i--) d[i - 1] = s[i - 1];
}
static void mzero(void *d, u32 n) { char *a = d; for (u32 i = 0; i < n; i++) a[i] = 0; }

#define ERR(m) do { if (!S->err) { S->err = (m); S->errline = S->cl + 1; } } while (0)
static const char E_SYN[] = "Syntax error", E_TYPE[] = "Type mismatch", E_OVF[] = "Overflow", E_ILL[] = "Illegal function call",
                  E_DIV[] = "Division by zero", E_SUB[] = "Subscript out of range", E_MEM[] = "Out of memory", E_STR[] = "String too long";

/* a word at q (upper case in w): its length, or 0 when q has something else or the word goes on (PRINTX) */
static int wordat(const char *q, const char *w)
{
    int i = 0;
    while (w[i]) { if (up(q[i]) != w[i]) return 0; i++; }
    if (isid(q[i]) || issuf(q[i])) return 0;
    return i;
}
static int match(const char *w) { sp(); int n = wordat(S->p, w); if (n) S->p += n; return n; }

/* ---------- numbers ---------- */
static cn N(long long v) { cn r; cn_set_int(&r, v); return r; }
static val vnum(cn n, int dbl) { val v; v.t = 0; v.dbl = (u8)dbl; v.n = n; v.s = 0; v.len = 0; return v; }
static val vstr(const char *s, int n) { val v; v.t = 1; v.dbl = 0; v.s = s; v.len = (u16)n; v.n.m = 0; v.n.e = 0; return v; }
static val vint(long long x) { return vnum(N(x), 0); }

static void numchk(void)
{
    int e = cn_fault();
    if (!e) return;
    if (e == CE_DIV0) ERR(E_DIV);
    else if (e == CE_RANGE) ERR(E_OVF);
    else ERR(E_ILL);
}
static int rnd_ll(cn a, long long *out)               /* round to the nearest whole number, halves to the even one; -1 = too big */
{
    long long t; int r = cn_to_ll(a, &t);
    if (r < 0) return -1;
    if (r == 0) { *out = t; return 0; }
    cn f = cn_sub(a, N(t)), half = cn_make(5, -1), nh = cn_make(-5, -1);
    if (a.m > 0) { int c = cn_cmp(f, half); if (c > 0 || (c == 0 && (t & 1))) t++; }
    else { int c = cn_cmp(f, nh); if (c < 0 || (c == 0 && (t & 1))) t--; }
    *out = t;
    return 0;
}
static long long to_int_val(val v)                    /* a number as a whole number (rounded); error on overflow */
{
    long long x = 0;
    if (v.t != 0) { ERR(E_TYPE); return 0; }
    if (rnd_ll(v.n, &x) < 0) { ERR(E_OVF); return 0; }
    return x;
}

/* digits at s -> number; returns how many characters were used (0 = no number). A leading sign is not part of it. */
static int scan_num(const char *s, cn *out, int *dbl)
{
    const char *q = s; long long m = 0; int e = 0, nd = 0, any = 0;
    if (q[0] == '&' && up(q[1]) == 'H') {
        unsigned long long h = 0; q += 2; int k = 0;
        for (;; q++, k++) {
            int c = up(*q), d;
            if (isdg(c)) d = c - '0'; else if (c >= 'A' && c <= 'F') d = c - 'A' + 10; else break;
            h = h * 16 + (unsigned)d;
        }
        if (!k) return 0;
        if (h > 0xFFFFFFFFULL) h = 0xFFFFFFFFULL;
        long long v = (long long)(h > 0x7FFFFFFFULL && h <= 0xFFFFULL ? (long long)h - 0x10000LL : (long long)h);   /* &HFFFF = -1 as in QBasic */
        *out = N(v); *dbl = 0;
        return (int)(q - s);
    }
    *dbl = 0;
    while (isdg(*q)) { any = 1; if (nd < 18) { m = m * 10 + (*q - '0'); if (m) nd++; } else e++; q++; }
    if (*q == '.') {
        q++;
        while (isdg(*q)) { any = 1; if (nd < 18) { m = m * 10 + (*q - '0'); if (m) nd++; e--; } q++; }
    }
    if (!any) return 0;
    if (up(*q) == 'E' || up(*q) == 'D') {
        const char *r = q + 1; int neg = 0, x = 0, dg = 0;
        if (*r == '+' || *r == '-') { neg = *r == '-'; r++; }
        while (isdg(*r)) { if (x < 1000) x = x * 10 + (*r - '0'); r++; dg = 1; }
        if (dg) { e += neg ? -x : x; if (up(*q) == 'D') *dbl = 1; q = r; }
    }
    *out = cn_make(m, e);
    return (int)(q - s);
}

/* 64-bit division without libgcc (the kernel has none): shift and subtract; d != 0 */
static unsigned long long udivmod(unsigned long long n, unsigned long long d, unsigned long long *rem)
{
    unsigned long long q = 0, r = 0;
    for (int i = 63; i >= 0; i--) {
        r = (r << 1) | ((n >> i) & 1);
        if (r >= d) { r -= d; q |= 1ULL << i; }
    }
    if (rem) *rem = r;
    return q;
}
static long long sdivmod(long long x, long long y, int want_rem)      /* C semantics: the quotient rounds toward 0, the remainder takes the sign of x */
{
    unsigned long long ux = x < 0 ? 0ULL - (unsigned long long)x : (unsigned long long)x;
    unsigned long long uy = y < 0 ? 0ULL - (unsigned long long)y : (unsigned long long)y, r;
    unsigned long long q = udivmod(ux, uy, &r);
    if (want_rem) return x < 0 ? -(long long)r : (long long)r;
    return ((x < 0) != (y < 0)) ? -(long long)q : (long long)q;
}
static int fmt_num(const val *v, char *o)             /* QBasic style text of a number, no sign space; returns the length */
{
    cn n = v->n; long long x; int k = 0;
    if (n.m == 0) { o[0] = '0'; o[1] = 0; return 1; }
    if (cn_to_ll(n, &x) == 0 && x > -1000000000000000LL && x < 1000000000000000LL) {
        char t[20]; int c = 0, neg = x < 0;
        unsigned long long u = neg ? (unsigned long long)(-x) : (unsigned long long)x;
        while (u) { unsigned long long r; u = udivmod(u, 10, &r); t[c++] = (char)('0' + (int)r); }
        if (neg) o[k++] = '-';
        while (c) o[k++] = t[--c];
        o[k] = 0;
        return k;
    }
    char b[48];
    cn_format(&n, b, sizeof b, v->dbl ? 12 : 7);
    int i = 0;
    if (b[i] == '-') o[k++] = b[i++];
    if (b[i] == '0' && b[i + 1] == '.') i++;           /* .5, not 0.5 */
    for (; b[i] && k < 40; i++) o[k++] = b[i] == 'e' ? 'E' : b[i];
    o[k] = 0;
    return k;
}

/* ---------- temporary strings, the string pool ---------- */
static char *talloc(int n)
{
    static char dummy[4];
    if (n > STRMAX) { ERR(E_STR); return dummy; }
    if (S->ttop + n > TMPSZ) { ERR("Out of string space"); return dummy; }
    char *r = S->tmp + S->ttop; S->ttop += n;
    return r;
}
static val vstr_copy(const char *s, int n)            /* a string of its own in the temporary space */
{
    char *d = talloc(n);
    if (S->err) return vstr("", 0);
    for (int i = 0; i < n; i++) d[i] = s[i];
    return vstr(d, n);
}

static void each_ref(void (*fn)(sref *, void *), void *arg)
{
    for (int i = 0; i < S->nvars; i++) {
        struct var *v = &S->vars[i];
        if (v->ty != VT_STR) continue;
        if (!v->arr) fn(&v->v.r, arg);
        else if (v->data) for (u32 k = 0; k < v->total; k++) fn(&((sref *)v->data)[k], arg);
    }
}
static void ref_min(sref *r, void *arg)               /* arg: { lowest allowed address, best so far } */
{
    char **a = arg;
    if (!r->s || r->cap == 0) return;
    if (r->s >= a[0] && (!a[1] || r->s < a[1])) a[1] = r->s;
}
static void ref_move(sref *r, void *arg)
{
    char **a = arg;
    if (r->s == a[0]) r->s = a[1];
}
static void pool_gc(void)
{
    char *dst = S->pool, *low = S->pool;
    for (;;) {
        char *a[2]; a[0] = low; a[1] = 0;
        each_ref(ref_min, a);
        if (!a[1]) break;
        char *old = a[1]; u32 cap = 0;
        for (int i = 0; i < S->nvars && !cap; i++) {         /* its size (several references never share a string) */
            struct var *v = &S->vars[i];
            if (v->ty != VT_STR) continue;
            if (!v->arr) { if (v->v.r.s == old) cap = v->v.r.cap; }
            else if (v->data) for (u32 k = 0; k < v->total; k++) if (((sref *)v->data)[k].s == old) { cap = ((sref *)v->data)[k].cap; break; }
        }
        mmove(dst, old, cap);
        char *m[2]; m[0] = old; m[1] = dst;
        each_ref(ref_move, m);
        dst += cap; low = old + 1;
    }
    S->ptop = (int)(dst - S->pool);
}
static void assign_str(sref *r, const char *s, int n)
{
    if (n > STRMAX) { ERR(E_STR); return; }
    if (s >= S->pool && s < S->pool + POOL) { val c = vstr_copy(s, n); s = c.s; if (S->err) return; }
    if (n == 0) { r->len = 0; return; }
    if (r->s && n <= r->cap) { for (int i = 0; i < n; i++) r->s[i] = s[i]; r->len = (u16)n; return; }
    if (S->ptop + n > POOL) {
        if (S->nested) { ERR("Out of string space"); return; }
        r->s = 0; r->cap = 0; r->len = 0;
        pool_gc();
        if (S->ptop + n > POOL) { ERR("Out of string space"); return; }
    }
    char *d = S->pool + S->ptop; S->ptop += n;
    for (int i = 0; i < n; i++) d[i] = s[i];
    r->s = d; r->len = (u16)n; r->cap = (u16)n;
}

/* ---------- lines, keywords ---------- */
struct kw { const char *w; u8 id; };
enum { K_NONE = 0, K_PRINT, K_INPUT, K_LET, K_IF, K_ELSE, K_ELSEIF, K_FOR, K_NEXT, K_WHILE, K_WEND, K_DO, K_LOOP, K_GOTO, K_GOSUB, K_RETURN, K_END,
       K_SELECT, K_CASE, K_DIM, K_CLS, K_LOCATE, K_COLOR, K_REM, K_DATA, K_READ, K_RESTORE, K_SWAP, K_CONST, K_SUB, K_FUNCTION, K_CALL, K_DECLARE,
       K_EXIT, K_RANDOMIZE, K_SLEEP, K_BEEP, K_STOP, K_SYSTEM, K_LINE, K_OPTION, K_REDIM, K_DEF };
static const struct kw kws[] = {
    { "PRINT", K_PRINT }, { "INPUT", K_INPUT }, { "LET", K_LET }, { "IF", K_IF }, { "ELSE", K_ELSE }, { "ELSEIF", K_ELSEIF }, { "FOR", K_FOR },
    { "NEXT", K_NEXT }, { "WHILE", K_WHILE }, { "WEND", K_WEND }, { "DO", K_DO }, { "LOOP", K_LOOP }, { "GOTO", K_GOTO }, { "GOSUB", K_GOSUB },
    { "RETURN", K_RETURN }, { "END", K_END }, { "SELECT", K_SELECT }, { "CASE", K_CASE }, { "DIM", K_DIM }, { "CLS", K_CLS }, { "LOCATE", K_LOCATE },
    { "COLOR", K_COLOR }, { "REM", K_REM }, { "DATA", K_DATA }, { "READ", K_READ }, { "RESTORE", K_RESTORE }, { "SWAP", K_SWAP }, { "CONST", K_CONST },
    { "SUB", K_SUB }, { "FUNCTION", K_FUNCTION }, { "CALL", K_CALL }, { "DECLARE", K_DECLARE }, { "EXIT", K_EXIT }, { "RANDOMIZE", K_RANDOMIZE },
    { "SLEEP", K_SLEEP }, { "BEEP", K_BEEP }, { "STOP", K_STOP }, { "SYSTEM", K_SYSTEM }, { "LINE", K_LINE }, { "OPTION", K_OPTION },
    { "REDIM", K_REDIM }, { "DEFINT", K_DEF }, { "DEFSNG", K_DEF }, { "DEFDBL", K_DEF }, { "DEFSTR", K_DEF }, { "DEFLNG", K_DEF },
};
#define NKW ((int)(sizeof kws / sizeof kws[0]))
static int kwlookup(const char *q, int *len)
{
    if (*q == '?') { *len = 1; return K_PRINT; }
    if (*q == '\'') { *len = 1; return K_REM; }
    for (int i = 0; i < NKW; i++) {
        if (up(q[0]) != kws[i].w[0]) continue;
        int n = wordat(q, kws[i].w);
        if (n) { *len = n; return kws[i].id; }
    }
    return K_NONE;
}

static const char *stmt_start(int l)                   /* the first statement of line l (after a line number or a label) */
{
    const char *q = spq(S->src + S->ls[l]);
    if (isdg(*q)) { while (isdg(*q)) q++; return spq(q); }
    if (isal(*q)) {
        const char *r = q; int n;
        while (isid(*r)) r++;
        if (*r == ':' && !kwlookup(q, &n)) return spq(r + 1);
    }
    return q;
}
static void goto_line(int l) { S->cl = l; S->p = stmt_start(l); S->jumped = 1; }

static int find_label(const char *q, int n)             /* line of a number or a label; -1 = none */
{
    for (int l = 0; l < S->nl; l++) {
        const char *t = spq(S->src + S->ls[l]);
        int i = 0;
        if (isdg(*q)) {                                     /* a line number: leading zeros do not count */
            if (!isdg(*t)) continue;
            const char *a = q, *b = t; int na = n, nb = 0;
            while (na > 1 && *a == '0') { a++; na--; }
            while (isdg(b[nb])) nb++;
            while (nb > 1 && *b == '0') { b++; nb--; }
            if (na == nb) { for (i = 0; i < na && a[i] == b[i]; i++) {} if (i == na) return l; }
        } else {
            for (i = 0; i < n && up(t[i]) == up(q[i]); i++) {}
            if (i == n && t[n] == ':' ) return l;
        }
    }
    return -1;
}

/* ---------- scanning forward over block statements ---------- */
enum { C_OTHER = 0, C_IFB, C_ELSEIF, C_ELSE, C_ENDIF, C_FOR, C_NEXT, C_WHILE, C_WEND, C_DO, C_LOOP, C_SELECT, C_CASE, C_ENDSEL, C_SUB, C_ENDSUB, C_REMDATA, C_EOF };
static int is_block_if(const char *q)                   /* after the word IF: is this a block IF (nothing after THEN)? */
{
    int in = 0;
    for (; !eolp(q); q++) {
        if (*q == '"') in ^= 1;
        else if (!in) {
            if (*q == '\'') return 0;
            int n = wordat(q, "THEN");
            if (n && !isid(q[-1])) { q = spq(q + n); return eolp(q) || *q == '\''; }
        }
    }
    return 0;
}
static int classify(const char *q)
{
    int n;
    if (*q == '\'' || wordat(q, "REM") || wordat(q, "DATA")) return C_REMDATA;
    if ((n = wordat(q, "IF"))) return is_block_if(q + n) ? C_IFB : C_OTHER;
    if (wordat(q, "ELSEIF")) return C_ELSEIF;
    if (wordat(q, "ELSE")) return C_ELSE;
    if ((n = wordat(q, "END"))) {
        q = spq(q + n);
        if (wordat(q, "IF")) return C_ENDIF;
        if (wordat(q, "SELECT")) return C_ENDSEL;
        if (wordat(q, "SUB") || wordat(q, "FUNCTION")) return C_ENDSUB;
        return C_OTHER;
    }
    if (wordat(q, "FOR")) return C_FOR;
    if (wordat(q, "NEXT")) return C_NEXT;
    if (wordat(q, "WHILE")) return C_WHILE;
    if (wordat(q, "WEND")) return C_WEND;
    if (wordat(q, "DO")) return C_DO;
    if (wordat(q, "LOOP")) return C_LOOP;
    if (wordat(q, "SELECT")) return C_SELECT;
    if (wordat(q, "CASE")) return C_CASE;
    if (wordat(q, "SUB") || wordat(q, "FUNCTION")) return C_SUB;
    return C_OTHER;
}
static void advance_stmt(void)                          /* to the start of the next statement (':' or a new line) */
{
    const char *q = S->p; int in = 0;
    if (classify(spq(q)) == C_REMDATA) while (!eolp(q)) q++;
    for (;; q++) {
        char c = *q;
        if (c == 0 || c == '\n') {
            if (S->cl + 1 >= S->nl) { S->cl = S->nl; S->p = S->src + S->len; return; }
            S->cl++; S->p = stmt_start(S->cl); return;
        }
        if (c == '"') in ^= 1;
        else if (!in) {
            if (c == '\'') { while (!eolp(q + 1)) q++; }
            else if (c == ':') { S->p = q + 1; return; }
        }
    }
}
enum { SC_IF = 1, SC_ENDIF, SC_NEXT, SC_WEND, SC_LOOP, SC_CASE, SC_ENDSEL, SC_ENDPROC };
static int scan(int mode)                                /* from the next statement on; leaves (cl, p) at the statement found; returns its C_* */
{
    int depth = 0, l0 = S->cl;
    advance_stmt();
    for (;;) {
        if (S->cl >= S->nl) { S->cl = l0; return C_EOF; }          /* an error is then reported at the line where the block began */
        S->p = spq(S->p);
        if (eolp(S->p)) { advance_stmt(); continue; }
        int c = classify(S->p);
        switch (mode) {
        case SC_IF: case SC_ENDIF:
            if (c == C_IFB) depth++;
            else if (c == C_ENDIF) { if (depth == 0) return c; depth--; }
            else if ((c == C_ELSEIF || c == C_ELSE) && depth == 0 && mode == SC_IF) return c;
            break;
        case SC_NEXT: if (c == C_FOR) depth++; else if (c == C_NEXT) { if (depth == 0) return c; depth--; } break;
        case SC_WEND: if (c == C_WHILE) depth++; else if (c == C_WEND) { if (depth == 0) return c; depth--; } break;
        case SC_LOOP: if (c == C_DO) depth++; else if (c == C_LOOP) { if (depth == 0) return c; depth--; } break;
        case SC_CASE: case SC_ENDSEL:
            if (c == C_SELECT) depth++;
            else if (c == C_ENDSEL) { if (depth == 0) return c; depth--; }
            else if (c == C_CASE && depth == 0 && mode == SC_CASE) return c;
            break;
        case SC_ENDPROC: if (c == C_ENDSUB) return c; break;
        }
        advance_stmt();
    }
}

/* ---------- variables ---------- */
static int norm_name(const char *q, char *out, int *ty, const char **end)   /* reads an identifier with its suffix; 0 = no identifier */
{
    int n = 0;
    if (!isal(*q)) return 0;
    while (isid(*q)) { if (n < 15) out[n++] = (char)up(*q); q++; }
    *ty = VT_SNG;
    if (issuf(*q)) {
        switch (*q) { case '$': *ty = VT_STR; break; case '%': *ty = VT_INT; break; case '&': *ty = VT_LNG; break; case '#': *ty = VT_DBL; break; default: break; }
        if (*q != '!') out[n++] = *q;
        q++;
    }
    out[n] = 0;
    if (end) *end = q;
    return n;
}
static int seq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }

static int new_var(const char *nm, int ty, int shared)
{
    if (S->nvars >= MAXVARS) { ERR("Too many variables"); return -1; }
    struct var *v = &S->vars[S->nvars];
    mzero(v, sizeof *v);
    for (int i = 0; nm[i]; i++) v->name[i] = nm[i];
    v->ty = (u8)ty; v->shared = (u8)(shared && S->vbase == 0);
    return S->nvars++;
}
static int find_var(const char *nm, int ty, int create, int shared)
{
    int lo = S->vbase;
    for (int i = S->nvars - 1; i >= lo; i--) if (seq(S->vars[i].name, nm)) return i;
    if (S->vbase > 0) for (int i = 0; i < S->gend; i++) if (S->vars[i].shared && seq(S->vars[i].name, nm)) return i;
    if (!create) return -1;
    return new_var(nm, ty, shared);
}

static val eval(void);

static void *arena_alloc(u32 bytes)
{
    bytes = (bytes + 3u) & ~3u;
    if (S->atop + bytes > ARENA) { ERR(E_MEM); return 0; }
    void *r = S->arena + S->atop; S->atop += bytes;
    mzero(r, bytes);
    return r;
}
static void make_array(int vi, int nd, const int *ub)
{
    struct var *v = &S->vars[vi];
    u32 total = 1;
    for (int i = 0; i < nd; i++) { if (ub[i] < 0 || ub[i] > 32000) { ERR(E_SUB); return; } v->dim[i] = (u16)ub[i]; total *= (u32)(ub[i] + 1); if (total > 60000) { ERR(E_MEM); return; } }
    u32 es = v->ty == VT_STR ? (u32)sizeof(sref) : (u32)sizeof(cn);
    void *d = arena_alloc(total * es);
    if (!d) return;
    v->arr = 1; v->nd = (u8)nd; v->data = d; v->total = total;
}
static void *elem_ptr(int vi, const int *idx, int n)
{
    struct var *v = &S->vars[vi];
    if (n != v->nd) { ERR("Wrong number of dimensions"); return 0; }
    u32 k = 0;
    for (int i = 0; i < n; i++) { if (idx[i] < 0 || idx[i] > v->dim[i]) { ERR(E_SUB); return 0; } k = k * (u32)(v->dim[i] + 1) + (u32)idx[i]; }
    return v->ty == VT_STR ? (void *)&((sref *)v->data)[k] : (void *)&((cn *)v->data)[k];
}

/* where a value goes */
struct lv { int var; void *addr; int ty; };
static int parse_index(int *idx)                         /* after '(' : up to 3 expressions and ')' ; returns the count */
{
    int n = 0;
    for (;;) {
        val v = eval(); if (S->err) return 0;
        long long x = to_int_val(v); if (S->err) return 0;
        if (n < 3) idx[n++] = (int)x; else { ERR(E_SYN); return 0; }
        sp();
        if (*S->p == ',') { S->p++; continue; }
        if (*S->p == ')') { S->p++; break; }
        ERR(E_SYN); return 0;
    }
    return n;
}
static int proc_find(const char *nm, int kind)
{
    for (int i = 0; i < S->nproc; i++) if ((kind == 0 || S->procs[i].kind == kind) && seq(S->procs[i].name, nm)) return i;
    return -1;
}
static int parse_lvalue(struct lv *l)
{
    char nm[20]; int ty; const char *end;
    sp();
    if (!norm_name(S->p, nm, &ty, &end)) { ERR(E_SYN); return 0; }
    S->p = end;
    int is_arr = *spq(S->p) == '(';
    int vi = find_var(nm, ty, 0, 0);
    if (vi >= 0) ty = S->vars[vi].ty;
    if (!is_arr) {
        if (vi < 0) vi = find_var(nm, ty, 1, 0);
        if (vi < 0) return 0;
        if (S->vars[vi].arr) { ERR(E_TYPE); return 0; }
        l->var = vi; l->ty = S->vars[vi].ty;
        l->addr = &S->vars[vi].v;
        return 1;
    }
    sp(); S->p++;
    int idx[3]; int n = parse_index(idx);
    if (S->err) return 0;
    if (vi < 0 || !S->vars[vi].arr) {                        /* an array used without DIM: 0..10 */
        if (vi < 0) vi = find_var(nm, ty, 1, 0);
        if (vi < 0) return 0;
        int ub[3] = { 10, 10, 10 };
        make_array(vi, n, ub);
        if (S->err) return 0;
    }
    l->var = vi; l->ty = S->vars[vi].ty;
    l->addr = elem_ptr(vi, idx, n);
    return l->addr != 0;
}
static val lv_get(struct lv *l)
{
    if (l->ty == VT_STR) { sref *r = l->addr; return vstr(r->s ? r->s : "", r->len); }
    return vnum(*(cn *)l->addr, l->ty == VT_DBL);
}
static void lv_set(struct lv *l, val v)
{
    if (S->err) return;
    if (l->ty == VT_STR) { if (v.t != 1) { ERR(E_TYPE); return; } assign_str(l->addr, v.s, v.len); return; }
    if (v.t != 0) { ERR(E_TYPE); return; }
    cn *c = l->addr;
    if (l->ty == VT_INT || l->ty == VT_LNG) {
        long long x;
        if (rnd_ll(v.n, &x) < 0) { ERR(E_OVF); return; }
        if (l->ty == VT_INT ? (x < -32768 || x > 32767) : (x < -2147483648LL || x > 2147483647LL)) { ERR(E_OVF); return; }
        *c = N(x);
    } else *c = v.n;
}

/* ---------- expressions ---------- */

static int cmpv(val a, val b)
{
    if (a.t != b.t) { ERR(E_TYPE); return 0; }
    if (a.t == 0) return cn_cmp(a.n, b.n);
    int n = a.len < b.len ? a.len : b.len;
    for (int i = 0; i < n; i++) if (a.s[i] != b.s[i]) return (unsigned char)a.s[i] < (unsigned char)b.s[i] ? -1 : 1;
    return a.len < b.len ? -1 : a.len > b.len ? 1 : 0;
}

static val call_user_function(int pi);
static int builtin_id(const char *nm);
static val builtin(int id);

#define NOINL __attribute__((noinline))
static NOINL val lit_number(void)
{
    cn n; int dbl; int k = scan_num(S->p, &n, &dbl);
    if (!k) { ERR(E_SYN); return vint(0); }
    S->p += k;
    if (*S->p == '#') { dbl = 1; S->p++; } else if (*S->p == '!' || *S->p == '%' || *S->p == '&') S->p++;
    numchk();
    return vnum(n, dbl);
}
static NOINL val ident_value(void)
{
    char nm[20]; int ty; const char *end;
    norm_name(S->p, nm, &ty, &end);
    int bi = builtin_id(nm);
    if (bi >= 0) { S->p = end; return builtin(bi); }
    int pi = proc_find(nm, F_FUNC);
    if (pi >= 0) { S->p = end; return call_user_function(pi); }
    struct lv l;
    if (!parse_lvalue(&l)) return vint(0);
    return lv_get(&l);
}
static val expr_prec(int minp);
static val primary(void)
{
    sp();
    char c = *S->p;
    if (c == '(') {
        S->p++;
        val v = eval(); if (S->err) return v;
        sp(); if (*S->p != ')') { ERR(E_SYN); return v; }
        S->p++;
        return v;
    }
    if (c == '"') {
        const char *s = ++S->p;
        while (!eolp(S->p) && *S->p != '"') S->p++;
        int n = (int)(S->p - s);
        if (*S->p == '"') S->p++;
        return vstr(s, n);
    }
    if (isdg(c) || c == '.' || (c == '&' && up(S->p[1]) == 'H')) return lit_number();
    if (isal(c)) return ident_value();
    ERR(E_SYN);
    return vint(0);
}
static NOINL val concat(val a, val b)
{
    if (a.len + b.len > STRMAX) { ERR(E_STR); return a; }
    char *d = talloc(a.len + b.len);
    if (S->err) return a;
    for (int i = 0; i < a.len; i++) d[i] = a.s[i];
    for (int i = 0; i < b.len; i++) d[a.len + i] = b.s[i];
    return vstr(d, a.len + b.len);
}
enum { OP_POW = 1, OP_MUL, OP_DIV, OP_IDIV, OP_MOD, OP_ADD, OP_SUB, OP_REL, OP_AND, OP_OR, OP_XOR };
static int peek_op(int *op, int *len, int *rel)           /* the binary operator at p: its precedence level (0 = none) */
{
    sp();
    const char *q = S->p; char c = *q;
    *len = 1; *rel = 0;
    switch (c) {
    case '^': *op = OP_POW; return 10;
    case '*': *op = OP_MUL; return 8;
    case '/': *op = OP_DIV; return 8;
    case '\\': *op = OP_IDIV; return 7;
    case '+': *op = OP_ADD; return 5;
    case '-': *op = OP_SUB; return 5;
    case '<': case '>': case '=': {
        int n = 0;
        while (q[n] == '<' || q[n] == '>' || q[n] == '=') { *rel |= q[n] == '<' ? 1 : q[n] == '>' ? 2 : 4; n++; }
        *op = OP_REL; *len = n; return 4; }
    }
    int n;
    if ((n = wordat(q, "MOD"))) { *op = OP_MOD; *len = n; return 6; }
    if ((n = wordat(q, "AND"))) { *op = OP_AND; *len = n; return 2; }
    if ((n = wordat(q, "OR"))) { *op = OP_OR; *len = n; return 1; }
    if ((n = wordat(q, "XOR"))) { *op = OP_XOR; *len = n; return 1; }
    return 0;
}
static NOINL val apply_op(int op, int rel, val a, val b)
{
    if (op == OP_REL) {
        int c = cmpv(a, b); if (S->err) return a;
        return vint((c < 0 ? rel & 1 : c > 0 ? rel & 2 : rel & 4) ? -1 : 0);
    }
    if (op == OP_ADD && (a.t == 1 || b.t == 1)) { if (a.t != b.t) { ERR(E_TYPE); return a; } return concat(a, b); }
    if (a.t || b.t) { ERR(E_TYPE); return a; }
    int dbl = a.dbl | b.dbl;
    switch (op) {
    case OP_POW: a = vnum(cn_pow(a.n, b.n), dbl); break;
    case OP_MUL: a = vnum(cn_mul(a.n, b.n), dbl); break;
    case OP_DIV: a = vnum(cn_div(a.n, b.n), dbl); break;
    case OP_ADD: a = vnum(cn_add(a.n, b.n), dbl); break;
    case OP_SUB: a = vnum(cn_sub(a.n, b.n), dbl); break;
    default: {
        long long x = to_int_val(a), y = to_int_val(b); if (S->err) return a;
        switch (op) {
        case OP_IDIV: if (y == 0) { ERR(E_DIV); return a; } return vint(sdivmod(x, y, 0));
        case OP_MOD:  if (y == 0) { ERR(E_DIV); return a; } return vint(sdivmod(x, y, 1));
        case OP_AND:  return vint(x & y);
        case OP_OR:   return vint(x | y);
        default:      return vint(x ^ y);
        } }
    }
    numchk();
    return a;
}
/* precedence climbing: ^ (10), unary - (9), * / (8), \ (7), MOD (6), + - (5), comparisons (4), NOT (3), AND (2), OR XOR (1); all left to right */
static val expr_prec(int minp)
{
    val a;
    sp();
    if (S->err) return vint(0);
    if (wordat(S->p, "NOT")) { S->p += 3; a = expr_prec(4); long long x = to_int_val(a); if (S->err) return a; a = vint(~x); }
    else if (*S->p == '-') { S->p++; a = expr_prec(10); if (a.t) { ERR(E_TYPE); return a; } a.n = cn_neg(a.n); }
    else if (*S->p == '+') { S->p++; a = expr_prec(10); }
    else a = primary();
    for (;;) {
        if (S->err) return a;
        int op, len, rel, lvl = peek_op(&op, &len, &rel);
        if (!lvl || lvl < minp) return a;
        S->p += len;
        val b = expr_prec(lvl + 1);
        if (S->err) return a;
        a = apply_op(op, rel, a, b);
    }
}
static val eval(void) { return expr_prec(0); }

/* ---------- built-in functions ---------- */
enum { B_ABS, B_SGN, B_INT, B_FIX, B_CINT, B_CLNG, B_CSNG, B_CDBL, B_SQR, B_SIN, B_COS, B_TAN, B_ATN, B_EXP, B_LOG, B_RND, B_TIMER, B_LEN, B_LEFT, B_RIGHT, B_MID,
       B_INSTR, B_UCASE, B_LCASE, B_LTRIM, B_RTRIM, B_STR, B_VAL, B_CHR, B_ASC, B_SPACE, B_STRING, B_HEX, B_INKEY, B_CSRLIN, B_POS, B_UBOUND, B_LBOUND };
static const struct { const char *n; u8 id, noparen; } fns[] = {
    { "ABS", B_ABS, 0 }, { "SGN", B_SGN, 0 }, { "INT", B_INT, 0 }, { "FIX", B_FIX, 0 }, { "CINT", B_CINT, 0 }, { "CLNG", B_CLNG, 0 }, { "CSNG", B_CSNG, 0 },
    { "CDBL", B_CDBL, 0 }, { "SQR", B_SQR, 0 }, { "SIN", B_SIN, 0 }, { "COS", B_COS, 0 }, { "TAN", B_TAN, 0 }, { "ATN", B_ATN, 0 }, { "EXP", B_EXP, 0 },
    { "LOG", B_LOG, 0 }, { "RND", B_RND, 1 }, { "TIMER", B_TIMER, 1 }, { "LEN", B_LEN, 0 }, { "LEFT$", B_LEFT, 0 }, { "RIGHT$", B_RIGHT, 0 },
    { "MID$", B_MID, 0 }, { "INSTR", B_INSTR, 0 }, { "UCASE$", B_UCASE, 0 }, { "LCASE$", B_LCASE, 0 }, { "LTRIM$", B_LTRIM, 0 }, { "RTRIM$", B_RTRIM, 0 },
    { "STR$", B_STR, 0 }, { "VAL", B_VAL, 0 }, { "CHR$", B_CHR, 0 }, { "ASC", B_ASC, 0 }, { "SPACE$", B_SPACE, 0 }, { "STRING$", B_STRING, 0 },
    { "HEX$", B_HEX, 0 }, { "INKEY$", B_INKEY, 1 }, { "CSRLIN", B_CSRLIN, 1 }, { "POS", B_POS, 0 }, { "UBOUND", B_UBOUND, 0 }, { "LBOUND", B_LBOUND, 0 },
};
static int builtin_id(const char *nm)
{
    for (int i = 0; i < (int)(sizeof fns / sizeof fns[0]); i++) if (seq(fns[i].n, nm)) return i;
    return -1;
}
static int get_args(val *a, int max)                      /* '(' a, b, c ')' ; returns the count */
{
    int n = 0;
    sp();
    if (*S->p != '(') { ERR(E_SYN); return 0; }
    S->p++; sp();
    if (*S->p == ')') { S->p++; return 0; }
    for (;;) {
        val v = eval(); if (S->err) return 0;
        if (n >= max) { ERR(E_SYN); return 0; }
        a[n++] = v;
        sp();
        if (*S->p == ',') { S->p++; continue; }
        if (*S->p == ')') { S->p++; break; }
        ERR(E_SYN); return 0;
    }
    return n;
}
static val num_fn(int id, val x)
{
    cn r = x.n; int dbl = x.dbl; long long t;
    switch (id) {
    case B_ABS: if (r.m < 0) r = cn_neg(r); break;
    case B_SGN: return vint(r.m > 0 ? 1 : r.m < 0 ? -1 : 0);
    case B_INT: case B_FIX: {
        int k = cn_to_ll(r, &t);
        if (k < 0) break;
        if (k == 1 && id == B_INT && r.m < 0) t--;
        r = N(t); break; }
    case B_CINT: if (rnd_ll(r, &t) < 0 || t < -32768 || t > 32767) { ERR(E_OVF); return x; } return vint(t);
    case B_CLNG: if (rnd_ll(r, &t) < 0 || t < -2147483648LL || t > 2147483647LL) { ERR(E_OVF); return x; } return vint(t);
    case B_CSNG: return vnum(r, 0);
    case B_CDBL: return vnum(r, 1);
    case B_SQR: if (r.m < 0) { ERR(E_ILL); return x; } r = cn_sqrt(r); break;
    case B_SIN: r = cn_sin(r); break;
    case B_COS: r = cn_cos(r); break;
    case B_TAN: r = cn_tan(r); break;
    case B_ATN: r = cn_atn(r); break;
    case B_EXP: r = cn_exp(r); break;
    case B_LOG: if (r.m <= 0) { ERR(E_ILL); return x; } r = cn_ln(r); break;
    }
    numchk();
    return vnum(r, dbl);
}
static val str_to_val(const char *s, int n)             /* VAL(): the number at the start (spaces, sign, digits), 0 if none */
{
    int i = 0, neg = 0; cn r; int dbl = 0;
    while (i < n && (s[i] == ' ' || s[i] == '\t')) i++;
    if (i < n && (s[i] == '-' || s[i] == '+')) { neg = s[i] == '-'; i++; }
    char b[48]; int k = 0;
    for (; i < n && k < 46; i++) b[k++] = s[i];
    b[k] = 0;
    int used = scan_num(b, &r, &dbl);
    if (!used) return vint(0);
    if (neg) r = cn_neg(r);
    numchk();
    return vnum(r, dbl);
}
static val builtin(int id)
{
    val a[4]; int n = 0; val z = vint(0);
    int fid = fns[id].id;
    if (fid == B_UBOUND || fid == B_LBOUND) {
        sp(); if (*S->p != '(') { ERR(E_SYN); return z; }
        S->p++;
        char nm[20]; int ty; const char *end; sp();
        if (!norm_name(S->p, nm, &ty, &end)) { ERR(E_SYN); return z; }
        S->p = end; sp();
        int dim = 1;
        if (*S->p == ',') { S->p++; val d = eval(); dim = (int)to_int_val(d); sp(); }
        if (*S->p != ')') { ERR(E_SYN); return z; }
        S->p++;
        int vi = find_var(nm, ty, 0, 0);
        if (vi < 0 || !S->vars[vi].arr || dim < 1 || dim > S->vars[vi].nd) { ERR(E_ILL); return z; }
        return vint(fid == B_UBOUND ? S->vars[vi].dim[dim - 1] : 0);
    }
    if (fns[id].noparen) { sp(); if (*S->p == '(') n = get_args(a, 4); }
    else n = get_args(a, 4);
    if (S->err) return z;
    switch (fid) {
    case B_RND: {
        if (n >= 1 && a[0].t == 0) {
            if (a[0].n.m == 0) return vnum(S->lastrnd, 0);
            if (a[0].n.m < 0) S->seed = (u32)(a[0].n.m >> 3) ^ 0x5bd1e995u;
        }
        S->seed = S->seed * 1103515245u + 12345u;
        S->lastrnd = cn_div(N((S->seed >> 8) & 0xFFFFFF), N(16777216)); numchk();
        return vnum(S->lastrnd, 0); }
    case B_TIMER: return vnum(cn_make(S->io.ms ? (long long)S->io.ms() : 0, -3), 0);
    case B_INKEY: {
        int k = S->io.inkey ? S->io.inkey() : 0;
        if (!k) return vstr("", 0);
        char *d = talloc(1); if (S->err) return z;
        d[0] = (char)k; return vstr(d, 1); }
    case B_CSRLIN: return vint((S->io.row ? S->io.row() : 0) + 1);
    case B_POS: return vint((S->io.col ? S->io.col() : 0) + 1);
    default: break;
    }
    if (fid <= B_ATN || fid == B_EXP || fid == B_LOG) {
        if (n != 1) { ERR(E_SYN); return z; }
        if (a[0].t) { ERR(E_TYPE); return z; }
        return num_fn(fid, a[0]);
    }
    switch (fid) {
    case B_LEN: if (n != 1 || !a[0].t) { ERR(E_TYPE); return z; } return vint(a[0].len);
    case B_LEFT: case B_RIGHT: {
        if (n != 2 || !a[0].t || a[1].t) { ERR(E_TYPE); return z; }
        long long k = to_int_val(a[1]); if (S->err) return z;
        if (k < 0) { ERR(E_ILL); return z; }
        if (k > a[0].len) k = a[0].len;
        return fid == B_LEFT ? vstr(a[0].s, (int)k) : vstr(a[0].s + a[0].len - k, (int)k); }
    case B_MID: {
        if ((n != 2 && n != 3) || !a[0].t || a[1].t) { ERR(E_TYPE); return z; }
        long long st = to_int_val(a[1]), ln = a[0].len; if (S->err) return z;
        if (n == 3) { if (a[2].t) { ERR(E_TYPE); return z; } ln = to_int_val(a[2]); if (S->err) return z; }
        if (st < 1 || ln < 0) { ERR(E_ILL); return z; }
        if (st > a[0].len) return vstr("", 0);
        if (ln > a[0].len - (st - 1)) ln = a[0].len - (st - 1);
        return vstr(a[0].s + st - 1, (int)ln); }
    case B_INSTR: {
        int st = 1, k = 0;
        if (n == 3) { st = (int)to_int_val(a[0]); k = 1; if (S->err) return z; }
        else if (n != 2) { ERR(E_SYN); return z; }
        if (!a[k].t || !a[k + 1].t) { ERR(E_TYPE); return z; }
        if (st < 1) { ERR(E_ILL); return z; }
        val h = a[k], nd = a[k + 1];
        for (int i = st - 1; i + nd.len <= h.len; i++) {
            int j = 0; while (j < nd.len && h.s[i + j] == nd.s[j]) j++;
            if (j == nd.len) return vint(i + 1);
        }
        return vint(0); }
    case B_UCASE: case B_LCASE: {
        if (n != 1 || !a[0].t) { ERR(E_TYPE); return z; }
        val c = vstr_copy(a[0].s, a[0].len); if (S->err) return z;
        char *d = (char *)c.s;
        for (int i = 0; i < c.len; i++) d[i] = (char)(fid == B_UCASE ? up(d[i]) : (d[i] >= 'A' && d[i] <= 'Z' ? d[i] + 32 : d[i]));
        return c; }
    case B_LTRIM: case B_RTRIM: {
        if (n != 1 || !a[0].t) { ERR(E_TYPE); return z; }
        const char *s = a[0].s; int l = a[0].len;
        if (fid == B_LTRIM) while (l > 0 && *s == ' ') { s++; l--; } else while (l > 0 && s[l - 1] == ' ') l--;
        return vstr(s, l); }
    case B_STR: {
        if (n != 1 || a[0].t) { ERR(E_TYPE); return z; }
        char b[48]; int l = fmt_num(&a[0], b + 1); b[0] = ' ';
        return a[0].n.m < 0 ? vstr_copy(b + 1, l) : vstr_copy(b, l + 1); }
    case B_VAL: if (n != 1 || !a[0].t) { ERR(E_TYPE); return z; } return str_to_val(a[0].s, a[0].len);
    case B_CHR: {
        if (n != 1 || a[0].t) { ERR(E_TYPE); return z; }
        long long k = to_int_val(a[0]); if (S->err) return z;
        if (k < 0 || k > 255) { ERR(E_ILL); return z; }
        char *d = talloc(1); if (S->err) return z;
        d[0] = (char)k; return vstr(d, 1); }
    case B_ASC: if (n != 1 || !a[0].t) { ERR(E_TYPE); return z; } if (!a[0].len) { ERR(E_ILL); return z; } return vint((unsigned char)a[0].s[0]);
    case B_SPACE: case B_STRING: {
        int c = ' ', k = 0;
        if (fid == B_STRING) { if (n != 2) { ERR(E_SYN); return z; } c = a[1].t ? (a[1].len ? (unsigned char)a[1].s[0] : 0) : (int)to_int_val(a[1]); k = 1; }
        else if (n != 1) { ERR(E_SYN); return z; }
        (void)k;
        long long cnt = to_int_val(a[0]); if (S->err) return z;
        if (cnt < 0) { ERR(E_ILL); return z; }
        if (cnt > STRMAX) { ERR(E_STR); return z; }
        char *d = talloc((int)cnt); if (S->err) return z;
        for (int i = 0; i < cnt; i++) d[i] = (char)c;
        return vstr(d, (int)cnt); }
    case B_HEX: {
        if (n != 1 || a[0].t) { ERR(E_TYPE); return z; }
        long long x = to_int_val(a[0]); if (S->err) return z;
        unsigned u = (unsigned)x; char b[12]; int k = 0;
        if (u == 0) b[k++] = '0';
        while (u) { int d = (int)(u & 15); b[k++] = (char)(d < 10 ? '0' + d : 'A' + d - 10); u >>= 4; }
        char r[12]; for (int i = 0; i < k; i++) r[i] = b[k - 1 - i];
        return vstr_copy(r, k); }
    }
    ERR(E_SYN);
    return z;
}

/* ---------- procedures ---------- */
static int as_type(const char **pp)                       /* "AS INTEGER" etc. at *pp: the type, -1 if there is no AS */
{
    const char *q = spq(*pp); int n = wordat(q, "AS");
    if (!n) return -1;
    q = spq(q + n);
    static const struct { const char *w; int ty; } t[] = { { "INTEGER", VT_INT }, { "LONG", VT_LNG }, { "SINGLE", VT_SNG }, { "DOUBLE", VT_DBL }, { "STRING", VT_STR } };
    for (int i = 0; i < 5; i++) { int k = wordat(q, t[i].w); if (k) { q += k; if (*spq(q) == '*') { q = spq(q) + 1; q = spq(q); while (isdg(*q)) q++; } *pp = q; return t[i].ty; } }
    return -1;
}
static void parse_params(const char *q, struct pdesc *d)
{
    d->n = 0;
    q = spq(q);
    if (*q != '(') return;
    q = spq(q + 1);
    while (*q && *q != ')' && !eolp(q) && d->n < MAXARG) {
        int ty; const char *end;
        if (!norm_name(q, d->name[d->n], &ty, &end)) return;
        q = end; d->arr[d->n] = 0;
        if (*spq(q) == '(') { q = spq(q) + 1; q = spq(q); if (*q == ')') q++; d->arr[d->n] = 1; }
        int at = as_type(&q);
        d->ty[d->n] = (u8)(at >= 0 ? at : ty);
        d->n++;
        q = spq(q);
        if (*q == ',') q = spq(q + 1);
    }
}
static const char *proc_header_rest(int pi)               /* after the procedure's name in its header line */
{
    const char *q = stmt_start(S->procs[pi].line);
    int n = wordat(q, "SUB"); if (!n) n = wordat(q, "FUNCTION");
    q = spq(q + n);
    while (isid(*q)) q++;
    if (issuf(*q)) q++;
    return q;
}
static void collect_procs(void)
{
    S->nproc = 0;
    for (int l = 0; l < S->nl; l++) {
        const char *q = stmt_start(l); int n = wordat(q, "SUB"), kind = F_SUB;
        if (!n) { n = wordat(q, "FUNCTION"); kind = F_FUNC; }
        if (!n) continue;
        if (S->nproc >= MAXPROC) { ERR("Too many procedures"); return; }
        int ty; struct proc *p = &S->procs[S->nproc];
        S->cl = l;
        if (!norm_name(spq(q + n), p->name, &ty, 0)) { ERR(E_SYN); return; }
        if (proc_find(p->name, 0) >= 0) { ERR("Duplicate definition"); return; }
        p->kind = (u8)kind; p->line = l;
        S->nproc++;
    }
}

static void push_frame(int kind, int proc)
{
    struct frame *f = &S->frm[S->nfrm++];
    f->kind = (u8)kind; f->nback = 0; f->proc = proc;
    f->ret_line = S->cl; f->ret_p = S->p;
    f->vbase = S->nvars; f->ctl = S->nctl; f->sel = S->nsel; f->amark = S->atop;
}
static val finish_function(struct frame *f)               /* the value assigned to the function's own name */
{
    struct proc *pr = &S->procs[f->proc];
    int vi = -1;
    for (int i = S->nvars - 1; i >= f->vbase; i--) if (seq(S->vars[i].name, pr->name)) { vi = i; break; }
    int last = slen_(pr->name) ? pr->name[slen_(pr->name) - 1] : 0;
    int isstr = last == '$';
    if (isstr) {
        if (vi < 0 || !S->vars[vi].v.r.len) return vstr("", 0);
        int n = S->vars[vi].v.r.len;
        for (int i = 0; i < n; i++) S->retbuf[i] = S->vars[vi].v.r.s[i];
        return vstr(S->retbuf, n);
    }
    if (vi < 0) return vint(0);
    return vnum(S->vars[vi].v.n, last == '#');
}
static void do_return_proc(void)                          /* END SUB / EXIT SUB / END FUNCTION / EXIT FUNCTION */
{
    struct frame *f = 0;
    int k;
    for (k = S->nfrm - 1; k >= 0; k--) if (S->frm[k].kind != F_GOSUB) break;
    if (k < 0) { ERR("EXIT or END outside a procedure"); return; }
    f = &S->frm[k];
    if (f->kind == F_FUNC) S->retval = finish_function(f);
    for (int i = 0; i < f->nback; i++) {                  /* copy the values of by-reference arguments back */
        struct var *src = &S->vars[f->vbase + f->bidx[i]], *dst = &S->vars[f->bvar[i]];
        if (src->arr || dst->arr) continue;
        if (dst->ty == VT_STR) { val tv = vstr_copy(src->v.r.s ? src->v.r.s : "", src->v.r.len); assign_str(&dst->v.r, tv.s, tv.len); }
        else dst->v.n = src->v.n;
    }
    S->cl = f->ret_line; S->p = f->ret_p; S->jumped = 1;
    S->nvars = f->vbase; S->atop = f->amark; S->nctl = f->ctl; S->nsel = f->sel;
    S->nfrm = k;
    S->vbase = 0;
    for (int i = k - 1; i >= 0; i--) if (S->frm[i].kind != F_GOSUB) { S->vbase = S->frm[i].vbase; break; }
    if (S->vbase == 0) S->gend = 0;
}

/* calls: arguments are read in the caller's scope, then the frame is made */
static int call_setup2(int pi, struct cscratch *cs);
static int call_setup(int pi)                              /* S->p is after the name (and its '(' if any is still ahead); returns 1 = ready to run the body */
{
    if (S->csd >= MAXDEPTH + 3) { ERR("Out of stack space"); return 0; }
    struct cscratch *c = &S->cs[S->csd++];
    int r = call_setup2(pi, c);
    S->csd--;
    return r;
}
static int call_setup2(int pi, struct cscratch *cs)
{
    struct pdesc *pdp = &cs->pd;
    parse_params(proc_header_rest(pi), pdp);
    val *av = cs->av; int *avar = cs->avar, na = 0;
    sp();
    int paren = *S->p == '(';
    if (paren) S->p++;
    sp();
    if (!(paren && *S->p == ')') && !eolp(S->p) && *S->p != ':' && !wordat(S->p, "ELSE")) {
        for (;;) {
            if (na >= MAXARG) { ERR("Too many arguments"); return 0; }
            avar[na] = -1;
            sp();
            char nm[20]; int ty; const char *end;
            if (isal(*S->p) && norm_name(S->p, nm, &ty, &end) && builtin_id(nm) < 0 && proc_find(nm, F_FUNC) < 0) {
                const char *after = spq(end);
                int whole = *after == ',' || *after == ')' || eolp(after) || *after == ':' || *after == '\'' || wordat(after, "ELSE");
                int isarr = after[0] == '(' && after[1] == ')';
                if (whole || isarr) {
                    int vi = find_var(nm, ty, 0, 0);
                    if (isarr) { if (vi < 0 || !S->vars[vi].arr) { ERR(E_TYPE); return 0; } S->p = spq(after) + 2; avar[na] = vi; av[na] = vint(0); goto next; }
                    if (vi < 0) vi = find_var(nm, ty, 1, 0);
                    if (vi < 0) return 0;
                    if (!S->vars[vi].arr) {
                        S->p = end;
                        struct lv l = { vi, &S->vars[vi].v, S->vars[vi].ty };
                        av[na] = lv_get(&l);
                        if (av[na].t) av[na] = vstr_copy(av[na].s, av[na].len);
                        avar[na] = vi;
                        goto next;
                    }
                }
            }
            av[na] = eval(); if (S->err) return 0;
            if (av[na].t) av[na] = vstr_copy(av[na].s, av[na].len);
        next:
            na++;
            sp();
            if (*S->p == ',') { S->p++; continue; }
            break;
        }
    }
    if (paren) { sp(); if (*S->p != ')') { ERR(E_SYN); return 0; } S->p++; }
    if (na != pdp->n) { ERR("Argument-count mismatch"); return 0; }
    if (S->nfrm >= MAXFRM) { ERR("Out of stack space"); return 0; }
    int was0 = S->vbase == 0;
    int oldgend = S->gend;
    if (was0) S->gend = S->nvars;
    (void)oldgend;
    push_frame(S->procs[pi].kind, pi);
    struct frame *f = &S->frm[S->nfrm - 1];
    S->vbase = S->nvars;
    for (int i = 0; i < pdp->n && !S->err; i++) {
        int vi = new_var(pdp->name[i], pdp->ty[i], 0);
        if (vi < 0) break;
        struct var *v = &S->vars[vi];
        if (pdp->arr[i]) {
            if (avar[i] < 0) { ERR(E_TYPE); break; }
            struct var *src = &S->vars[avar[i]];
            v->arr = 1; v->nd = src->nd; v->total = src->total; v->data = src->data;
            for (int k = 0; k < 3; k++) v->dim[k] = src->dim[k];
            if (src->ty != v->ty) { ERR(E_TYPE); break; }
        } else {
            struct lv l = { vi, &v->v, v->ty };
            lv_set(&l, av[i]);
            if (avar[i] >= 0 && f->nback < MAXARG && !S->vars[avar[i]].arr) { f->bidx[f->nback] = (u8)i; f->bvar[f->nback] = (u16)avar[i]; f->nback++; }
        }
    }
    if (S->err) return 0;
    S->cl = S->procs[pi].line + 1;
    S->p = S->cl < S->nl ? stmt_start(S->cl) : S->src + S->len;
    return 1;
}
static val call_user_function(int pi)
{
    val z = vint(0);
    if (S->nested >= MAXDEPTH) { ERR("Out of stack space"); return z; }
    int depth = S->nfrm, savecl = S->cl; const char *savep;
    if (!call_setup(pi)) return z;
    savep = S->frm[depth].ret_p; (void)savecl;
    S->nested++;
    int cnt = 0;
    while (S->nfrm > depth && S->state == BS_RUN && !S->err) {
        step_one();
        if ((++cnt & 0x3FF) == 0 && S->io.poll_break && S->io.poll_break()) { S->state = BS_STOP; break; }
    }
    S->nested--;
    S->jumped = 0;
    (void)savep;
    if (S->nfrm > depth) return z;                         /* the program ended inside the function */
    val r = S->retval;
    if (r.t) r = vstr_copy(r.s, r.len);
    return r;
}

/* ---------- output ---------- */
static void out_str(const char *s, int n) { if (S->io.put) for (int i = 0; i < n; i++) S->io.put(s[i]); }
static void out_c(char c) { if (S->io.put) S->io.put(c); }
static void out_val(val v)
{
    if (v.t) { out_str(v.s, v.len); return; }
    char b[48]; int l = fmt_num(&v, b);
    if (v.n.m >= 0) out_c(' ');
    out_str(b, l);
    out_c(' ');
}
static int at_end(void)                                    /* the statement is over: ':' end of line, a comment, ELSE */
{
    sp();
    char c = *S->p;
    return eolp(S->p) || c == ':' || c == '\'' || wordat(S->p, "ELSE");
}

/* ---------- statements ---------- */
static NOINL void st_print(void)
{
    int nl = 1;
    for (;;) {
        if (at_end()) break;
        if (*S->p == ';') { S->p++; nl = 0; continue; }
        if (*S->p == ',') {
            S->p++; nl = 0;
            int col = S->io.col ? S->io.col() : 0, cols = S->io.cols ? S->io.cols() : 80;
            int next = (col / 14 + 1) * 14;
            if (next + 1 >= cols) out_c('\n');
            else for (int i = col; i < next; i++) out_c(' ');
            continue;
        }
        int n;
        if ((n = wordat(S->p, "TAB")) || (n = wordat(S->p, "SPC"))) {
            int istab = up(S->p[1]) == 'A';
            S->p += n; sp();
            val a[1]; if (get_args(a, 1) != 1 || S->err) { ERR(E_SYN); return; }
            long long k = to_int_val(a[0]); if (S->err) return;
            int col = S->io.col ? S->io.col() : 0;
            if (istab) { if (k - 1 < col) { out_c('\n'); col = 0; } for (int i = col; i < k - 1; i++) out_c(' '); }
            else for (int i = 0; i < k; i++) out_c(' ');
            nl = 1;
            continue;
        }
        if (wordat(S->p, "USING")) { ERR("PRINT USING is not supported"); return; }
        val v = eval(); if (S->err) return;
        out_val(v);
        nl = 1;
    }
    if (nl) out_c('\n');
}

static NOINL void begin_input(int is_line)
{
    int ll = 0;
    S->inp_line = is_line;
    sp();
    S->prompt[0] = 0;
    int question = 1;
    if (*S->p == '"') {
        const char *s = ++S->p;
        while (!eolp(S->p) && *S->p != '"') S->p++;
        int n = (int)(S->p - s); if (n > 78) n = 78;
        for (int i = 0; i < n; i++) S->prompt[i] = s[i];
        ll = n;
        if (*S->p == '"') S->p++;
        sp();
        if (*S->p == ';') { S->p++; } else if (*S->p == ',') { S->p++; question = 0; } else { ERR(E_SYN); return; }
    }
    if (question && !is_line) { S->prompt[ll++] = '?'; S->prompt[ll++] = ' '; }
    else if (question && is_line && ll) { }
    S->prompt[ll] = 0;
    out_str(S->prompt, ll);
    S->inp_cl = S->cl; S->inp_p = S->p;
    S->state = BS_INPUT;
}
int bas_input_prompt(char *out, int max) { int n = 0; while (S->prompt[n] && n < max - 1) { out[n] = S->prompt[n]; n++; } out[n] = 0; return n; }
int bas_input_is_line(void) { return S && S->inp_line; }

void bas_input(const char *line)
{
    if (!S || S->state != BS_INPUT) return;
    S->cl = S->inp_cl; S->p = S->inp_p;
    int ll = slen_(line);
    if (S->inp_line) {                                        /* LINE INPUT: the whole line */
        struct lv l; if (!parse_lvalue(&l)) { S->state = BS_ERROR; return; }
        if (l.ty != VT_STR) { ERR(E_TYPE); S->state = BS_ERROR; return; }
        assign_str(l.addr, line, ll);
        if (S->err) { S->state = BS_ERROR; return; }
        S->state = BS_RUN; S->jumped = 0;
        return;
    }
    int pos = 0, bad = 0;                                     /* pos > ll: every field has been taken */
    S->ttop = 0;
    for (;;) {
        struct lv l; if (!parse_lvalue(&l)) { S->state = BS_ERROR; return; }
        if (pos > ll) { bad = 1; break; }
        while (pos < ll && line[pos] == ' ') pos++;
        int start = pos, fe;
        if (pos < ll && line[pos] == '"') {                   /* "quoted, with commas" */
            start = ++pos;
            while (pos < ll && line[pos] != '"') pos++;
            fe = pos;
            if (pos < ll) pos++;
            while (pos < ll && line[pos] == ' ') pos++;
        } else {
            while (pos < ll && line[pos] != ',') pos++;
            fe = pos;
            while (fe > start && line[fe - 1] == ' ') fe--;
        }
        if (pos < ll && line[pos] == ',') pos++; else pos = ll + 1;
        if (l.ty == VT_STR) { assign_str(l.addr, line + start, fe - start); if (S->err) { S->state = BS_ERROR; return; } }
        else {
            cn n; int dbl = 0, neg = 0, i = start;
            if (i < fe && (line[i] == '-' || line[i] == '+')) { neg = line[i] == '-'; i++; }
            char b[48]; int k = 0;
            for (int j = i; j < fe && k < 46; j++) b[k++] = line[j];
            b[k] = 0;
            if (k == 0) n = N(0);
            else { int used = scan_num(b, &n, &dbl); if (used != k) { bad = 1; break; } }
            if (neg) n = cn_neg(n);
            numchk(); lv_set(&l, vnum(n, dbl));
            if (S->err) { S->state = BS_ERROR; return; }
        }
        sp();
        if (*S->p == ',') { S->p++; continue; }
        break;
    }
    if (!bad && pos <= ll) bad = 1;                           /* more values than variables */
    if (bad) {
        out_str("Redo from start\n", 16);
        S->cl = S->inp_cl; S->p = S->inp_p;
        out_str(S->prompt, slen_(S->prompt));
        return;
    }
    S->state = BS_RUN; S->jumped = 0;
}

static NOINL void st_if(void)
{
    val c = eval(); if (S->err) return;
    if (c.t) { ERR(E_TYPE); return; }
    int truth = c.n.m != 0;
    sp();
    if (!match("THEN") && !wordat(S->p, "GOTO")) { ERR(E_SYN); return; }
    sp();
    int block = eolp(S->p) || *S->p == '\'';
    if (!block) {
        if (truth) { S->jumped = 1; if (isdg(*S->p)) { const char *s = S->p; while (isdg(*S->p)) S->p++; int l = find_label(s, (int)(S->p - s)); if (l < 0) ERR("Undefined label"); else goto_line(l); } return; }
        int in = 0;
        for (const char *q = S->p; !eolp(q); q++) {
            if (*q == '"') in ^= 1;
            else if (!in) {
                if (*q == '\'') break;
                int n = wordat(q, "ELSE");
                if (n && !isid(q[-1])) {
                    S->p = spq(q + n); S->jumped = 1;
                    if (isdg(*S->p)) { const char *s = S->p; while (isdg(*S->p)) S->p++; int l = find_label(s, (int)(S->p - s)); if (l < 0) ERR("Undefined label"); else goto_line(l); }
                    return;
                }
            }
        }
        while (!eolp(S->p)) S->p++;
        S->jumped = 1;
        return;
    }
    if (truth) return;
    for (;;) {                                                /* a block IF whose condition is false: the next ELSEIF / ELSE / END IF */
        int k = scan(SC_IF);
        if (k == C_EOF) { ERR("Block IF without END IF"); return; }
        if (k == C_ELSEIF) {
            S->p = spq(S->p + 6);
            val c2 = eval(); if (S->err) return;
            if (c2.t) { ERR(E_TYPE); return; }
            sp(); if (!match("THEN")) { ERR(E_SYN); return; }
            if (c2.n.m != 0) { S->jumped = 1; return; }
            continue;
        }
        if (k == C_ELSE) { S->p = spq(S->p + 4); S->jumped = 1; return; }
        S->p = spq(S->p + 3); S->p = spq(S->p + 2); S->jumped = 1;     /* END IF */
        return;
    }
}

static NOINL void st_for(void)
{
    struct lv l; if (!parse_lvalue(&l)) return;
    if (l.ty == VT_STR || S->vars[l.var].arr) { ERR(E_TYPE); return; }
    sp(); if (*S->p != '=') { ERR(E_SYN); return; }
    S->p++;
    val a = eval(); if (S->err) return;
    lv_set(&l, a);
    if (!match("TO")) { ERR(E_SYN); return; }
    val b = eval(); if (S->err) return;
    val st = vint(1);
    if (match("STEP")) { st = eval(); if (S->err) return; }
    if (a.t || b.t || st.t) { ERR(E_TYPE); return; }
    if (S->nctl >= MAXCTL) { ERR("Out of stack space"); return; }
    cn cur = *(cn *)l.addr;
    int up_ = st.n.m >= 0;
    int run = up_ ? cn_cmp(cur, b.n) <= 0 : cn_cmp(cur, b.n) >= 0;
    if (!run) {
        int k = scan(SC_NEXT);
        if (k == C_EOF) { ERR("FOR without NEXT"); return; }
        advance_stmt(); S->jumped = 1;
        return;
    }
    struct ctl *c = &S->ctl[S->nctl++];
    c->kind = CT_FOR; c->var = (u16)l.var; c->line = S->cl; c->p = S->p; c->lim = b.n; c->step = st.n;
}
static NOINL void st_next(void)
{
    for (;;) {
        sp();
        int want = -1;
        char nm[20]; int ty; const char *end;
        if (isal(*S->p) && norm_name(S->p, nm, &ty, &end)) { want = find_var(nm, ty, 0, 0); S->p = end; if (want < 0) { ERR("NEXT without FOR"); return; } }
        int k = S->nctl - 1;
        while (k >= 0 && !(S->ctl[k].kind == CT_FOR && (want < 0 || S->ctl[k].var == want))) { if (want < 0) break; k--; }
        if (k < 0 || S->ctl[k].kind != CT_FOR) { ERR("NEXT without FOR"); return; }
        S->nctl = k + 1;
        struct ctl *c = &S->ctl[k];
        struct var *v = &S->vars[c->var];
        cn nv = cn_add(v->v.n, c->step); numchk();
        if (v->ty == VT_INT && (cn_cmp(nv, N(32767)) > 0)) { }
        v->v.n = nv;
        int more = c->step.m >= 0 ? cn_cmp(nv, c->lim) <= 0 : cn_cmp(nv, c->lim) >= 0;
        if (more) { S->cl = c->line; S->p = c->p; S->jumped = 1; return; }
        S->nctl = k;
        sp();
        if (*S->p == ',') { S->p++; continue; }
        return;
    }
}

static NOINL void st_while(const char *start)
{
    val c = eval(); if (S->err) return;
    if (c.t) { ERR(E_TYPE); return; }
    if (c.n.m == 0) {
        int k = scan(SC_WEND);
        if (k == C_EOF) { ERR("WHILE without WEND"); return; }
        advance_stmt(); S->jumped = 1;
        return;
    }
    if (S->nctl >= MAXCTL) { ERR("Out of stack space"); return; }
    struct ctl *k = &S->ctl[S->nctl++];
    k->kind = CT_WHILE; k->line = S->cl; k->p = start;
}
static void st_wend(void)
{
    if (S->nctl == 0 || S->ctl[S->nctl - 1].kind != CT_WHILE) { ERR("WEND without WHILE"); return; }
    struct ctl *k = &S->ctl[--S->nctl];
    S->cl = k->line; S->p = k->p; S->jumped = 1;
}
static NOINL void st_do(const char *start)
{
    sp();
    int w = wordat(S->p, "WHILE"), u = w ? 0 : wordat(S->p, "UNTIL");
    if (w || u) {
        S->p += w ? w : u;
        val c = eval(); if (S->err) return;
        if (c.t) { ERR(E_TYPE); return; }
        int go = (c.n.m != 0) == (w != 0);
        if (!go) {
            int k = scan(SC_LOOP);
            if (k == C_EOF) { ERR("DO without LOOP"); return; }
            advance_stmt(); S->jumped = 1;
            return;
        }
    }
    if (S->nctl >= MAXCTL) { ERR("Out of stack space"); return; }
    struct ctl *k = &S->ctl[S->nctl++];
    k->kind = CT_DO; k->line = S->cl; k->p = start;
}
static NOINL void st_loop(void)
{
    if (S->nctl == 0 || S->ctl[S->nctl - 1].kind != CT_DO) { ERR("LOOP without DO"); return; }
    struct ctl *k = &S->ctl[--S->nctl];
    sp();
    int w = wordat(S->p, "WHILE"), u = w ? 0 : wordat(S->p, "UNTIL");
    int go = 1;
    if (w || u) {
        S->p += w ? w : u;
        val c = eval(); if (S->err) return;
        if (c.t) { ERR(E_TYPE); return; }
        go = (c.n.m != 0) == (w != 0);
    }
    if (go) { S->cl = k->line; S->p = k->p; S->jumped = 1; }
}

static int case_matches(struct selv *sv)                  /* the clause list after CASE; the value is sv */
{
    for (;;) {
        sp();
        int hit = 0;
        if (match("ELSE")) return 1;
        if (match("IS")) {
            sp(); const char *q = S->p; int lt = 0, gt = 0, eq = 0;
            while (*q == '<' || *q == '>' || *q == '=') { if (*q == '<') lt = 1; else if (*q == '>') gt = 1; else eq = 1; q++; }
            S->p = q;
            val v = eval(); if (S->err) return 0;
            int c;
            if (sv->isstr) { if (!v.t) { ERR(E_TYPE); return 0; } val a = vstr(sv->s, sv->len); c = cmpv(a, v); }
            else { if (v.t) { ERR(E_TYPE); return 0; } c = cn_cmp(sv->n, v.n); }
            hit = c < 0 ? lt : c > 0 ? gt : eq;
        } else {
            val v = eval(); if (S->err) return 0;
            if (sv->isstr != v.t) { ERR(E_TYPE); return 0; }
            if (match("TO")) {
                val w = eval(); if (S->err) return 0;
                if (sv->isstr != w.t) { ERR(E_TYPE); return 0; }
                if (sv->isstr) { val a = vstr(sv->s, sv->len); hit = cmpv(a, v) >= 0 && cmpv(a, w) <= 0; }
                else hit = cn_cmp(sv->n, v.n) >= 0 && cn_cmp(sv->n, w.n) <= 0;
            } else if (sv->isstr) { val a = vstr(sv->s, sv->len); hit = cmpv(a, v) == 0; }
            else hit = cn_cmp(sv->n, v.n) == 0;
        }
        if (hit) {                                            /* the rest of the list does not matter */
            int in = 0;
            while (!eolp(S->p) && (in || (*S->p != ':' && *S->p != '\''))) { if (*S->p == '"') in ^= 1; S->p++; }
            return 1;
        }
        sp();
        if (*S->p == ',') { S->p++; continue; }
        return 0;
    }
}
static NOINL void st_select(void)
{
    if (!match("CASE")) { ERR(E_SYN); return; }
    val v = eval(); if (S->err) return;
    if (S->nsel >= MAXSEL) { ERR("Out of stack space"); return; }
    struct selv *sv = &S->sel[S->nsel++];
    sv->isstr = v.t;
    if (v.t) { if (v.len > 63) { ERR(E_STR); return; } sv->len = (u8)v.len; for (int i = 0; i < v.len; i++) sv->s[i] = v.s[i]; }
    else sv->n = v.n;
    for (;;) {
        int k = scan(SC_CASE);
        if (k == C_EOF) { ERR("SELECT CASE without END SELECT"); return; }
        if (k == C_ENDSEL) { S->jumped = 1; return; }          /* nothing matched: END SELECT pops the value */
        S->p = spq(S->p + 4);
        if (case_matches(sv)) { S->jumped = 1; return; }
        if (S->err) return;
    }
}

static NOINL void st_dim(int shared_default)
{
    int shared = shared_default;
    if (match("SHARED")) shared = 1;
    for (;;) {
        char nm[20]; int ty; const char *end; sp();
        if (!norm_name(S->p, nm, &ty, &end)) { ERR(E_SYN); return; }
        S->p = end;
        int isarr = *spq(S->p) == '(';
        int ub[3], nd = 0;
        if (isarr) {
            sp(); S->p++;
            for (;;) {
                val v = eval(); if (S->err) return;
                long long x = to_int_val(v); if (S->err) return;
                if (match("TO")) { val w = eval(); if (S->err) return; x = to_int_val(w); }
                if (nd >= 3) { ERR(E_SYN); return; }
                ub[nd++] = (int)x;
                sp();
                if (*S->p == ',') { S->p++; continue; }
                if (*S->p == ')') { S->p++; break; }
                ERR(E_SYN); return;
            }
        }
        const char *q = S->p; int at = as_type(&q);
        if (at >= 0) { S->p = q; ty = at; }
        int old = find_var(nm, ty, 0, 0);
        if (old >= 0 && old >= S->vbase) { if (S->vars[old].arr || isarr) { ERR("Duplicate definition"); return; } }
        int vi;
        if (old >= S->vbase && old >= 0) { vi = old; S->vars[vi].ty = (u8)ty; mzero(&S->vars[vi].v, sizeof S->vars[vi].v); }
        else vi = find_var(nm, ty, 1, shared);
        if (vi < 0) return;
        S->vars[vi].ty = (u8)ty;
        if (shared && S->vbase == 0) S->vars[vi].shared = 1;
        if (isarr) { make_array(vi, nd, ub); if (S->err) return; }
        sp();
        if (*S->p == ',') { S->p++; continue; }
        break;
    }
}
static NOINL void st_const(void)
{
    for (;;) {
        struct lv l; if (!parse_lvalue(&l)) return;
        sp(); if (*S->p != '=') { ERR(E_SYN); return; }
        S->p++;
        val v = eval(); if (S->err) return;
        lv_set(&l, v);
        S->vars[l.var].shared = (u8)(S->vbase == 0);
        sp();
        if (*S->p == ',') { S->p++; continue; }
        break;
    }
}

static int data_next(char *buf, int max, int *quoted)    /* the next DATA item; 0 = none left */
{
    for (;;) {
        if (!S->dstarted) { S->dl = -1; S->dp = 0; S->dstarted = 1; }
        if (!S->dp) {                                        /* find the next line that holds DATA */
            int l = S->dl + 1;
            for (; l < S->nl; l++) { const char *q = stmt_start(l); int n = wordat(q, "DATA"); if (n) { S->dl = l; S->dp = spq(q + n); break; } }
            if (l >= S->nl) return 0;
        }
        const char *q = spq(S->dp);
        if (eolp(q)) { S->dp = 0; continue; }
        int n = 0; *quoted = 0;
        if (*q == '"') { *quoted = 1; q++; while (!eolp(q) && *q != '"') { if (n < max - 1) buf[n++] = *q; q++; } if (*q == '"') q++; q = spq(q); }
        else { while (!eolp(q) && *q != ',') { if (n < max - 1) buf[n++] = *q; q++; } while (n > 0 && buf[n - 1] == ' ') n--; }
        buf[n] = 0;
        if (*q == ',') q++;
        S->dp = eolp(q) ? 0 : q;
        return 1;
    }
}
static NOINL void st_read(void)
{
    for (;;) {
        struct lv l; if (!parse_lvalue(&l)) return;
        char b[STRMAX]; int quoted;
        if (!data_next(b, sizeof b, &quoted)) { ERR("Out of DATA"); return; }
        if (l.ty == VT_STR) { assign_str(l.addr, b, slen_(b)); if (S->err) return; }
        else {
            cn n; int dbl, neg = 0, i = 0;
            if (b[0] == '-' || b[0] == '+') { neg = b[0] == '-'; i = 1; }
            int used = scan_num(b + i, &n, &dbl);
            if (!used || b[i + used]) { ERR("Syntax error in DATA"); return; }
            if (neg) n = cn_neg(n);
            numchk(); lv_set(&l, vnum(n, dbl));
            if (S->err) return;
        }
        sp();
        if (*S->p == ',') { S->p++; continue; }
        break;
    }
}

static NOINL void st_exit(void)
{
    sp();
    int ctlk = 0, scank = 0;
    if (match("FOR")) { ctlk = CT_FOR; scank = SC_NEXT; }
    else if (match("DO")) { ctlk = CT_DO; scank = SC_LOOP; }
    else if (match("SUB") || match("FUNCTION")) { do_return_proc(); return; }
    else { ERR(E_SYN); return; }
    int k = S->nctl - 1;
    while (k >= 0 && S->ctl[k].kind != ctlk) k--;
    if (k < 0) { ERR(ctlk == CT_FOR ? "EXIT FOR outside a FOR" : "EXIT DO outside a DO"); return; }
    S->nctl = k;
    if (scan(scank) == C_EOF) { ERR("EXIT without end of loop"); return; }
    advance_stmt();
    S->jumped = 1;
}

static NOINL void do_goto_label(int gosub)
{
    sp();
    const char *s = S->p;
    while (isid(*S->p)) S->p++;
    int n = (int)(S->p - s);
    if (!n) { ERR(E_SYN); return; }
    int l = find_label(s, n);
    if (l < 0) { ERR("Undefined label"); return; }
    if (gosub) {
        if (S->nfrm >= MAXFRM) { ERR("Out of stack space"); return; }
        push_frame(F_GOSUB, -1);
    }
    goto_line(l);
}

static NOINL void st_swap(void)
{
    struct lv a, b;
    if (!parse_lvalue(&a)) return;
    sp(); if (*S->p != ',') { ERR(E_SYN); return; }
    S->p++;
    if (!parse_lvalue(&b)) return;
    if ((a.ty == VT_STR) != (b.ty == VT_STR)) { ERR(E_TYPE); return; }
    val va = lv_get(&a), vb = lv_get(&b);
    if (va.t) { va = vstr_copy(va.s, va.len); vb = vstr_copy(vb.s, vb.len); }
    lv_set(&a, vb); lv_set(&b, va);
}

static void exec_stmt(void)
{
    const char *start = S->p;
    int n, k = kwlookup(S->p, &n);
    if (k == K_NONE) {
        /* assignment or a SUB called without CALL */
        char nm[20]; int ty; const char *end;
        if (isal(*S->p) && norm_name(S->p, nm, &ty, &end)) {
            int pi = proc_find(nm, F_SUB);
            if (pi >= 0) { S->p = end; if (call_setup(pi)) S->jumped = 1; return; }
        }
        struct lv l; if (!parse_lvalue(&l)) return;
        sp(); if (*S->p != '=') { ERR(E_SYN); return; }
        S->p++;
        val v = eval(); if (S->err) return;
        lv_set(&l, v);
        return;
    }
    S->p += n;
    switch (k) {
    case K_PRINT: st_print(); break;
    case K_LET: { struct lv l; if (!parse_lvalue(&l)) return; sp(); if (*S->p != '=') { ERR(E_SYN); return; } S->p++; val v = eval(); if (S->err) return; lv_set(&l, v); break; }
    case K_INPUT:
        if (S->nested) { ERR("INPUT is not allowed in a FUNCTION"); return; }
        begin_input(0); break;
    case K_LINE:
        if (!match("INPUT")) { ERR(E_SYN); return; }
        if (S->nested) { ERR("INPUT is not allowed in a FUNCTION"); return; }
        begin_input(1); break;
    case K_IF: case K_ELSEIF:
        if (k == K_ELSEIF) { goto skip_to_endif; }
        st_if(); break;
    case K_ELSE:
    skip_to_endif:
        if (start == stmt_start(S->cl)) {                      /* a block ELSE / ELSEIF reached from the true branch: on to END IF */
            int r = scan(SC_ENDIF);
            if (r == C_EOF) { ERR("Block IF without END IF"); return; }
            advance_stmt(); S->jumped = 1;
        } else { while (!eolp(S->p)) S->p++; S->jumped = 1; }
        break;
    case K_FOR: st_for(); break;
    case K_NEXT: st_next(); break;
    case K_WHILE: st_while(start); break;
    case K_WEND: st_wend(); break;
    case K_DO: st_do(start); break;
    case K_LOOP: st_loop(); break;
    case K_GOTO: do_goto_label(0); break;
    case K_GOSUB: do_goto_label(1); break;
    case K_RETURN: {
        if (S->nfrm == 0 || S->frm[S->nfrm - 1].kind != F_GOSUB) { ERR("RETURN without GOSUB"); return; }
        struct frame *f = &S->frm[--S->nfrm];
        S->cl = f->ret_line; S->p = f->ret_p; S->jumped = 1;
        S->nctl = f->ctl; S->nsel = f->sel;
        break; }
    case K_END: {
        sp();
        if (match("IF")) break;
        if (match("SELECT")) { if (S->nsel > 0) S->nsel--; break; }
        if (match("SUB") || match("FUNCTION")) { do_return_proc(); break; }
        S->state = BS_END; break; }
    case K_STOP: case K_SYSTEM: S->state = BS_END; break;
    case K_SELECT: st_select(); break;
    case K_CASE: {                                            /* the end of a case's statements: on to END SELECT */
        int r = scan(SC_ENDSEL);
        if (r == C_EOF) { ERR("SELECT CASE without END SELECT"); return; }
        S->jumped = 1;
        break; }
    case K_DIM: case K_REDIM: st_dim(0); break;
    case K_CONST: st_const(); break;
    case K_SWAP: st_swap(); break;
    case K_CLS: if (S->io.cls) S->io.cls(); break;
    case K_LOCATE: {
        int r = 0, c = 0;
        sp();
        if (!at_end() && *S->p != ',') { val v = eval(); if (S->err) return; r = (int)to_int_val(v); }
        sp();
        if (*S->p == ',') { S->p++; sp(); if (!at_end() && *S->p != ',') { val v = eval(); if (S->err) return; c = (int)to_int_val(v); } }
        if (S->err) return;
        if (S->io.locate) S->io.locate(r, c);
        while (!at_end()) { if (*S->p == ',') S->p++; else { (void)eval(); if (S->err) return; } sp(); }
        break; }
    case K_COLOR: {
        int fg = -1, bg = -1;
        sp();
        if (!at_end() && *S->p != ',') { val v = eval(); if (S->err) return; fg = (int)to_int_val(v); }
        sp();
        if (*S->p == ',') { S->p++; sp(); if (!at_end() && *S->p != ',') { val v = eval(); if (S->err) return; bg = (int)to_int_val(v); } }
        if (S->err) return;
        if (S->io.color) S->io.color(fg, bg);
        while (!at_end()) { if (*S->p == ',') S->p++; else { (void)eval(); if (S->err) return; } sp(); }
        break; }
    case K_REM: case K_DATA: while (!eolp(S->p)) S->p++; break;
    case K_DECLARE: case K_OPTION: case K_DEF: while (!eolp(S->p) && *S->p != ':') S->p++; break;
    case K_READ: st_read(); break;
    case K_RESTORE: {
        S->dstarted = 1; S->dl = -1; S->dp = 0;
        sp();
        if (!at_end()) {
            const char *s = S->p; while (isid(*S->p)) S->p++;
            int l = find_label(s, (int)(S->p - s));
            if (l < 0) { ERR("Undefined label"); return; }
            S->dl = l - 1;
        }
        break; }
    case K_SUB: case K_FUNCTION: {                            /* the definition is in the way of the main program: jump over it */
        int r = scan(SC_ENDPROC);
        if (r == C_EOF) { ERR("SUB without END SUB"); return; }
        advance_stmt(); S->jumped = 1;
        break; }
    case K_CALL: {
        char nm[20]; int ty; const char *end; sp();
        if (!norm_name(S->p, nm, &ty, &end)) { ERR(E_SYN); return; }
        int pi = proc_find(nm, F_SUB);
        if (pi < 0) { ERR("Undefined SUB"); return; }
        S->p = end;
        if (call_setup(pi)) S->jumped = 1;
        break; }
    case K_EXIT: st_exit(); break;
    case K_RANDOMIZE: {
        sp();
        if (at_end()) S->seed ^= S->io.ms ? S->io.ms() * 2654435761u : 12345u;
        else { val v = eval(); if (S->err) return; long long x = to_int_val(v); S->seed = (u32)x * 2654435761u + 1u; }
        break; }
    case K_SLEEP: {
        sp();
        if (!at_end()) {
            val v = eval(); if (S->err) return;
            if (v.t) { ERR(E_TYPE); return; }
            if (S->nested) break;
            long long ms = 0; cn t = cn_mul(v.n, N(1000)); cn_to_ll(t, &ms);
            if (ms > 0 && S->io.ms) { S->wake = S->io.ms() + (unsigned)ms; S->state = BS_SLEEP; }
        }
        break; }
    case K_BEEP: if (S->io.beep) S->io.beep(); break;
    default: ERR(E_SYN); break;
    }
}

/* one step: a statement, or the end of a line */
static void step_one(void)
{
    int mark = S->ttop;
    if (S->cl >= S->nl) { S->state = BS_END; return; }
    S->jumped = 0;
    sp();
    if (eolp(S->p) || *S->p == '\'') {
        if (S->cl + 1 >= S->nl) { S->cl = S->nl; S->state = BS_END; return; }
        S->cl++; S->p = stmt_start(S->cl);
        return;
    }
    if (*S->p == ':') { S->p++; return; }
    exec_stmt();
    if (S->err) { S->state = BS_ERROR; return; }
    S->ttop = mark;
    if (S->state != BS_RUN || S->jumped) return;
    sp();
    if (*S->p == ':') { S->p++; return; }
    if (eolp(S->p) || *S->p == '\'') return;
    if (wordat(S->p, "ELSE")) { exec_stmt(); if (S->err) S->state = BS_ERROR; return; }
    ERR(E_SYN);
    S->state = BS_ERROR;
}

/* ---------- the host's side ---------- */
int bas_start(const char *src, int len, const struct bas_io *io, void *mem, u32 memsize)
{
    if (memsize < sizeof(struct bas)) { S = 0; return -1; }
    S = mem;
    mzero(S, sizeof *S);
    S->src = src; S->len = len;
    S->io = *io;
    S->seed = S->io.ms ? S->io.ms() * 2654435761u + 7u : 12345u;
    cn_begin();
    S->nl = 0; S->ls[S->nl++] = 0;
    for (int i = 0; i < len; i++) if (src[i] == '\n') {
        if (S->nl >= MAXLINES) { S->err = "Program is too long"; S->errline = S->nl; S->state = BS_ERROR; return -1; }
        S->ls[S->nl++] = (u16)(i + 1);
    }
    S->cl = 0;
    collect_procs();
    if (S->err) { S->state = BS_ERROR; return -1; }
    S->cl = 0; S->p = stmt_start(0);
    S->state = BS_RUN;
    return 0;
}
int bas_step(int budget)
{
    if (!S) return BS_IDLE;
    if (S->state == BS_SLEEP) { if (!S->io.ms || (int)(S->io.ms() - S->wake) >= 0) S->state = BS_RUN; else return BS_SLEEP; }
    while (budget-- > 0 && S->state == BS_RUN) step_one();
    return S->state;
}
int bas_state(void) { return S ? S->state : BS_IDLE; }
void bas_stop(void) { if (S && (S->state == BS_RUN || S->state == BS_INPUT || S->state == BS_SLEEP)) S->state = BS_STOP; }
const char *bas_error(void) { return S && S->err ? S->err : ""; }
int bas_error_line(void) { return S && S->err ? S->errline : 0; }
void bas_seed(unsigned seed) { if (S) S->seed = seed; }
