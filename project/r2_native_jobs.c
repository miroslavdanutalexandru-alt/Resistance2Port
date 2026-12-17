/* R2 native SPURS job kernels: switches, engage log, runtime self-check with
 * automatic fallback. Kernels: r2_native_jobs_kern.c; switches documented in
 * r2_native_jobs.h. Same verify scheme as r2_native_audio.c (lifted on the
 * real state, native on a copy, compare), but sampled by default and a
 * mismatch turns the kernel off for good. */
#include "spu_context.h"
#include "r2_native_jobs.h"
#include "port_native_summary.h"   /* port_native_parse_bool: switch values, same rules in all ports */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <time.h>
#ifdef _WIN32
#include <intrin.h>
#else
#include <x86intrin.h>
#endif
#ifdef _WIN32
#include <malloc.h>
#define R2NJ_AALLOC(n) _aligned_malloc((n), 64)
#else
static void* R2NJ_AALLOC(size_t n) { void* p = 0; return posix_memalign(&p, 64, n) ? 0 : p; }
#endif

extern SPU_THREAD_LOCAL uint32_t g_spu_grp_entry;

#define R2NJ_DEFAULT_MASK 0x1FDF7Fu  /* kernels proven byte-exact (bits 0..6, 8..12, 14..20; bit 14 = c91a mark, bit 20 = c91a grid fill, CHECK_ALL in game 0 BAD; bit 6 = 029d memcpy, replay-gated on the real img-203 capture; 8..12 = 4154 FFT stages + compaction, 15..18 = the same FFT stages in 7db0, tools/native_jobs_test) */
#define R2NJ_4154_FFT_BITS ((1u << R2NJ_K_4154_FFT_COL) | (1u << R2NJ_K_4154_FFT_ROW) | (1u << R2NJ_K_4154_FFT_ROW0) | (1u << R2NJ_K_4154_FFT_COL0) | \
                            (1u << R2NJ_K_7DB0_FFT_COL) | (1u << R2NJ_K_7DB0_FFT_ROW) | (1u << R2NJ_K_7DB0_FFT_ROW0) | (1u << R2NJ_K_7DB0_FFT_COL0) | (1u << R2NJ_K_7DB0_CMUL))
#define R2NJ_FILL_BIT (1u << R2NJ_K_RAWB_MEMSET)   /* opt in (R2_NATIVE_JOBS_FILL=1) */
#define R2NJ_DELAY_BIT (1u << R2NJ_K_DELAY_48F0)   /* opt in (R2_NATIVE_JOBS_DELAY=1) */
#define R2NJ_C91A_BIT ((1u << R2NJ_K_C91A_MARK) | (1u << R2NJ_K_C91A_6220))   /* on by default (R2_NATIVE_JOBS_C91A=0 turns it off) */
#define R2NJ_FIRST_CHECKS 8u

static volatile int g_r2nj_en = -1;          /* -1 = not read yet */
static uint32_t g_r2nj_mask = R2NJ_DEFAULT_MASK;
static uint32_t g_r2nj_check = 4096;          /* every Nth call (after the first few) */
static int      g_r2nj_stats = 0;
static int      g_r2nj_why = 0;               /* R2_NATIVE_JOBS_WHY: FFT decline reasons on the stats line */
static volatile uint32_t g_r2nj_dead;         /* bit k: kernel k disabled after a mismatch */

static SPU_THREAD_LOCAL int t_r2nj_guard;    /* lifted reference running: gate off */
static SPU_THREAD_LOCAL int t_r2nj_skip = -1; /* PROF lifted run: its own hook passes once */

static volatile uint32_t s_calls[R2NJ_K_COUNT], s_native[R2NJ_K_COUNT], s_declined[R2NJ_K_COUNT],
                         s_vok[R2NJ_K_COUNT], s_vbad[R2NJ_K_COUNT], s_logged[R2NJ_K_COUNT],
                         s_races[R2NJ_K_COUNT];
static volatile uint32_t s_why[R2NJ_K_COUNT][4];   /* r2nj_fft_decline_reason buckets */
static volatile uint32_t s_total;
static int      g_r2nj_check_all = 0;         /* R2_NATIVE_JOBS_CHECK_ALL: check every call, never disable, log diffs */
static const char* g_r2nj_dump_dir = 0;       /* R2_NATIVE_JOBS_DUMP=<dir>: input of the first mismatch per kernel */
static volatile uint32_t s_fp_warned;
#define R2NJ_DIFF_LOGS 8u                     /* CHECK_ALL: detailed lines per kernel (mismatches, races) */

/* ---- profiler (R2_NATIVE_JOBS_PROF) -------------------------------------- */
static int g_r2nj_prof = 0;
/* [0] lifted, [1] native: timed calls, cycles, cycles while the main thread waited */
static volatile uint64_t p_n[2][R2NJ_K_COUNT], p_cyc[2][R2NJ_K_COUNT], p_crit[2][R2NJ_K_COUNT];
/* self-check pairs: the same input timed both ways */
static volatile uint64_t p_pair_n[R2NJ_K_COUNT], p_pair_l[R2NJ_K_COUNT], p_pair_nat[R2NJ_K_COUNT];
static volatile uint64_t g_main_wait_tsc;      /* last usleep poll of the 0x006B8D3C job wait */
static uint64_t g_tsc_per_ms = 0, g_crit_win = 0;
static uint64_t p_t0_tsc, p_t0_ns, p_next_tsc;
static volatile long p_lock;

static int (*s_prev_watch)(void*, uint32_t*, uint32_t*);
extern int (*volatile g_ps3_usleep_watch)(void* ctx, uint32_t* lo, uint32_t* hi);
extern int r2_jobwait_is_main(void* ppu_ctx);   /* stubs.cpp: lr 0x006B8D3C, usleep(128) */

static uint64_t r2nj_ns(void)
{
    struct timespec ts;
    timespec_get(&ts, TIME_UTC);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}
static int r2nj_wait_watch(void* ctx, uint32_t* lo, uint32_t* hi)
{
    if (r2_jobwait_is_main(ctx)) g_main_wait_tsc = __rdtsc();
    return s_prev_watch ? s_prev_watch(ctx, lo, hi) : 0;
}
static void r2nj_prof_add(int k, int nat, uint64_t t0, uint64_t t1)
{
    const uint64_t c = t1 - t0;
    __atomic_fetch_add(&p_n[nat][k], 1, __ATOMIC_RELAXED);
    __atomic_fetch_add(&p_cyc[nat][k], c, __ATOMIC_RELAXED);
    const uint64_t w = g_main_wait_tsc;
    if (w && t1 - w < g_crit_win) __atomic_fetch_add(&p_crit[nat][k], c, __ATOMIC_RELAXED);
}
static void r2nj_prof_report(void)
{
    const uint64_t now = __rdtsc();
    if (now < p_next_tsc || __atomic_exchange_n(&p_lock, 1, __ATOMIC_ACQUIRE)) return;
    if (now >= p_next_tsc) {
        const uint64_t ns = r2nj_ns() - p_t0_ns, dt = now - p_t0_tsc;
        if (ns > 100000000ull) g_tsc_per_ms = dt / (ns / 1000000ull);   /* recalibrate */
        const double ms_per_cyc = 1.0 / (double)g_tsc_per_ms, secs = (double)ns * 1e-9;
        for (int k = 0; k < R2NJ_K_COUNT; k++) {
            if (!p_n[0][k] && !p_n[1][k]) continue;
            char pr[96] = "";
            if (p_pair_n[k])
                snprintf(pr, sizeof pr, " | pairs %llu: %.1fx", (unsigned long long)p_pair_n[k],
                         p_pair_nat[k] ? (double)p_pair_l[k] / (double)p_pair_nat[k] : 0.0);
            fprintf(stderr, "[native-jobs] prof %-13s lifted %llu x %.1f us | native %llu x %.1f us%s | "
                            "%.2f ms/s total, %.2f ms/s while main waits\n",
                    r2nj_kernel_name(k),
                    (unsigned long long)p_n[0][k], p_n[0][k] ? 1000.0 * ms_per_cyc * (double)p_cyc[0][k] / (double)p_n[0][k] : 0.0,
                    (unsigned long long)p_n[1][k], p_n[1][k] ? 1000.0 * ms_per_cyc * (double)p_cyc[1][k] / (double)p_n[1][k] : 0.0,
                    pr, ms_per_cyc * (double)(p_cyc[0][k] + p_cyc[1][k]) / secs,
                    ms_per_cyc * (double)(p_crit[0][k] + p_crit[1][k]) / secs);
        }
        p_next_tsc = now + 3000ull * g_tsc_per_ms;
    }
    __atomic_store_n(&p_lock, 0, __ATOMIC_RELEASE);
}
static void r2nj_prof_init(void)
{
    p_t0_ns = r2nj_ns(); p_t0_tsc = __rdtsc();
    {   /* rough tsc rate until the first report recalibrates over seconds */
        uint64_t n1;
        do n1 = r2nj_ns(); while (n1 - p_t0_ns < 2000000ull);
        g_tsc_per_ms = (__rdtsc() - p_t0_tsc) / ((n1 - p_t0_ns) / 1000000ull);
        if (!g_tsc_per_ms) g_tsc_per_ms = 3000000;
    }
    g_crit_win = g_tsc_per_ms;                     /* 1 ms */
    p_next_tsc = p_t0_tsc + 3000ull * g_tsc_per_ms;
    {   /* install once; never chain to ourselves (that would recurse forever) */
        int (*prev)(void*, uint32_t*, uint32_t*) = g_ps3_usleep_watch;
        if (prev != r2nj_wait_watch) {
            s_prev_watch = prev;
            g_ps3_usleep_watch = r2nj_wait_watch;
        }
    }
    fprintf(stderr, "[native-jobs] prof ON (tsc %.0f MHz; main-wait window 1 ms; usleep watch %s)\n",
            (double)g_tsc_per_ms / 1000.0, s_prev_watch ? "chained" : "installed");
}

static uint32_t envu(const char* n, uint32_t def)
{
    const char* e = getenv(n);
    return (e && *e) ? (uint32_t)strtoul(e, 0, 0) : def;
}
/* boolean switch: 1/on/true/yes, 0/off/false/no (port_native_parse_bool); def when unset/unrecognised */
static int envb(const char* n, int def) { return port_native_parse_bool(getenv(n), def); }

static void r2nj_init(void)
{
    const int on = envb("R2_NATIVE_JOBS", 1);
    g_r2nj_mask = envu("R2_NATIVE_JOBS_MASK", R2NJ_DEFAULT_MASK);
    g_r2nj_check = envu("R2_NATIVE_JOBS_CHECK", 4096);
    if (envb("R2_NATIVE_JOBS_VERIFY", 0)) g_r2nj_check = 1;
    g_r2nj_check_all = envb("R2_NATIVE_JOBS_CHECK_ALL", 0);
    if (g_r2nj_check_all) g_r2nj_check = 1;
    { const char* d = getenv("R2_NATIVE_JOBS_DUMP"); if (d && *d) g_r2nj_dump_dir = d; }
    g_r2nj_stats = envb("R2_NATIVE_JOBS_STATS", 0);
    g_r2nj_why = g_r2nj_stats && envb("R2_NATIVE_JOBS_WHY", 0);
    {   /* the zlib kernel's original switch: 0 = off, other = on even if the mask omits it */
        const int z = envb("PORT_NATIVE_EDGE_ZLIB", -1);
        if (z == 1) g_r2nj_mask |= (1u << R2NJ_K_EDGE_ZLIB);
        else if (z == 0) g_r2nj_mask &= ~(1u << R2NJ_K_EDGE_ZLIB);
    }
    {   /* R2_NATIVE_JOBS_WATER: 0 = the 7db0 / 4154 water kernels off, 1 = on even if the mask omits them */
        const uint32_t wb = (1u << R2NJ_K_7DB0_GRAD) | (1u << R2NJ_K_7DB0_UPBLEND) | (1u << R2NJ_K_4154_PHASOR) |
                            R2NJ_4154_FFT_BITS | (1u << R2NJ_K_4154_COMPACT);
        const int w = envb("R2_NATIVE_JOBS_WATER", -1);
        if (w == 1) g_r2nj_mask |= wb;
        else if (w == 0) g_r2nj_mask &= ~wb;
    }
    if (envb("R2_NATIVE_JOBS_FILL", 0)) g_r2nj_mask |= R2NJ_FILL_BIT;
    if (envb("R2_NATIVE_JOBS_DELAY", 0)) g_r2nj_mask |= R2NJ_DELAY_BIT;
    {   /* R2_NATIVE_JOBS_C91A: 1 = the c91a 0x93B0 grid-marking kernel on, 0 = off (overrides the mask bit) */
        const int c = envb("R2_NATIVE_JOBS_C91A", -1);
        if (c == 1) g_r2nj_mask |= R2NJ_C91A_BIT;
        else if (c == 0) g_r2nj_mask &= ~R2NJ_C91A_BIT;
    }
    g_r2nj_prof = envb("R2_NATIVE_JOBS_PROF", 0);
#if !defined(__AVX2__)
    /* AVX2-only kernels (baseline build) */
    g_r2nj_mask &= ~((1u << R2NJ_K_DD413_XFORM4) | (1u << R2NJ_K_7DB0_GRAD) | (1u << R2NJ_K_7DB0_UPBLEND) |
                     (1u << R2NJ_K_4154_PHASOR) | (1u << R2NJ_K_DD413_CULL) | R2NJ_4154_FFT_BITS |
                     (1u << R2NJ_K_4154_COMPACT) | R2NJ_C91A_BIT);
#elif !defined(__FMA__)
    g_r2nj_mask &= ~R2NJ_4154_FFT_BITS;   /* the FFT stages need the FMA build */
#endif
    g_r2nj_mask &= (1u << R2NJ_K_COUNT) - 1u;   /* unknown bits never enable anything */
    if (on && g_r2nj_prof) r2nj_prof_init();
    if (on && g_r2nj_check_all)
        fprintf(stderr, "[native-jobs] CHECK_ALL: every call self-checked (lifted result kept), kernels never "
                        "disabled, first %u mismatches/races per kernel logged with offsets%s%s\n",
                R2NJ_DIFF_LOGS, g_r2nj_dump_dir ? "; inputs dumped to " : "", g_r2nj_dump_dir ? g_r2nj_dump_dir : "");
    __atomic_store_n(&g_r2nj_en, (on && (g_r2nj_mask || g_r2nj_prof)) ? 1 : 0, __ATOMIC_RELEASE);
}

/* One-shot init: g_r2nj_en -1 (unread) -> 2 (initialising) -> 0/1. Only the CAS
 * winner reads the switches; concurrent callers see 2 and run lifted. */
static int r2nj_ensure_init(void)
{
    int en = __atomic_load_n(&g_r2nj_en, __ATOMIC_ACQUIRE);
    if (en < 0) {
        int exp = -1;
        if (__atomic_compare_exchange_n(&g_r2nj_en, &exp, 2, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
            r2nj_init();
        en = __atomic_load_n(&g_r2nj_en, __ATOMIC_ACQUIRE);
    }
    return en;
}

/* Effective kernel mask (bits of kernels that can run native); for the [native] line. */
uint32_t r2nj_effective_mask(void)
{
    int en;
    while ((en = r2nj_ensure_init()) == 2) { /* another thread is initialising */ }
    return en == 1 ? (g_r2nj_mask & ~g_r2nj_dead) : 0u;
}
int r2nj_kernel_active(int k)
{
    return (unsigned)k < R2NJ_K_COUNT && ((r2nj_effective_mask() >> k) & 1u);
}

/* r2nj_kernel_run (r2_native_jobs_kern.c, also linked by the offline harnesses)
 * plus the kernels of r2_native_fill.c */
static int r2nj_run(int k, uint8_t* ls, u128* gpr)
{
    if (k == R2NJ_K_RAWB_MEMSET) return r2nj_rawb_memset(ls, gpr);
    if (k == R2NJ_K_DELAY_48F0) return r2nj_delay_48f0(ls, gpr);
    return r2nj_kernel_run(k, ls, gpr);
}

/* once: a hooked call found its thread outside the SPU float mode. That thread
 * runs lifted SPU code in the wrong mode: with SPU_XF_RZ_TRUST the lifted ops
 * skip their FLT_MAX output clamp too, so its translated code is affected as
 * well, not only the native kernels. Names the thread so it can be fixed at
 * its entry (spu_thread_fp_init_ext). */
#ifdef _WIN32
__declspec(dllimport) unsigned long __stdcall GetCurrentThreadId(void);
__declspec(dllimport) void* __stdcall GetCurrentThread(void);
__declspec(dllimport) long __stdcall GetThreadDescription(void*, wchar_t**);
__declspec(dllimport) void* __stdcall LocalFree(void*);
#endif
static void r2nj_fp_note(const spu_context* ctx, int k, uint32_t csr)
{
    if (s_fp_warned || __atomic_exchange_n(&s_fp_warned, 1, __ATOMIC_RELAXED)) return;
    unsigned long tid = 0;
    wchar_t* nm = 0;
#ifdef _WIN32
    tid = GetCurrentThreadId();
    if (GetThreadDescription(GetCurrentThread(), &nm) < 0) nm = 0;
#endif
    fprintf(stderr, "[native-jobs] host thread %lu (\"%ls\") runs lifted SPU code (image %d, %s) with MXCSR 0x%04X, "
                    "not the SPU float mode (round toward zero%s): its translated SPU code is affected too "
                    "(overflow -> Inf/NaN). Hooked calls now switch to the SPU mode for the call (native, lifted "
                    "reference and self-check); the thread's entry should call spu_thread_fp_init_ext\n",
            tid, nm ? nm : L"", (int)ctx->image_id, r2nj_kernel_name(k), csr, getenv("SPU_NO_FTZ") ? "" : ", FTZ|DAZ");
#ifdef _WIN32
    if (nm) LocalFree(nm);
#endif
}
/* enter / leave the SPU float mode for one hooked call; returns the MXCSR to restore, 0 = unchanged */
static inline uint32_t r2nj_fp_enter(const spu_context* ctx, int k)
{
    const uint32_t c = _mm_getcsr(), want = r2nj_fp_want();
    if (__builtin_expect((c & 0xE040u) == want, 1)) return 0;
    if (!g_r2nj_fp_fixups++) g_r2nj_fp_seen = c;
    r2nj_fp_note(ctx, k, c);
    _mm_setcsr((c & ~0xE040u) | want);
    return c | 0x10000u;
}
static inline void r2nj_fp_leave(uint32_t saved) { if (saved) _mm_setcsr(saved & 0xFFFFu); }

static void r2nj_stats_tick(void)
{
    if (!g_r2nj_stats) return;
    const uint32_t t = ++s_total;
    if (t % 20000u) return;
    if (g_r2nj_fp_fixups) fprintf(stderr, "[native-jobs] MXCSR fixups=%u (first 0x%04X)\n", g_r2nj_fp_fixups, g_r2nj_fp_seen);
    for (int k = 0; k < R2NJ_K_COUNT; k++)
        if (s_calls[k]) {
            char why[80] = "";
            if (g_r2nj_why && (s_why[k][1] | s_why[k][2] | s_why[k][3]))
                snprintf(why, sizeof why, " why: nofma=%u args=%u table=%u", s_why[k][1], s_why[k][2], s_why[k][3]);
            fprintf(stderr, "[native-jobs] %-14s calls=%u native=%u declined=%u check ok=%u BAD=%u races=%u%s%s\n",
                    r2nj_kernel_name(k), s_calls[k], s_native[k], s_declined[k], s_vok[k], s_vbad[k], s_races[k],
                    why, (g_r2nj_dead >> k) & 1u ? " (disabled)" : "");
        }
}
/* a declined call: count it (and its reason, R2_NATIVE_JOBS_WHY) */
static void r2nj_declined(int k, const u128* gpr_in)
{
    s_declined[k]++;
    if (g_r2nj_why) s_why[k][r2nj_fft_decline_reason(k, gpr_in) & 3]++;
}

/* ---- self-check ---------------------------------------------------------- */
typedef struct { uint8_t* pre_ls; uint8_t* nat_ls; uint8_t* rep_ls; u128* pre_gpr; u128* nat_gpr; u128* l1_gpr; u128* rep_gpr; } r2nj_buf;
static SPU_THREAD_LOCAL r2nj_buf t_buf;

static int r2nj_buf_ok(void)
{
    if (t_buf.pre_ls) return 1;
    t_buf.pre_ls  = (uint8_t*)R2NJ_AALLOC(R2NJ_LS_SIZE);
    t_buf.nat_ls  = (uint8_t*)R2NJ_AALLOC(R2NJ_LS_SIZE);
    t_buf.rep_ls  = (uint8_t*)R2NJ_AALLOC(R2NJ_LS_SIZE);
    t_buf.pre_gpr = (u128*)R2NJ_AALLOC(128 * sizeof(u128));
    t_buf.nat_gpr = (u128*)R2NJ_AALLOC(128 * sizeof(u128));
    t_buf.l1_gpr  = (u128*)R2NJ_AALLOC(128 * sizeof(u128));
    t_buf.rep_gpr = (u128*)R2NJ_AALLOC(128 * sizeof(u128));
    if (!t_buf.pre_ls || !t_buf.nat_ls || !t_buf.rep_ls || !t_buf.pre_gpr || !t_buf.nat_gpr || !t_buf.l1_gpr ||
        !t_buf.rep_gpr) { t_buf.pre_ls = 0; return 0; }
    return 1;
}

static int r2nj_first_ls_diff(const uint8_t* a, const uint8_t* b)
{
    for (uint32_t q = 0; q < R2NJ_LS_SIZE; q += 4096)
        if (memcmp(a + q, b + q, 4096))
            for (uint32_t i = q; i < q + 4096; i++) if (a[i] != b[i]) return (int)i;
    return -1;
}
/* registers a kernel must reproduce: r0/r1, r80..r127 (non-volatile), outregs */
static int r2nj_reg_diff(int k, const u128* a, const u128* b)
{
    const uint64_t outm = r2nj_kernel_outregs(k);
    for (int r = 0; r < 128; r++) {
        const int must = r < 2 || r >= 80 || (r < 64 && ((outm >> r) & 1));
        if (must && memcmp(&a[r], &b[r], sizeof(u128))) return r;
    }
    return -1;
}

static uint32_t r2nj_be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static float r2nj_f(uint32_t w) { float f; memcpy(&f, &w, 4); return f; }

/* CHECK_ALL / first mismatch: which LS words and registers differ, as offsets
 * from the input base ($r3, or the compaction base), with the native, lifted
 * (reference) and input words as hex and float. nat_gpr == 0: LS only. */
static void r2nj_log_diff(int k, uint32_t call, const char* what, uint32_t base, const uint8_t* nat, const uint8_t* lif,
                          const uint8_t* in, uint32_t lo, uint32_t hi, const u128* nat_gpr, const u128* lif_gpr,
                          const u128* in_gpr)
{
    uint32_t nw = 0, nonfin = 0;
    for (uint32_t a = lo & ~3u; a < hi; a += 4)
        if (memcmp(nat + a, lif + a, 4)) {
            nw++;
            if (((r2nj_be32(nat + a) >> 23) & 0xFF) == 0xFF) nonfin++;
        }
    char regs[96] = "";
    int nr = 0;
    if (nat_gpr) {
        const uint64_t outm = r2nj_kernel_outregs(k);
        for (int r = 0, o = 0; r < 128 && o < (int)sizeof regs - 8; r++) {
            const int must = r < 2 || r >= 80 || (r < 64 && ((outm >> r) & 1));
            if (must && memcmp(&nat_gpr[r], &lif_gpr[r], sizeof(u128)))
                o += snprintf(regs + o, sizeof regs - o, " r%d", r), nr++;
        }
    }
    fprintf(stderr, "[native-jobs] %s %s call %u: MXCSR 0x%04X, input r3=%08X r4=%08X r5=%08X r6=%08X; "
                    "%u LS words differ (%u native non-finite), %d regs differ%s\n",
            r2nj_kernel_name(k), what, call, _mm_getcsr(), in_gpr ? in_gpr[3]._u32[0] : base,
            in_gpr ? in_gpr[4]._u32[0] : 0, in_gpr ? in_gpr[5]._u32[0] : 0, in_gpr ? in_gpr[6]._u32[0] : 0,
            nw, nonfin, nr, regs);
    uint32_t shown = 0;
    for (uint32_t a = lo & ~3u; a < hi && shown < 8; a += 4)
        if (memcmp(nat + a, lif + a, 4)) {
            const uint32_t n = r2nj_be32(nat + a), l = r2nj_be32(lif + a), i = r2nj_be32(in + a);
            fprintf(stderr, "[native-jobs]   LS 0x%05X (base%+d, quad %d word %u): native %08X (%g) lifted %08X (%g) "
                            "input %08X (%g)\n", a, (int)(a - base), (int)((int)(a & ~15u) - (int)(base & ~15u)) / 16,
                    (a >> 2) & 3, n, r2nj_f(n), l, r2nj_f(l), i, r2nj_f(i));
            shown++;
        }
    for (int r = 0, s = 0; nat_gpr && r < 128 && s < 4; r++) {
        const uint64_t outm = r2nj_kernel_outregs(k);
        const int must = r < 2 || r >= 80 || (r < 64 && ((outm >> r) & 1));
        if (must && memcmp(&nat_gpr[r], &lif_gpr[r], sizeof(u128))) {
            fprintf(stderr, "[native-jobs]   r%d: native %08X %08X %08X %08X lifted %08X %08X %08X %08X\n", r,
                    nat_gpr[r]._u32[0], nat_gpr[r]._u32[1], nat_gpr[r]._u32[2], nat_gpr[r]._u32[3],
                    lif_gpr[r]._u32[0], lif_gpr[r]._u32[1], lif_gpr[r]._u32[2], lif_gpr[r]._u32[3]);
            s++;
        }
    }
}

/* R2_NATIVE_JOBS_DUMP=<dir>: the input of a kernel's first confirmed mismatch,
 * for tools/native_jobs_test (njtest --replay <file>). Layout: "R2NJDMP1",
 * u32 kernel, call, MXCSR, 0; 128 registers (host u128); the 256 KB LS. */
static void r2nj_dump(int k, uint32_t call, const u128* gpr, const uint8_t* ls)
{
    static volatile uint32_t dumped;
    if (!g_r2nj_dump_dir || (__atomic_fetch_or(&dumped, 1u << k, __ATOMIC_RELAXED) >> k) & 1u) return;
    char path[512];
    snprintf(path, sizeof path, "%s/r2nj_%s_%u.bin", g_r2nj_dump_dir, r2nj_kernel_name(k), call);
    FILE* f = fopen(path, "wb");
    if (!f) return;
    const uint32_t hdr[4] = { (uint32_t)k, call, _mm_getcsr(), 0 };
    fwrite("R2NJDMP1", 1, 8, f);
    fwrite(hdr, 4, 4, f);
    fwrite(gpr, sizeof(u128), 128, f);
    fwrite(ls, 1, R2NJ_LS_SIZE, f);
    fclose(f);
    fprintf(stderr, "[native-jobs]   input dumped -> %s\n", path);
}

/* the lifted routine as its brsl call site runs it (host frame + drain to
 * the link register), with the gate off */
static void r2nj_run_lifted(spu_context* ctx, void (*lifted)(spu_context*))
{
    const uint32_t ret = ctx->gpr[0]._u32[0];
    const int32_t si = (int32_t)ctx->image_id;
    t_r2nj_guard = 1;
    ctx->host_depth++;
    lifted(ctx);
    spu_drain_call(ctx, ret);
    ctx->host_depth--;
    spu_img_restore(ctx, si);
    t_r2nj_guard = 0;
}

/* A sampled call whose native result differs from the lifted one: run both
 * once more on copies of the same input (pre). 1 = confirmed (each side
 * repeats its own result, so they still differ: a kernel bug), 0 = a side did
 * not repeat (its input changed under it, e.g. a concurrent LS writer: race).
 * The lifted repeat runs on a clone of the context whose ls is rep_ls: the
 * live ctx (its ls pointer, registers, channels) is never touched, so peer
 * LS writers (spu_ls_window_transfer, sys_spu_thread_write_ls) keep landing
 * in the real LS. */
static SPU_THREAD_LOCAL spu_context* t_r2nj_clone;
_Static_assert(offsetof(spu_context, ls_store) < offsetof(spu_context, ls), "clone copy skips ls_store");
static int r2nj_confirm(spu_context* ctx, int k, void (*lifted)(spu_context*), int nrc1)
{
    if (!t_r2nj_clone && !(t_r2nj_clone = (spu_context*)R2NJ_AALLOC(sizeof(spu_context)))) return 1;
    spu_context* const cl = t_r2nj_clone;
    memcpy(cl, ctx, offsetof(spu_context, ls_store));
    memcpy((uint8_t*)cl + offsetof(spu_context, ls), (const uint8_t*)ctx + offsetof(spu_context, ls),
           sizeof(spu_context) - offsetof(spu_context, ls));
    memcpy(t_buf.rep_ls, t_buf.pre_ls, R2NJ_LS_SIZE);
    memcpy(cl->gpr, t_buf.pre_gpr, 128 * sizeof(u128));
    cl->ls = t_buf.rep_ls;
    r2nj_run_lifted(cl, lifted);
    memcpy(t_buf.rep_gpr, cl->gpr, 128 * sizeof(u128));
    const int lif_same = r2nj_first_ls_diff(t_buf.rep_ls, ctx->ls) < 0 && r2nj_reg_diff(k, t_buf.rep_gpr, ctx->gpr) < 0;
    /* native repeat on rep_ls (the lifted repeat is compared already); pre_ls and
     * pre_gpr keep the input snapshot for the mismatch log / dump */
    memcpy(t_buf.rep_ls, t_buf.pre_ls, R2NJ_LS_SIZE);
    memcpy(t_buf.l1_gpr, t_buf.pre_gpr, 128 * sizeof(u128));
    const int nrc2 = r2nj_run(k, t_buf.rep_ls, t_buf.l1_gpr);
    const int nat_same = nrc2 == nrc1 && r2nj_first_ls_diff(t_buf.rep_ls, t_buf.nat_ls) < 0 &&
                         r2nj_reg_diff(k, t_buf.l1_gpr, t_buf.nat_gpr) < 0;
    return lif_same && nat_same;
}

/* returns 0 = could not check (caller runs native normally), 1 = checked:
 * the lifted routine already ran on the real state */
static int r2nj_check(spu_context* ctx, int k, void (*lifted)(spu_context*))
{
    if (!r2nj_buf_ok()) return 0;
    memcpy(t_buf.pre_ls, ctx->ls, R2NJ_LS_SIZE);
    memcpy(t_buf.pre_gpr, ctx->gpr, 128 * sizeof(u128));
    memcpy(t_buf.nat_ls, t_buf.pre_ls, R2NJ_LS_SIZE);
    memcpy(t_buf.nat_gpr, t_buf.pre_gpr, 128 * sizeof(u128));
    const uint64_t t0 = __rdtsc();
    const int nrc = r2nj_run(k, t_buf.nat_ls, t_buf.nat_gpr);
    const uint64_t t1 = __rdtsc();
    r2nj_run_lifted(ctx, lifted);
    const uint64_t t2 = __rdtsc();
    if (g_r2nj_prof) {
        r2nj_prof_add(k, 0, t1, t2);
        if (nrc) {
            __atomic_fetch_add(&p_pair_n[k], 1, __ATOMIC_RELAXED);
            __atomic_fetch_add(&p_pair_nat[k], t1 - t0, __ATOMIC_RELAXED);
            __atomic_fetch_add(&p_pair_l[k], t2 - t1, __ATOMIC_RELAXED);
        }
    }

    int bad = 0, lsd = -1, rd = -1;
    if (!nrc) {
        r2nj_declined(k, t_buf.pre_gpr);
        lsd = r2nj_first_ls_diff(t_buf.nat_ls, t_buf.pre_ls);
        if (lsd >= 0 || memcmp(t_buf.nat_gpr, t_buf.pre_gpr, 128 * sizeof(u128))) bad = 2;
    } else {
        lsd = r2nj_first_ls_diff(t_buf.nat_ls, ctx->ls);
        if (lsd >= 0) bad = 1;
        else if ((rd = r2nj_reg_diff(k, t_buf.nat_gpr, ctx->gpr)) >= 0) bad = 1;
    }
    if (bad && !r2nj_confirm(ctx, k, lifted, nrc)) {
        const uint32_t nr = s_races[k]++;
        if (!nr)
            fprintf(stderr, "[native-jobs] %s self-check differed on call %u but did not repeat (input changed "
                            "during the check: race, not a kernel bug); kernel stays on\n",
                    r2nj_kernel_name(k), s_calls[k]);
        if (g_r2nj_check_all && nr < R2NJ_DIFF_LOGS)
            r2nj_log_diff(k, s_calls[k], "race", t_buf.pre_gpr[3]._u32[0], t_buf.nat_ls, ctx->ls, t_buf.pre_ls, 0,
                          R2NJ_LS_SIZE, t_buf.nat_gpr, ctx->gpr, t_buf.pre_gpr);
        return 1;
    }
    if (bad) {
        s_vbad[k]++;
        if (!g_r2nj_check_all) g_r2nj_dead |= 1u << k;
        const uint32_t nl = s_logged[k]++;
        if (!nl)
            fprintf(stderr, "[native-jobs] %s %s on call %u (first LS diff 0x%05X native=%02X lifted=%02X, reg r%d; "
                            "input r3=%08X r4=%08X r5=%08X; repeated): %s\n",
                    r2nj_kernel_name(k), bad == 2 ? "declined but wrote" : "MISMATCH", s_calls[k],
                    lsd < 0 ? 0 : lsd, lsd < 0 ? 0 : t_buf.nat_ls[lsd], lsd < 0 ? 0 : ctx->ls[lsd], rd,
                    t_buf.pre_gpr[3]._u32[0], t_buf.pre_gpr[4]._u32[0], t_buf.pre_gpr[5]._u32[0],
                    g_r2nj_check_all ? "CHECK_ALL keeps checking (lifted result kept)"
                                     : "kernel DISABLED, lifted code from now on");
        if (!nl || (g_r2nj_check_all && nl < R2NJ_DIFF_LOGS)) {
            r2nj_log_diff(k, s_calls[k], bad == 2 ? "declined-but-wrote" : "mismatch", t_buf.pre_gpr[3]._u32[0],
                          t_buf.nat_ls, bad == 2 ? t_buf.pre_ls : ctx->ls, t_buf.pre_ls, 0, R2NJ_LS_SIZE,
                          t_buf.nat_gpr, bad == 2 ? t_buf.pre_gpr : ctx->gpr, t_buf.pre_gpr);
            r2nj_dump(k, s_calls[k], t_buf.pre_gpr, t_buf.pre_ls);
        }
    } else if (nrc) {
        s_vok[k]++;
    }
    return 1;
}

/* PROF: run + time the lifted routine for a call no kernel takes. Its own
 * hook line re-enters the gate first; t_r2nj_skip lets exactly that call
 * through, so kernels nested inside it (dd413 0x42E0 -> 0x4030) still run. */
static int r2nj_prof_lifted(spu_context* ctx, int k, void (*lifted)(spu_context*))
{
    const uint32_t ret = ctx->gpr[0]._u32[0];
    const int32_t si = (int32_t)ctx->image_id;
    const uint64_t t0 = __rdtsc();
    t_r2nj_skip = k;
    ctx->host_depth++;
    lifted(ctx);
    spu_drain_call(ctx, ret);
    ctx->host_depth--;
    spu_img_restore(ctx, si);
    t_r2nj_skip = -1;
    r2nj_prof_add(k, 0, t0, __rdtsc());
    r2nj_prof_report();
    return 1;
}
/* ---- the hook entry ------------------------------------------------------ */
static int r2nj_gate_on(spu_context* ctx, int k, void (*lifted)(spu_context*));
int r2nj_gate(spu_context* ctx, int k, void (*lifted)(spu_context*))
{
    int en = g_r2nj_en;
    if (__builtin_expect(en != 1, 0) && r2nj_ensure_init() != 1) return 0;
    /* a group re-entry (loop back-edge via trampoline) is not a call */
    if (g_spu_grp_entry != 0 || t_r2nj_guard) return 0;
    if (t_r2nj_skip == k) { t_r2nj_skip = -1; return 0; }
    if ((unsigned)k >= R2NJ_K_COUNT) return 0;
    /* a pending SPU interrupt is taken by the lifted loop's first check */
    if (ctx->int_enable && (ctx->event_status & ctx->event_mask)) return 0;
    if (!((g_r2nj_mask >> k) & 1u) || ((g_r2nj_dead >> k) & 1u))
        return g_r2nj_prof ? r2nj_prof_lifted(ctx, k, lifted) : 0;
    /* native, the lifted reference and its confirm all in the SPU float mode */
    const uint32_t fps = r2nj_fp_enter(ctx, k);
    const int rc = r2nj_gate_on(ctx, k, lifted);
    r2nj_fp_leave(fps);
    return rc;
}
static int r2nj_gate_on(spu_context* ctx, int k, void (*lifted)(spu_context*))
{
    const uint32_t n = s_calls[k]++;
    r2nj_stats_tick();
    if (n == 0)
        fprintf(stderr, "[native-jobs] %s (LS 0x%X) native ON (self-check: first %u calls, then 1/%u)\n",
                r2nj_kernel_name(k), r2nj_kernel_entry(k), R2NJ_FIRST_CHECKS, g_r2nj_check);
    if (g_r2nj_check && (n < R2NJ_FIRST_CHECKS || n % g_r2nj_check == 0))
        if (r2nj_check(ctx, k, lifted)) { if (g_r2nj_prof) r2nj_prof_report(); return 1; }
    if (!g_r2nj_prof) {
        const int rc = r2nj_run(k, ctx->ls, ctx->gpr);
        if (rc) s_native[k]++; else r2nj_declined(k, ctx->gpr);
        return rc;
    }
    const uint64_t t0 = __rdtsc();
    const int rc = r2nj_run(k, ctx->ls, ctx->gpr);
    if (!rc) { r2nj_declined(k, ctx->gpr); return r2nj_prof_lifted(ctx, k, lifted); }
    s_native[k]++;
    r2nj_prof_add(k, 1, t0, __rdtsc());
    r2nj_prof_report();
    return 1;
}

/* ---- 4154 0x9CBC compaction (mid-function hook in the lifted 0x9A88) ------
 * Not a call, so the gate's lifted-reference check does not apply: the
 * sampled check runs the lifted loop's per-iteration effect (word at
 * base + 8i -> base + 4i, in order; see r2nj_4154_compact_ls) as a scalar
 * reference on a copy of the range and compares it with the native result.
 * A mismatch keeps the reference result and disables the kernel. Returns the
 * number of iterations done (the hook advances $r6 / $r7), 0 = lifted. */
static uint32_t r2nj_4154_compact_on(spu_context* ctx, uint32_t base, uint32_t end);
uint32_t r2nj_4154_compact(spu_context* ctx, uint32_t base, uint32_t end)
{
    const int k = R2NJ_K_4154_COMPACT;
    int en = g_r2nj_en;
    if (__builtin_expect(en != 1, 0) && r2nj_ensure_init() != 1) return 0;
    if (t_r2nj_guard) return 0;
    if (ctx->int_enable && (ctx->event_status & ctx->event_mask)) return 0;
    if (!((g_r2nj_mask >> k) & 1u) || ((g_r2nj_dead >> k) & 1u)) return 0;
    const uint32_t fps = r2nj_fp_enter(ctx, k);
    const uint32_t nk = r2nj_4154_compact_on(ctx, base, end);
    r2nj_fp_leave(fps);
    return nk;
}
static uint32_t r2nj_4154_compact_on(spu_context* ctx, uint32_t base, uint32_t end)
{
    const int k = R2NJ_K_4154_COMPACT;
    const uint32_t n = s_calls[k]++;
    r2nj_stats_tick();
    if (n == 0)
        fprintf(stderr, "[native-jobs] %s (LS 0x%X) native ON (self-check: first %u calls, then 1/%u)\n",
                r2nj_kernel_name(k), r2nj_kernel_entry(k), R2NJ_FIRST_CHECKS, g_r2nj_check);
    if (g_r2nj_check && (n < R2NJ_FIRST_CHECKS || n % g_r2nj_check == 0) && r2nj_buf_ok() &&
        end > base && end <= R2NJ_LS_SIZE) {
        const uint32_t len = end - base;
        memcpy(t_buf.rep_ls + base, ctx->ls + base, len);   /* input, for the mismatch log */
        memcpy(t_buf.pre_ls + base, ctx->ls + base, len);
        memcpy(t_buf.nat_ls + base, ctx->ls + base, len);
        const uint32_t nk = r2nj_4154_compact_ls(t_buf.nat_ls, base, end);
        if (!nk) { s_declined[k]++; return 0; }
        for (uint32_t i = 0; i < nk; i++) memcpy(t_buf.pre_ls + base + 4u * i, t_buf.pre_ls + base + 8u * i, 4);
        memcpy(ctx->ls + base, t_buf.pre_ls + base, len);
        if (memcmp(t_buf.pre_ls + base, t_buf.nat_ls + base, len)) {
            s_vbad[k]++;
            if (!g_r2nj_check_all) g_r2nj_dead |= 1u << k;
            const uint32_t nl = s_logged[k]++;
            if (!nl)
                fprintf(stderr, "[native-jobs] %s MISMATCH on call %u (base 0x%05X end 0x%05X): %s\n",
                        r2nj_kernel_name(k), n, base, end,
                        g_r2nj_check_all ? "CHECK_ALL keeps checking (reference result kept)"
                                         : "kernel DISABLED, lifted code from now on");
            if (!nl || (g_r2nj_check_all && nl < R2NJ_DIFF_LOGS))
                r2nj_log_diff(k, n, "mismatch", base, t_buf.nat_ls, t_buf.pre_ls, t_buf.rep_ls, base, end, 0, 0, 0);
        } else {
            s_vok[k]++;
        }
        return nk;
    }
    const uint32_t nk = r2nj_4154_compact_ls(ctx->ls, base, end);
    if (nk) s_native[k]++; else s_declined[k]++;
    return nk;
}
