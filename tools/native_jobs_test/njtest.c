/* Offline harness: lifted vs native R2 SPU job kernels, bit-exact.
 * Runs the lifted routine (jobmod_41541a94f5a5_e6848 / jobmod_7db0447de77b_eD748,
 * compiled with the game's SPU flags by build.bat) and the native kernel
 * (project/r2_native_jobs_kern.c) on the same fuzzed LS image + registers,
 * under the SPU threads' MXCSR (round toward zero, FTZ, DAZ), and compares the
 * whole LS and all 128 registers.
 *   njtest [cases-per-kernel] [--bench]
 * Exit code 0 = every case byte-identical (or declined with nothing written). */
#include "spu_context.h"
#include "r2_native_jobs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>
#include <immintrin.h>
#include <intrin.h>

/* ---- runtime stubs (only what the lifted leaf routines reference) ---- */
SPU_THREAD_LOCAL uint32_t g_spu_grp_entry;
SPU_THREAD_LOCAL void (*g_spu_trampoline_fn)(spu_context*);
int g_spu_hop_direct = 0, g_spu_hop_deep = 0, g_spu_ib_inline = 0, g_spu_inline_ch = 0;
void* volatile g_pm_flow_ctx;
volatile unsigned g_spu_stack_reset_n;
void spu_indirect_branch(spu_context* c) { (void)c; }
void spu_stop(spu_context* c) { (void)c; fprintf(stderr, "unexpected spu_stop\n"); exit(3); }
void spu_drain_call(spu_context* c, uint32_t r) { (void)c; (void)r; }
void spu_img_restore(spu_context* c, int32_t s) { (void)c; (void)s; }
u128 spu_rdch(spu_context* c, uint32_t ch) { (void)c; fprintf(stderr, "unexpected rdch %u\n", ch); exit(3); }
void spu_wrch(spu_context* c, uint32_t ch, u128 v) { (void)c; (void)v; fprintf(stderr, "unexpected wrch %u\n", ch); exit(3); }
void spu_invalid_insn(spu_context* c, uint32_t pc, uint32_t w) { (void)c; fprintf(stderr, "invalid insn %X %X\n", pc, w); exit(3); }
void spu_register_function(uint32_t a, void (*f)(spu_context*)) { (void)a; (void)f; }
int r2nj_gate(spu_context* c, int k, void (*l)(spu_context*)) { (void)c; (void)k; (void)l; return 0; }
uint32_t r2nj_4154_compact(spu_context* c, uint32_t b, uint32_t e) { (void)c; (void)b; (void)e; return 0; }

#define F4154(a) jobmod_41541a94f5a5_e6848_spu_func_0000##a
#define F7DB0(a) jobmod_7db0447de77b_eD748_spu_func_0000##a
void F4154(81C0)(spu_context*); void F4154(4D88)(spu_context*); void F4154(4430)(spu_context*);
void F4154(4030)(spu_context*); void F4154(47B0)(spu_context*);
void F7DB0(9440)(spu_context*); void F7DB0(AC48)(spu_context*);
#define FC91A(a) jobmod_c91a4ce8a816_e8260_spu_func_0000##a
void FC91A(93B0)(spu_context*);

/* ---- rng ---- */
static uint64_t rs = 0x9E3779B97F4A7C15ull;
static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (uint32_t)(rs >> 16); }
static uint32_t rr(uint32_t n) { return n ? rnd() % n : 0; }
static void wr32(uint8_t* ls, uint32_t a, uint32_t v) { ls[a] = (uint8_t)(v >> 24); ls[a + 1] = (uint8_t)(v >> 16); ls[a + 2] = (uint8_t)(v >> 8); ls[a + 3] = (uint8_t)v; }
/* a float word: mostly ordinary values, some specials (Inf/NaN/denormal/huge
 * test the SPU extended-range and flush handling) */
static uint32_t fword(int special_permille)
{
    if ((int)rr(1000) < special_permille) {
        static const uint32_t sp[] = { 0, 0x80000000u, 1, 0x807FFFFFu, 0x00800000u, 0x7F7FFFFFu, 0xFF7FFFFFu,
                                       0x7F800000u, 0xFF800000u, 0x7FC00000u, 0xFFFFFFFFu, 0x7F000000u, 0x01000000u };
        return sp[rr(sizeof sp / sizeof sp[0])];
    }
    const uint32_t e = 127 - 20 + rr(40);
    return (rnd() & 0x80000000u) | (e << 23) | (rnd() & 0x7FFFFFu);
}
static void fill_floats(uint8_t* ls, uint32_t lo, uint32_t hi, int sp)
{
    if (hi > SPU_LS_SIZE) hi = SPU_LS_SIZE;
    for (uint32_t a = lo; a < hi; a += 4) wr32(ls, a, fword(sp));
}

/* ---- state ---- */
static spu_context* C;        /* lifted */
static uint8_t* NLS;          /* native LS */
static u128 NG[128];
static uint8_t* ILS;          /* input copy */
static u128 IG[128];

/* the lifted reference always runs in the SPU threads' mode; NJ_MXCSR sets the
 * mode the native side starts in (r2nj_kernel_run must switch to the SPU mode) */
static unsigned SPU_CSR, NAT_CSR;
/* NJ_MXCSR: the mode the native side starts in; NJ_REF_MXCSR: the lifted
 * reference's mode (default the SPU mode); NJ_NO_FP_GUARD=1: r2nj_kernel_run
 * does not switch modes. All three in RN reproduce a game thread without
 * spu_thread_fp_init before the fix. */
static void fp_modes(void)
{
    SPU_CSR = NAT_CSR = _mm_getcsr();
    if (getenv("NJ_REF_MXCSR")) SPU_CSR = (unsigned)strtoul(getenv("NJ_REF_MXCSR"), 0, 0);
    if (getenv("NJ_NO_FP_GUARD") && atoi(getenv("NJ_NO_FP_GUARD"))) g_r2nj_fp_guard = 0;
    if (getenv("NJ_MXCSR")) NAT_CSR = (unsigned)strtoul(getenv("NJ_MXCSR"), 0, 0);
    _mm_setcsr(NAT_CSR);
}
static void run_lifted(void (*f)(spu_context*))
{
    _mm_setcsr(SPU_CSR);
    C->host_depth = 1; C->int_enable = 0; g_spu_grp_entry = 0; g_spu_trampoline_fn = 0;
    f(C);
    for (int guard = 0; g_spu_trampoline_fn && g_spu_trampoline_fn != spu_indirect_branch; guard++) {
        void (*t)(spu_context*) = g_spu_trampoline_fn; g_spu_trampoline_fn = 0; t(C);
        if (guard > 1000000) { fprintf(stderr, "lifted runaway\n"); exit(3); }
    }
    g_spu_trampoline_fn = 0;
    _mm_setcsr(NAT_CSR);
}
/* the FFT stages through the dispatch table the gate uses (r2nj_kernel_run) */
static int d_4d88(uint8_t* l, u128* g) { return r2nj_kernel_run(R2NJ_K_4154_FFT_COL, l, g); }
static int d_4430(uint8_t* l, u128* g) { return r2nj_kernel_run(R2NJ_K_4154_FFT_ROW, l, g); }
static int d_4030(uint8_t* l, u128* g) { return r2nj_kernel_run(R2NJ_K_4154_FFT_ROW0, l, g); }
static int d_47b0(uint8_t* l, u128* g) { return r2nj_kernel_run(R2NJ_K_4154_FFT_COL0, l, g); }
static int d_phasor(uint8_t* l, u128* g) { return r2nj_kernel_run(R2NJ_K_4154_PHASOR, l, g); }
static int d_grad(uint8_t* l, u128* g) { return r2nj_kernel_run(R2NJ_K_7DB0_GRAD, l, g); }
static int d_upblend(uint8_t* l, u128* g) { return r2nj_kernel_run(R2NJ_K_7DB0_UPBLEND, l, g); }
static int d_c91a(uint8_t* l, u128* g) { return r2nj_kernel_run(R2NJ_K_C91A_MARK, l, g); }
static void snapshot(void) { memcpy(ILS, C->ls, SPU_LS_SIZE); memcpy(IG, C->gpr, sizeof IG); }

typedef struct { const char* name; int (*nat)(uint8_t*, u128*); void (*lif)(spu_context*); int kid; unsigned cases, ok, declined, bad; double tl, tn; unsigned nb; } kstat;

/* FFT stages (kid < 0): all 128 registers. The older kernels: the gate's rule
 * (r0/r1, r80..r127 and the kernel's outregs; the other volatiles are dead). */
static int reg_must(const kstat* k, int r)
{
    if (k->kid < 0) return 1;
    const uint64_t outm = r2nj_kernel_outregs(k->kid);
    return r < 2 || r >= 80 || (r < 64 && ((outm >> r) & 1));
}
static int compare(kstat* k, int nrc)
{
    if (!nrc) {   /* declined: must not have written anything */
        k->declined++;
        if (memcmp(NLS, ILS, SPU_LS_SIZE) || memcmp(NG, IG, sizeof NG)) { k->bad++; printf("  %s: declined but wrote\n", k->name); return 0; }
        return 1;
    }
    for (uint32_t i = 0; i < SPU_LS_SIZE; i++)
        if (NLS[i] != C->ls[i]) {
            k->bad++;
            if (k->bad <= 3) printf("  %s case %u: LS diff at 0x%05X native %02X lifted %02X (r3=%08X r4=%08X)\n",
                                    k->name, k->cases, i, NLS[i], C->ls[i], IG[3]._u32[0], IG[4]._u32[0]);
            return 0;
        }
    for (int r = 0; r < 128; r++)
        if (reg_must(k, r) && memcmp(&NG[r], &C->gpr[r], sizeof(u128))) {
            k->bad++;
            if (k->bad <= 3) printf("  %s case %u: reg r%d differs (native %08X %08X %08X %08X lifted %08X %08X %08X %08X)\n",
                                    k->name, k->cases, r, NG[r]._u32[0], NG[r]._u32[1], NG[r]._u32[2], NG[r]._u32[3],
                                    C->gpr[r]._u32[0], C->gpr[r]._u32[1], C->gpr[r]._u32[2], C->gpr[r]._u32[3]);
            return 0;
        }
    k->ok++;
    return 1;
}
/* PS3_SPU_ACCURATE_XFLOAT for the lifted reference (default 1) and, with
 * NJ_NATIVE_XF, a different one for the kernels: NJ_NATIVE_XF=0 runs the
 * kernels in the old clamp mode against the accurate lifted code, which must
 * then show differences on the extended-range (exponent 255 / overflow) cases. */
extern int g_spu_xf_accurate;
static int REF_XF = 1, NAT_XF = 1;
static void run_case(kstat* k, int bench)
{
    snapshot();
    memcpy(NLS, ILS, SPU_LS_SIZE); memcpy(NG, IG, sizeof NG);
    g_spu_xf_accurate = NAT_XF;
    const int nrc = k->nat(NLS, NG);
    g_spu_xf_accurate = REF_XF;
    run_lifted(k->lif);
    k->cases++;
    if (compare(k, nrc) && nrc && bench) {
        uint64_t bn = ~0ull, bl = ~0ull;
        for (int rep = 0; rep < 20; rep++) {
            memcpy(NLS, ILS, SPU_LS_SIZE); memcpy(NG, IG, sizeof NG);
            uint64_t a = __rdtsc(); k->nat(NLS, NG); uint64_t b = __rdtsc();
            if (b - a < bn) bn = b - a;
            memcpy(C->ls, ILS, SPU_LS_SIZE); memcpy(C->gpr, IG, sizeof IG);
            a = __rdtsc(); run_lifted(k->lif); b = __rdtsc();
            if (b - a < bl) bl = b - a;
        }
        k->tn += (double)bn; k->tl += (double)bl; k->nb++;
    }
}

static void base_ls(void)
{
    for (uint32_t a = 0; a < SPU_LS_SIZE; a += 4) wr32(C->ls, a, rnd());
    for (int r = 0; r < 128; r++) for (int w = 0; w < 4; w++) C->gpr[r]._u32[w] = rnd();
    C->gpr[1]._u32[0] = 0x3FF00; C->gpr[0]._u32[0] = 0x100;
}
/* shufb control quad that moves whole words (source word 0..7 of a:b) */
static void wperm(uint8_t* ls, uint32_t a, int bad)
{
    for (int w = 0; w < 4; w++) {
        const uint32_t k = rr(8);
        for (int j = 0; j < 4; j++) ls[a + 4 * w + j] = (uint8_t)(4 * k + j);
    }
    if (bad) ls[a + rr(16)] = (uint8_t)rnd();
}

/* ---- FFT stage cases ---- */
static void fft_case(kstat* k, int col, int bench)
{
    base_ls();
    uint8_t* ls = C->ls;
    fill_floats(ls, 0xA980, 0xAE00, bench ? 0 : 5);   /* bench: game-like data, no specials */
    const int badctl = !bench && rr(20) == 0;
    wperm(ls, 0x33880, badctl); wperm(ls, 0xABE0, badctl); wperm(ls, 0xAAC0, badctl); wperm(ls, 0xAAD0, badctl);
    uint32_t n = bench ? (col ? 16 : 32) : 2 * (1 + rr(20));  /* lines; bench = the game's 0x9F70 calls ($r4 = 32) */
    if (!bench && rr(10) == 0) n |= 1;                         /* odd: native declines */
    const uint32_t foot = col ? 16 * n + 0x1F00 : 256 * n;
    uint32_t p = bench ? 0x10000 : rr((SPU_LS_SIZE - foot) / 16) * 16;
    if (!bench && rr(4) == 0) p = 0xA000 + 16 * rr(0x100);     /* over the constant tables */
    if (p + foot > SPU_LS_SIZE) p = (SPU_LS_SIZE - foot) & ~15u;
    fill_floats(ls, p, p + foot, bench ? 0 : rr(3) == 0 ? 50 : 2);
    C->gpr[3]._u32[0] = p;
    C->gpr[4]._u32[0] = col ? 2 * n : n;
    run_case(k, bench);
}

/* ---- 81C0 phasor ---- */
static void phasor_case(kstat* k)
{
    base_ls();
    uint8_t* ls = C->ls;
    const uint32_t n = 1 + rr(1100);
    const uint32_t dst = 0x8000 + 4 * rr(0x400), tab = 0x20000 + 4 * rr(0x100), src = 0x24000 + rr(0x100), ip = 0x26000 + rr(0x100);
    fill_floats(ls, tab, tab + 2048, 5);
    wr32(ls, 0x335C0, ip);
    C->gpr[3]._u32[0] = dst; C->gpr[4]._u32[0] = tab; C->gpr[5]._u32[0] = src; C->gpr[6]._u32[0] = n;
    run_case(k, 0);
}
/* ---- 9440 grad ---- */
static void grad_case(kstat* k)
{
    base_ls();
    uint8_t* ls = C->ls;
    const uint32_t W = 8 * (1 + rr(8)), H = 1 + rr(40), stride = W + 4 * rr(3);
    const uint32_t src = 0x10000 + 16 * rr(64);
    fill_floats(ls, src - 4 * stride - 64, src + 4 * stride * (H + 2) + 64, 3);
    C->gpr[3]._u32[0] = 0x30000 + 16 * rr(64); C->gpr[4]._u32[0] = src; C->gpr[5]._u32[0] = W; C->gpr[6]._u32[0] = H;
    C->gpr[7]._u32[0] = stride; C->gpr[8]._u32[0] = 16 * (W / 8) + 16 * rr(3); C->gpr[9]._u32[0] = rr(2);
    for (int r = 10; r <= 13; r++) for (int w = 0; w < 4; w++) C->gpr[r]._u32[w] = fword(0);
    run_case(k, 0);
}
/* ---- AC48 upblend ---- */
static void upblend_case(kstat* k)
{
    base_ls();
    uint8_t* ls = C->ls;
    const uint32_t W = 8 * (1 + rr(8)), H = 2 * (1 + rr(16));
    fill_floats(ls, 0x10000, 0x18000, 3);
    fill_floats(ls, 0x20000, 0x22000, 3);
    fill_floats(ls, 0x24000, 0x25000, 3);
    C->gpr[3]._u32[0] = 0x30000; C->gpr[4]._u32[0] = 0x10000 + 16 * rr(16);
    C->gpr[6]._u32[0] = 0x20000 + 16 * rr(0x200); C->gpr[8]._u32[0] = 0x24000 + 16 * rr(0x100);
    for (int r = 5; r <= 9; r += 2) for (int w = 0; w < 4; w++) C->gpr[r]._u32[w] = fword(0);
    C->gpr[10]._u32[0] = W; C->gpr[11]._u32[0] = H;
    run_case(k, 0);
}

/* ---- c91a 0x93B0 grid marking ----
 * grid i x j, P = i*C + j*A + B; box $r3 / $r4 (x = word 0, z = word 2) grown
 * by 1.1 * radius. Mostly a plausible layout (A along x, C along z, a box that
 * covers part of the grid, so cells land inside, outside and on the edges),
 * some fully random floats (specials), some counts <= 0, some grids that
 * overlap the constants or run past LS (native declines). */
static void c91a_case(kstat* k, int bench)
{
    base_ls();
    uint8_t* ls = C->ls;
    int32_t rows = bench ? 40 : (int32_t)(1 + rr(48)), cols = bench ? 40 : (int32_t)(1 + rr(48));
    if (!bench && rr(12) == 0) rows = -(int32_t)rr(3);
    if (!bench && rr(12) == 0) cols = -(int32_t)rr(3);
    if (!bench && rr(40) == 0) { rows = 1 + rr(3); cols = 1 + rr(0x3000); }
    uint32_t base = bench ? 0x20000 : rr(0x30000);
    const uint32_t sh = rr(16);
    if (!bench && sh == 0) base = 0x35340 - rr(0x400);                       /* may overlap the constants */
    if (!bench && sh == 1) base = SPU_LS_SIZE - rr(0x800);                   /* may run past LS */
    wr32(ls, 0x353F0, (uint32_t)rows); wr32(ls, 0x353E0, (uint32_t)cols); wr32(ls, 0x35470, base);
    wr32(ls, 0x35420, rnd());
    const int rnd_f = !bench && rr(6) == 0;
    union { float f; uint32_t u; } v;
#define FW(x) (v.f = (x), v.u)
    if (rnd_f) {
        for (uint32_t a = 0x35340; a < 0x35370; a += 4) wr32(ls, a, fword(200));
        wr32(ls, 0x35430, fword(200));
        for (int w = 0; w < 4; w++) { C->gpr[3]._u32[w] = fword(200); C->gpr[4]._u32[w] = fword(200); }
    } else {
        const float s = 0.25f + (float)rr(1000) / 100.0f, ox = (float)((int)rr(2000) - 1000) / 7.0f, oz = (float)((int)rr(2000) - 1000) / 9.0f;
        const float sk = rr(3) == 0 ? (float)((int)rr(200) - 100) / 1000.0f : 0.0f;
        wr32(ls, 0x35340, FW(ox)); wr32(ls, 0x35344, fword(0)); wr32(ls, 0x35348, FW(oz)); wr32(ls, 0x3534C, fword(0));
        wr32(ls, 0x35350, FW(s)); wr32(ls, 0x35354, fword(0)); wr32(ls, 0x35358, FW(sk)); wr32(ls, 0x3535C, fword(0));
        wr32(ls, 0x35360, FW(-sk)); wr32(ls, 0x35364, fword(0)); wr32(ls, 0x35368, FW(s)); wr32(ls, 0x3536C, fword(0));
        wr32(ls, 0x35430, FW((float)rr(400) / 37.0f));
        const float x0 = ox + s * (float)((int)rr(60) - 5), z0 = oz + s * (float)((int)rr(60) - 5);
        /* edges sometimes exactly on a cell (P == bound: fcgt strictness) */
        C->gpr[3]._u32[0] = FW(x0); C->gpr[3]._u32[2] = FW(z0);
        C->gpr[4]._u32[0] = FW(x0 + s * (float)rr(30)); C->gpr[4]._u32[2] = FW(z0 + s * (float)rr(30));
        if (rr(4) == 0) wr32(ls, 0x35430, 0);
    }
#undef FW
    run_case(k, bench);
}
/* ---- 0x9CBC compaction: one lifted iteration with SPU semantics ----
 * lqd a6 / lqd a7 / rotqby by a6 / cwd a7 + shufb / stqd a7; a6 += 8, a7 += 4 */
static void compact_iter(uint8_t* ls, uint32_t a6, uint32_t a7)
{
    uint8_t q6[16], q7[16], r[16];
    memcpy(q6, ls + (a6 & 0x3FFF0u), 16);
    memcpy(q7, ls + (a7 & 0x3FFF0u), 16);
    for (int j = 0; j < 16; j++) r[j] = q6[(j + (a6 & 15)) & 15];
    for (int j = 0; j < 4; j++) q7[(a7 & 12) + j] = r[j];
    memcpy(ls + (a7 & 0x3FFF0u), q7, 16);
}
static int compact_tests(int cases)
{
    int bad = 0, dec = 0, ok = 0;
    uint8_t* a = (uint8_t*)_aligned_malloc(SPU_LS_SIZE, 64);
    uint8_t* b = (uint8_t*)_aligned_malloc(SPU_LS_SIZE, 64);
    for (int c = 0; c < cases; c++) {
        for (uint32_t i = 0; i < SPU_LS_SIZE; i += 4) wr32(a, i, rnd());
        uint32_t base = c == 0 ? 0x10000 : 4 * rr(0x8000);
        if (rr(8) == 0) base += 1 + rr(3);                    /* unaligned: native declines */
        const uint32_t cnt = c == 0 ? 1024 : 1 + rr(1500);
        const uint32_t end = base + 8 * cnt;
        if (end > SPU_LS_SIZE) continue;
        memcpy(b, a, SPU_LS_SIZE);
        const uint32_t k = r2nj_4154_compact_ls(b, base, end);
        if (!k) { dec++; if (memcmp(a, b, SPU_LS_SIZE)) { bad++; printf("  compact: declined but wrote\n"); } continue; }
        if (k != cnt - 1) { bad++; printf("  compact: k=%u expected %u\n", k, cnt - 1); continue; }
        compact_iter(b, base + 8 * k, base + 4 * k);          /* the lifted loop's final iteration */
        for (uint32_t i = 0; i < cnt; i++) compact_iter(a, base + 8 * i, base + 4 * i);
        if (memcmp(a, b, SPU_LS_SIZE)) { bad++; if (bad < 4) printf("  compact: mismatch base %X cnt %u\n", base, cnt); }
        else ok++;
    }
    printf("%-14s cases=%d ok=%d declined=%d BAD=%d\n", "4154_compact", ok + dec + bad, ok, dec, bad);
    _aligned_free(a); _aligned_free(b);
    return bad;
}

/* --replay <file>: a game input dumped by R2_NATIVE_JOBS_DUMP (r2_native_jobs.c
 * r2nj_dump), run native and lifted (both in the SPU mode unless NJ_MXCSR) */
static int replay(const char* path)
{
    FILE* f = fopen(path, "rb");
    if (!f) { printf("cannot open %s\n", path); return 2; }
    char magic[8]; uint32_t hdr[4];
    C = (spu_context*)_aligned_malloc(sizeof(spu_context), 64);
    memset(C, 0, sizeof *C);
    C->ls = C->ls_store;
    NLS = (uint8_t*)_aligned_malloc(SPU_LS_SIZE, 64);
    ILS = (uint8_t*)_aligned_malloc(SPU_LS_SIZE, 64);
    if (fread(magic, 1, 8, f) != 8 || memcmp(magic, "R2NJDMP1", 8) || fread(hdr, 4, 4, f) != 4 ||
        fread(C->gpr, sizeof(u128), 128, f) != 128 || fread(C->ls, 1, SPU_LS_SIZE, f) != SPU_LS_SIZE) {
        printf("%s: not an R2NJDMP1 dump\n", path); fclose(f); return 2;
    }
    fclose(f);
    _mm_setcsr((_mm_getcsr() & ~0xE040u) | 0xE040u);
    fp_modes();
    const int kid = (int)hdr[0];
    void (*lif)(spu_context*) = 0;
    switch (kid) {
    case R2NJ_K_4154_PHASOR:   lif = F4154(81C0); break;
    case R2NJ_K_4154_FFT_COL:  lif = F4154(4D88); break;
    case R2NJ_K_4154_FFT_ROW:  lif = F4154(4430); break;
    case R2NJ_K_4154_FFT_ROW0: lif = F4154(4030); break;
    case R2NJ_K_4154_FFT_COL0: lif = F4154(47B0); break;
    case R2NJ_K_7DB0_GRAD:     lif = F7DB0(9440); break;
    case R2NJ_K_7DB0_UPBLEND:  lif = F7DB0(AC48); break;
    case R2NJ_K_C91A_MARK:     lif = FC91A(93B0); break;
    default: printf("kernel %d: no lifted reference in this harness\n", kid); return 2;
    }
    printf("replay %s: kernel %s call %u (game MXCSR 0x%04X) r3=%08X r4=%08X r5=%08X r6=%08X\n", path,
           r2nj_kernel_name(kid), hdr[1], hdr[2], C->gpr[3]._u32[0], C->gpr[4]._u32[0], C->gpr[5]._u32[0], C->gpr[6]._u32[0]);
    kstat k = { r2nj_kernel_name(kid), 0, lif, (kid >= R2NJ_K_4154_FFT_COL && kid <= R2NJ_K_4154_FFT_COL0) ? -1 : kid };
    snapshot();
    memcpy(NLS, ILS, SPU_LS_SIZE); memcpy(NG, IG, sizeof NG);
    const int nrc = r2nj_kernel_run(kid, NLS, NG);
    run_lifted(lif);
    const int ok = compare(&k, nrc);
    printf("%s\n", !nrc ? "native declined" : ok ? "BIT-EXACT" : "MISMATCH");
    return ok ? 0 : 1;
}

int main(int argc, char** argv)
{
    if (argc > 2 && !strcmp(argv[1], "--replay")) return replay(argv[2]);
    int cases = argc > 1 ? atoi(argv[1]) : 300;
    int bench = 0;
    for (int i = 1; i < argc; i++) if (!strcmp(argv[i], "--bench")) bench = 1;
    if (cases <= 0) cases = 300;
    _mm_setcsr((_mm_getcsr() & ~0x6000u & ~0x8040u) | 0x6000u | 0x8040u);   /* RZ + FTZ + DAZ like the SPU threads */
    fp_modes();
    if (getenv("PS3_SPU_ACCURATE_XFLOAT")) REF_XF = getenv("PS3_SPU_ACCURATE_XFLOAT")[0] != '0';
    NAT_XF = getenv("NJ_NATIVE_XF") ? atoi(getenv("NJ_NATIVE_XF")) != 0 : REF_XF;
    printf("xfloat: lifted %s, native %s\n", REF_XF ? "accurate" : "clamp", NAT_XF ? "accurate" : "clamp");
    C = (spu_context*)_aligned_malloc(sizeof(spu_context), 64);
    memset(C, 0, sizeof *C);
    C->ls = C->ls_store;
    NLS = (uint8_t*)_aligned_malloc(SPU_LS_SIZE, 64);
    ILS = (uint8_t*)_aligned_malloc(SPU_LS_SIZE, 64);

    kstat ks[] = {
        { "4154_fft_col", d_4d88, F4154(4D88), -1 },
        { "4154_fft_row", d_4430, F4154(4430), -1 },
        { "4154_fft_row0", d_4030, F4154(4030), -1 },
        { "4154_fft_col0", d_47b0, F4154(47B0), -1 },
        { "4154_phasor", d_phasor, F4154(81C0), R2NJ_K_4154_PHASOR },
        { "7db0_grad", d_grad, F7DB0(9440), R2NJ_K_7DB0_GRAD },
        { "7db0_upblend", d_upblend, F7DB0(AC48), R2NJ_K_7DB0_UPBLEND },
        { "c91a_mark", d_c91a, FC91A(93B0), R2NJ_K_C91A_MARK },
    };
    int bad = 0;
    for (int i = 0; i < 8; i++) {
        kstat* k = &ks[i];
        for (int c = 0; c < cases; c++) {
            if (i < 4) fft_case(k, i == 0 || i == 3, 0);
            else if (i == 4) phasor_case(k);
            else if (i == 5) grad_case(k);
            else if (i == 6) upblend_case(k);
            else c91a_case(k, 0);
        }
        if (i == 7) for (int c = 0; c < (bench ? 20 : 1); c++) c91a_case(k, 1);
        /* the game's call shape (0x9F70: $r4 = 32) must run native through the dispatch table */
        if (i < 4) for (int c = 0; c < (bench ? 5 : 1); c++) fft_case(k, i == 0 || i == 3, 1);
        if (i < 4 && !k->nb) { printf("  %s: game-shape call declined\n", k->name); bad++; }
        printf("%-14s cases=%u ok=%u declined=%u BAD=%u", k->name, k->cases, k->ok, k->declined, k->bad);
        if (k->nb) printf("  | bench: lifted %.0f cyc, native %.0f cyc, %.1fx", k->tl / k->nb, k->tn / k->nb, k->tl / k->tn);
        printf("\n");
        bad += (int)k->bad;
    }
    bad += compact_tests(cases * 4);
    {   /* the comparison must catch a deliberately wrong native result */
        kstat m = { "mutation", r2nj_4154_fft_4d88, F4154(4D88), -1 };
        fft_case(&m, 1, 1);
        const unsigned before = m.bad;
        memcpy(NLS, ILS, SPU_LS_SIZE); memcpy(NG, IG, sizeof NG);
        m.nat(NLS, NG);
        NLS[0x10000 + 0x1F00 + 7] ^= 1;
        compare(&m, 1);
        printf("mutation check: %s\n", m.bad > before ? "caught (ok)" : "NOT CAUGHT");
        if (m.bad == before) bad++;
    }
    printf(bad ? "FAILED (%d)\n" : "ALL BIT-EXACT\n", bad);
    return bad ? 1 : 0;
}
