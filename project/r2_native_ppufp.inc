/* Verbatim copy of the ppu_lifter.py preamble FP helpers (recompiled\ppu_recomp_003.cpp lines 9-348): the r2-native
 * tie paths (r2_native_ties.inc) evaluate the guest single-precision maths of 00636000 with the exact helpers the lift
 * uses (ppu_fmas = fmsubs round-to-odd under ppu_fp_fmas_exact). Included inside namespace tfp. Regenerate if the lifter
 * preamble changes. */
/* Float->int conversion per Book I 4.6.7: SATURATE out-of-range (positive
 * overflow => max, negative => min, NaN => min) and honor the rounding mode
 * (rn=1: FPSCR default round-to-nearest-even via nearbyint; rn=0: the z
 * forms truncate). A plain C cast here is UB on overflow/NaN and MSVC
 * sign-flips positive overflow to INT_MIN on x86. */
static inline uint32_t ppu_f2i32(double v, int rn)
{
    if (v != v) return 0x80000000u;
    double r = rn ? nearbyint(v) : trunc(v);
    if (r >= 2147483647.0)  return 0x7FFFFFFFu;
    if (r <= -2147483648.0) return 0x80000000u;
    return (uint32_t)(int32_t)r;
}
static inline uint64_t ppu_f2i64(double v, int rn)
{
    if (v != v) return 0x8000000000000000ULL;
    double r = rn ? nearbyint(v) : trunc(v);
    if (r >= 9223372036854775807.0)  return 0x7FFFFFFFFFFFFFFFULL;
    if (r <= -9223372036854775808.0) return 0x8000000000000000ULL;
    return (uint64_t)(int64_t)r;
}

/* PPC FP NaN semantics (Book I 4.6.5.2): a propagated input NaN keeps its
 * sign and payload and is QUIETED, selected in operand order; an invalid
 * operation with no NaN inputs produces the DEFAULT QNaN
 * 0x7FF8000000000000 (positive). x86's default "real indefinite" is
 * NEGATIVE (0xFFF8...), so plain C expressions diverge on every inf-inf,
 * 0*inf and 0/0. The fmadd family also needs a REAL fused fma(): the
 * unfused a*b+c double-rounds away cancellation residuals (newlib atan2's
 * argument reduction depends on the fused residual; wave's colour wheel
 * painted garbage without it). */
static inline double ppu_fp_quiet(double x)
{
    uint64_t b; memcpy(&b, &x, 8);
    b |= 0x0008000000000000ULL;
    memcpy(&x, &b, 8);
    return x;
}
static inline double ppu_fp_default_qnan(void)
{
    uint64_t q = 0x7FF8000000000000ULL; double d;
    memcpy(&d, &q, 8);
    return d;
}
static inline double ppu_fp_bin(double a, double b, double r)
{
    if (a != a) return ppu_fp_quiet(a);
    if (b != b) return ppu_fp_quiet(b);
    if (r != r) return ppu_fp_default_qnan();
    return r;
}
static inline double ppu_fadd(double a, double b) { return ppu_fp_bin(a, b, a + b); }
static inline double ppu_fsub(double a, double b) { return ppu_fp_bin(a, b, a - b); }
static inline double ppu_fmul(double a, double b) { return ppu_fp_bin(a, b, a * b); }
static inline double ppu_fdiv(double a, double b) { return ppu_fp_bin(a, b, a / b); }
/* FRT = (neg_res ? - : +)([FRA*FRC] + (neg_b ? -FRB : FRB)), fused.
 * NaN priority: FRA, FRB, FRC (negations never apply to propagated NaNs). */
static inline double ppu_fmadd_core(double a, double c, double b, int neg_b, int neg_res)
{
    if (a != a) return ppu_fp_quiet(a);
    if (b != b) return ppu_fp_quiet(b);
    if (c != c) return ppu_fp_quiet(c);
    double r = fma(a, c, neg_b ? -b : b);
    if (r != r) return ppu_fp_default_qnan();
    return neg_res ? -r : r;
}
/* Round to single: the result must be representable in single format, NaNs
 * included -- their payload is truncated to the single fraction (as RPCS3). */
static inline double ppu_fp_single(double r)
{
    return (double)(float)r;
}
/* Single-precision multiply-add family (fmadds / fmsubs / fnmadds / fnmsubs),
 * PS3-exact. The Cell rounds the exact a*c+b ONCE, to single. fma() to double
 * followed by a conversion to single rounds twice and is wrong when the double
 * lands exactly on a single halfway point (a = c = 1+2^-12, b = 2^-100: PS3
 * 0x1.002002p+0, double-then-single 0x1.002p+0). Fix: make the double step
 * round-to-odd (53 >= 24+2 bits, so the following single rounding is then
 * correct). Only results on a single halfway pattern (or in the single
 * subnormal range) can be affected, so the fast path is one integer test; the
 * cold path computes the sign of the exact error a*c+b-r with error-free
 * transforms and, when it is non-zero, moves r one double ulp toward it (r is
 * even there, so that is the odd neighbour). ppu_fp_fmas_exact
 * (PS3_PPU_FMAS_EXACT, default 1); 0 = round twice, as before. FPSCR status
 * bits (FI/FR/XX) are not modelled by the port, as for every other FP op. */
static inline void ppu_fp_two_sum(double a, double b, double* s, double* e)
{
    double x = a + b, bv = x - a, av = x - bv;
    *s = x;
    *e = (a - av) + (b - bv);
}
/* Sign of t[0]+t[1]+t[2]+t[3], exactly (Shewchuk grow-expansion: the largest
 * non-zero component of a non-overlapping expansion has the sign of the sum). */
static inline int ppu_fp_sign_sum4(const double* t)
{
    double e[4];
    int n = 0;
    for (int i = 0; i < 4; i++) {
        double q = t[i];
        int m = 0;
        for (int j = 0; j < n; j++) {
            double s, h;
            ppu_fp_two_sum(q, e[j], &s, &h);
            if (h != 0.0) e[m++] = h;
            q = s;
        }
        if (q != 0.0) e[m++] = q;
        n = m;
    }
    return n ? (e[n - 1] > 0.0 ? 1 : -1) : 0;
}
#if defined(__GNUC__) || defined(__clang__)
__attribute__((noinline, cold))
#endif
static double ppu_fp_fmas_rto(double a, double c, double b, double r)
{
    uint64_t u;
    double p = a * c, t[4];
    int s;
    if (a == 0.0 || c == 0.0) return r;               /* exact = b (+-0 rules done by fma) */
    if (fabs(p) < 0x1p-960) {
        /* a*c far below any single ulp: p / p_lo may be inexact, but the sum is
         * b nudged by a*c, whose sign is all that matters. */
        if (r != b) return r;                         /* tiny result: rounds to +-0 */
        s = (signbit(a) != signbit(c)) ? -1 : 1;
    } else {
        t[0] = p;
        t[1] = fma(a, c, -p);                         /* exact product residual */
        t[2] = b;
        t[3] = -r;
        s = ppu_fp_sign_sum4(t);
    }
    if (s == 0) return r;
    memcpy(&u, &r, 8);
    if (u & 1) return r;                              /* already the odd neighbour */
    /* one ulp toward the error (|r| < 2^129 here, so no overflow / exponent edge
     * issues: integer +-1 on the magnitude bits is nextafter) */
    if ((s > 0) == !signbit(r)) u += 1; else u -= 1;
    memcpy(&r, &u, 8);
    return r;
}
/* FRT = round_single((neg_res ? - : +)([FRA*FRC] + (neg_b ? -FRB : FRB))).
 * NaN priority FRA, FRB, FRC; NaN payloads truncate to single (ppu_fp_single). */
static inline double ppu_fmas(double a, double c, double b, int neg_b, int neg_res)
{
    if (a != a) return ppu_fp_single(ppu_fp_quiet(a));
    if (b != b) return ppu_fp_single(ppu_fp_quiet(b));
    if (c != c) return ppu_fp_single(ppu_fp_quiet(c));
    double bb = neg_b ? -b : b;
    double r = fma(a, c, bb);
    if (r != r) return ppu_fp_default_qnan();
    uint64_t u; memcpy(&u, &r, 8);
    uint32_t ex = (uint32_t)(u >> 52) & 0x7FF;
    /* single halfway pattern for normal singles (|r| in [2^-126, 2^129)), or
     * the single subnormal range [2^-150, 2^-126) */
    if (__builtin_expect((((u & 0x1FFFFFFFull) == 0x10000000ull) && ex >= 897 && ex < 1152) ||
                         (ex >= 873 && ex < 897), 0) && ppu_fp_fmas_exact)
        r = ppu_fp_fmas_rto(a, c, bb, r);
    double f = (double)(float)r;
    return neg_res ? -f : f;
}
/* Single-precision add / subtract / multiply / divide (fadds / fsubs / fmuls /
 * fdivs), PS3-exact. The Cell rounds the exact result once, to single; the
 * double operation followed by a conversion to single rounds twice. That is
 * harmless when both inputs are singles (53 >= 2*24+2, Figueroa), but with
 * true double inputs (lfd, fsqrt, fcfid results, double-precision arithmetic)
 * a double result exactly on a single halfway point may round the wrong way.
 * Same fix as ppu_fmas: round-to-odd double step from an exact error term
 * (TwoSum / fma product residual / fma division residual), then to single.
 * Only results on a single halfway pattern, or in the single subnormal range,
 * take the cold path. ppu_fp_farith_exact (PS3_PPU_FARITH_EXACT, default 1);
 * 0 = round twice, as before. */
/* r on a single halfway pattern (low 29 bits 1000..0), or |r| in the single
 * subnormal range [2^-150, 2^-126): two integer tests, branch-free. Out-of-range
 * ties (|r| >= 2^129 or < 2^-150, NaN payloads) only reach the cold path, which
 * leaves them alone or rounds to odd harmlessly. */
static inline int ppu_fp_s_tie(double r)
{
    uint64_t u; memcpy(&u, &r, 8);
    return ((u & 0x1FFFFFFFull) == 0x10000000ull) | ((u << 1) - (873ull << 53) < (24ull << 53));
}
/* both inputs exact singles: the double result rounded to single is already
 * correctly rounded (53 >= 2*24+2), so no correction is needed */
static inline int ppu_fp_both_single(double a, double b)
{
    return (double)(float)a == a && (double)(float)b == b;
}
/* op 0: r = a + b, 1: r = a * b, 2: r = a / b; r non-zero, no NaN inputs */
#if defined(__GNUC__) || defined(__clang__)
__attribute__((noinline, cold))
#endif
static double ppu_fp_arith_rto(int op, double a, double b, double r)
{
    int s;
    uint64_t u;
    if (!isfinite(r)) return r;
    if (op == 0) {
        double bv = r - a, av = r - bv;
        double e = (a - av) + (b - bv);               /* exact a + b - r */
        s = (e > 0.0) - (e < 0.0);
    } else if (op == 1) {
        double e = fma(a, b, -r);                     /* exact a * b - r */
        s = (e > 0.0) - (e < 0.0);
    } else {
        /* scale both by a power of two (quotient unchanged) so the residual
         * a - r*b cannot underflow; |r| in [2^-150, 2^129) bounds |a| then */
        if (fabs(b) < 0x1p-500)      { a *= 0x1p600;  b *= 0x1p600; }
        else if (fabs(b) > 0x1p500)  { a *= 0x1p-600; b *= 0x1p-600; }
        double e = fma(-r, b, a);                     /* exact a - r*b */
        s = (e > 0.0) - (e < 0.0);
        if (b < 0.0) s = -s;                          /* sign of a/b - r */
    }
    if (s == 0) return r;
    memcpy(&u, &r, 8);
    if (u & 1) return r;
    if ((s > 0) == !signbit(r)) u += 1; else u -= 1;
    memcpy(&r, &u, 8);
    return r;
}
/* fadds / fsubs: single + single often lands exactly on a single halfway point
 * (a 25-bit sum), so the input test is folded in branch-free (no mispredicted
 * branch on those exact ties); fmuls / fdivs single ties are rare. */
static inline double ppu_fadds(double a, double b)
{
    double r = ppu_fadd(a, b);
    if (__builtin_expect(ppu_fp_s_tie(r) & !ppu_fp_both_single(a, b), 0) && ppu_fp_farith_exact)
        r = ppu_fp_arith_rto(0, a, b, r);
    return ppu_fp_single(r);
}
static inline double ppu_fsubs(double a, double b)
{
    double r = ppu_fsub(a, b);
    if (__builtin_expect(ppu_fp_s_tie(r) & !ppu_fp_both_single(a, b), 0) && ppu_fp_farith_exact)
        r = ppu_fp_arith_rto(0, a, -b, r);
    return ppu_fp_single(r);
}
static inline double ppu_fmuls(double a, double b)
{
    double r = ppu_fmul(a, b);
    if (__builtin_expect(ppu_fp_s_tie(r), 0) && ppu_fp_farith_exact && !ppu_fp_both_single(a, b))
        r = ppu_fp_arith_rto(1, a, b, r);
    return ppu_fp_single(r);
}
static inline double ppu_fdivs(double a, double b)
{
    double r = ppu_fdiv(a, b);
    if (__builtin_expect(ppu_fp_s_tie(r), 0) && ppu_fp_farith_exact && !ppu_fp_both_single(a, b))
        r = ppu_fp_arith_rto(2, a, b, r);
    return ppu_fp_single(r);
}
/* fmadds. ppu_fp_fmadds_interp (PS3_PPU_FMADDS_INTERP, default 0): 1 = a*c is
 * rounded to double before the add, as RPCS3's PPU interpreter does for fmadds
 * only (its fmsubs / fnmadds / fnmsubs stay fused); 0 = fused, rounded once to
 * single as on the Cell (ppu_fmas). The lifted code is built with
 * -ffp-contract=off, so the two interpreter statements stay unfused. */
static inline double ppu_fmadds(double a, double c, double b)
{
    if (ppu_fp_fmadds_interp) {
        if (a != a) return ppu_fp_single(ppu_fp_quiet(a));
        if (b != b) return ppu_fp_single(ppu_fp_quiet(b));
        if (c != c) return ppu_fp_single(ppu_fp_quiet(c));
        double p = a * c;
        double r = p + b;
        if (r != r) return ppu_fp_default_qnan();
        return ppu_fp_single(r);
    }
    return ppu_fmas(a, c, b, 0, 0);
}
/* fres / frsqrte estimates (Book I 4.6.5.1: "an estimate", 1/256 and 1/32 of the
 * true value). Cell returns fixed table values, which RPCS3's interpreter and
 * LLVM recompiler both reproduce bit for bit (rpcs3/Emu/Cell/Common.h:
 * ppu_fres_mantissas, ppu_frqrte_lut; PPUInterpreter.cpp FRES / FRSQRTE); the
 * same computation follows. Game code refines them with Newton-Raphson steps,
 * whose result depends on the estimate. ppu_fp_hw_estimate = 0
 * (PS3_PPU_HW_ESTIMATE=0): the exact 1/x and 1/sqrt(x) of earlier builds. */
static const uint32_t ppu_fres_mant[128] = {
    0x7f0000, 0x7d0800, 0x7b1800, 0x793000, 0x775000, 0x757000, 0x73a000, 0x71e000,
    0x700000, 0x6e4000, 0x6ca000, 0x6ae000, 0x694000, 0x678000, 0x660000, 0x646000,
    0x62c000, 0x614000, 0x5fc000, 0x5e4000, 0x5cc000, 0x5b4000, 0x59c000, 0x584000,
    0x570000, 0x558000, 0x540000, 0x52c000, 0x518000, 0x500000, 0x4ec000, 0x4d8000,
    0x4c0000, 0x4b0000, 0x498000, 0x488000, 0x474000, 0x460000, 0x44c000, 0x438000,
    0x428000, 0x418000, 0x400000, 0x3f0000, 0x3e0000, 0x3d0000, 0x3bc000, 0x3ac000,
    0x398000, 0x388000, 0x378000, 0x368000, 0x358000, 0x348000, 0x338000, 0x328000,
    0x318000, 0x308000, 0x2f8000, 0x2ec000, 0x2e0000, 0x2d0000, 0x2c0000, 0x2b0000,
    0x2a0000, 0x298000, 0x288000, 0x278000, 0x26c000, 0x260000, 0x250000, 0x244000,
    0x238000, 0x228000, 0x220000, 0x210000, 0x200000, 0x1f8000, 0x1e8000, 0x1e0000,
    0x1d0000, 0x1c8000, 0x1b8000, 0x1b0000, 0x1a0000, 0x198000, 0x190000, 0x180000,
    0x178000, 0x168000, 0x160000, 0x158000, 0x148000, 0x140000, 0x138000, 0x128000,
    0x120000, 0x118000, 0x108000, 0x100000, 0x0f8000, 0x0f0000, 0x0e0000, 0x0d8000,
    0x0d0000, 0x0c8000, 0x0b8000, 0x0b0000, 0x0a8000, 0x0a0000, 0x098000, 0x090000,
    0x080000, 0x078000, 0x070000, 0x068000, 0x060000, 0x058000, 0x050000, 0x048000,
    0x040000, 0x038000, 0x030000, 0x028000, 0x020000, 0x018000, 0x010000, 0x000000,
};
static const uint32_t ppu_frsqrte_mant[16] = {
    0x0f1000, 0x0d8000, 0x0c0000, 0x0a8000, 0x098000, 0x088000, 0x080000, 0x070000,
    0x060000, 0x04c000, 0x03c000, 0x030000, 0x020000, 0x018000, 0x010000, 0x008000,
};
static inline double ppu_fres_hw(double a)
{
    uint64_t b; memcpy(&b, &a, 8);
    const uint64_t e = (b >> 52) & 0x7ff, i = (b >> 45) & 0x7f;
    const uint64_t r = e >= (0x3ff + 0x80) ? 0 : (0x7ffull - 2 - e) << 52 | (uint64_t)ppu_fres_mant[i] << (32 - 3);
    const uint64_t o = (a == a) ? (b & 0x8000000000000000ull) | r : (0x0008000000000000ull | b);
    double d; memcpy(&d, &o, 8);
    return (double)(float)d;
}
static inline double ppu_frsqrte_hw(double a)
{
    uint64_t b; memcpy(&b, &a, 8);
    const uint64_t i = b >> 49, sign = i >> 14, expv = (i >> 3) & 0x7ff;
    uint32_t hi;
    if (expv == 0) hi = 0x7ff00000u | (uint32_t)(sign << 31);      /* +-0 / denormal: +-inf */
    else if (expv == 0x7ff) hi = (i == (0x7ffull << 3)) ? 0u : 0x7ff80000u;
    else if (sign) hi = 0x7ff80000u;
    else hi = ppu_frsqrte_mant[8 ^ (i & 0xf)] | (uint32_t)(0x3fe00000ull - (((expv + 0x1c01) >> 1) << 20));
    const uint64_t o = (uint64_t)hi << 32;
    double d; memcpy(&d, &o, 8);
    return d;
}
static inline double ppu_fres(double a)
{
    return __builtin_expect(ppu_fp_hw_estimate, 1) ? ppu_fres_hw(a) : (double)(float)(1.0 / a);
}
static inline double ppu_frsqrte(double a)
{
    return __builtin_expect(ppu_fp_hw_estimate, 1) ? ppu_frsqrte_hw(a) : 1.0 / sqrt(a);
}
/* frsp of a NaN (Book I 4.6.6): FRB[0:34] quieted, then 29 zero bits -- the
 * payload truncated to the single fraction. Explicit, not host conversion. */
static inline double ppu_frsp(double b)
{
    if (b != b) {
        double q = ppu_fp_quiet(b);
        uint64_t u; memcpy(&u, &q, 8);
        u &= ~((1ull << 29) - 1);
        memcpy(&q, &u, 8);
        return q;
    }
    return (double)(float)b;
}
