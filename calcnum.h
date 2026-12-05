#ifndef DCYC_CALCNUM_H
#define DCYC_CALCNUM_H
/* The calculator's numbers: decimal floating point made of integers only (no FPU, no libgcc): value = m * 10^e with a 15-digit mantissa,
 * exponent range about 1e-100 .. 1e100. Everything the calculator knows (+ - * / ^ mod ! sqrt sin cos tan asin acos atan ln log exp abs
 * pi e Ans, brackets, implicit multiplication "2pi") is evaluated here from a text expression. */
typedef struct { long long m; int e; } cn;          /* m is 0, or 15 digits (1e14 <= |m| < 1e15) */
enum { CE_OK = 0, CE_SYNTAX, CE_DIV0, CE_DOMAIN, CE_RANGE };

void cn_set_int(cn *r, long long v);
int  calc_eval(const char *expr, int degrees, const cn *ans, cn *out);       /* 0 = CE_OK, else the error */
void cn_format(const cn *v, char *out, int max, int digits);                /* digits = significant digits (4..12) */
int  cn_is_zero(const cn *v);
const char *calc_error_text(int err);

/* M36: the same arithmetic for the Basic interpreter (kernel/basic.c). Every operation may set an error; cn_fault() says which (CE_*) and clears it. */
void cn_begin(void);                                  /* once before a series of operations (sets up the constants) */
int  cn_fault(void);
cn   cn_make(long long m, int e);                     /* m * 10^e */
cn   cn_add(cn a, cn b);
cn   cn_sub(cn a, cn b);
cn   cn_mul(cn a, cn b);
cn   cn_div(cn a, cn b);
cn   cn_neg(cn a);
int  cn_cmp(cn a, cn b);                              /* -1, 0, 1 */
int  cn_to_ll(cn a, long long *v);                    /* 0 = a whole number in range; 1 = it had a fraction (v is cut toward 0); -1 = too big */
cn   cn_sqrt(cn a);
cn   cn_exp(cn a);
cn   cn_ln(cn a);
cn   cn_pow(cn a, cn b);
cn   cn_sin(cn a);                                    /* the angle is in radians */
cn   cn_cos(cn a);
cn   cn_tan(cn a);
cn   cn_atn(cn a);
#endif
