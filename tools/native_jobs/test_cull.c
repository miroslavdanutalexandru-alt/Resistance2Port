/* Offline bit-exact harness: dd413 0x42E0 (triangle cull + compaction),
 * lifted (generated jobmod_dd413431e518_e1970 spu_recomp.c) vs native
 * (project/r2_native_jobs_kern.c r2nj_dd413_cull). Same compile flags as the
 * game's lifted SPU sources. Usage: test_cull [cases] [seed] [mutate] */
#include "spu_context.h"
#include "r2_native_jobs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <intrin.h>
#include <windows.h>

void jobmod_dd413431e518_e1970_spu_func_000042E0(spu_context* ctx);
int r2nj_dd413_cull(uint8_t* ls, u128* gpr);

/* the lifted entry consults the gate first: always say "not native" */
int r2nj_gate(spu_context* c, int k, void (*f)(spu_context*)) { (void)c; (void)k; (void)f; return 0; }
SPU_THREAD_LOCAL uint32_t g_spu_grp_entry;

static uint64_t s_rng;
static inline uint32_t rnd(void) { s_rng ^= s_rng << 13; s_rng ^= s_rng >> 7; s_rng ^= s_rng << 17; return (uint32_t)(s_rng >> 11); }
static inline uint32_t rr(uint32_t n) { return n ? rnd() % n : 0; }
static void be32(uint8_t* p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static void be16(uint8_t* p, uint32_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }

static const uint8_t cull_tab[0x70] = {
    0x00,0x01,0x02,0x03,0x04,0x05,0x06,0x07,0x08,0x09,0x0A,0x0B,0x0C,0x0D,0x0E,0x0F,
    0x04,0x05,0x06,0x07,0x14,0x15,0x16,0x17,0x00,0x01,0x02,0x03,0x10,0x11,0x12,0x13,
    0x00,0x01,0x02,0x03,0x10,0x11,0x12,0x13,0x04,0x05,0x06,0x07,0x14,0x15,0x16,0x17,
    0x08,0x09,0x0A,0x0B,0x18,0x19,0x1A,0x1B,0x0C,0x0D,0x0E,0x0F,0x1C,0x1D,0x1E,0x1F,
    0x0C,0x0D,0x0E,0x0F,0x1C,0x1D,0x1E,0x1F,0x08,0x09,0x0A,0x0B,0x18,0x19,0x1A,0x1B,
    0x08,0x09,0x0A,0x0B,0x0C,0x0D,0x0E,0x0F,0x10,0x11,0x12,0x13,0x14,0x15,0x16,0x17,
    0x08,0x09,0x18,0x19,0x0C,0x0D,0x1C,0x1D,0x00,0x01,0x10,0x11,0x04,0x05,0x14,0x15 };

static uint32_t rfloat(void)
{
    switch (rr(16)) {
    case 0: return 0;                                   /* +0 */
    case 1: return 0x80000000u;                         /* -0 */
    case 2: return rnd() & 0x807FFFFFu;                 /* denormal */
    case 3: return (rnd() & 0x80000000u) | 0x7F800000u | (rnd() & 0x7FFFFF);   /* inf/NaN pattern (SPU: huge) */
    case 4: return rnd() ^ (rnd() << 16);               /* any bits */
    case 5: { const uint32_t s = rnd() & 0x80000000u; return s | ((uint32_t)(rr(40) + 200) << 23) | (rnd() & 0x7FFFFF); }   /* huge */
    default: { const uint32_t s = rnd() & 0x80000000u; return s | ((uint32_t)(rr(30) + 112) << 23) | (rnd() & 0x7FFFFF); }   /* ordinary */
    }
}

typedef struct { u128 gpr[128]; } regs;

int main(int argc, char** argv)
{
    const long cases = argc > 1 ? atol(argv[1]) : 20000;
    s_rng = argc > 2 ? strtoull(argv[2], 0, 0) : 0x9E3779B97F4A7C15ull;
    const int mutate = argc > 3 ? atoi(argv[3]) : 0;
    spu_thread_fp_init();
    spu_context* ctx = (spu_context*)_aligned_malloc(sizeof(spu_context), 64);
    uint8_t* lsN = (uint8_t*)_aligned_malloc(SPU_LS_SIZE, 64);
    uint8_t* ls0 = (uint8_t*)_aligned_malloc(SPU_LS_SIZE, 64);
    regs* rN = (regs*)_aligned_malloc(sizeof(regs), 64);
    regs* r0 = (regs*)_aligned_malloc(sizeof(regs), 64);
    long ok = 0, bad = 0, decl = 0, kept_tot = 0;
    double t_l = 0, t_n = 0;
    LARGE_INTEGER f; QueryPerformanceFrequency(&f);
    for (long it = 0; it < cases; it++) {
        /* ---- input ---- */
        for (uint32_t i = 0; i < SPU_LS_SIZE; i += 4) { const uint32_t v = rnd(); memcpy(ls0 + i, &v, 4); }
        const int tabmode = rr(4);
        for (uint32_t i = 0x5D40; i < 0x7D40; i++) {
            uint8_t b = (uint8_t)rnd();
            if (tabmode) {   /* plausible shufb controls: byte selects, a few specials */
                b &= 0x1F;
                if (rr(32) == 0) b = (uint8_t)(0x80 | (rr(3) << 5) | (rnd() & 0x1F));
            }
            ls0[i] = b;
        }
        if (rr(64)) memcpy(ls0 + 0x7D40, cull_tab, sizeof cull_tab);   /* 1/64: wrong table -> must decline */
        uint32_t r6 = 1 + rr(rr(4) ? 200 : 1500);
        if (rr(32) == 0) r6 = 1 + rr(8);
        const uint32_t r5 = 0x08000 + 16 * rr(0x1000);                  /* vertex base, quad aligned */
        const uint32_t nv = 8 + rr(rr(2) ? 64 : 3000);
        uint32_t r4 = 0x20000 + rr(0x8000);
        if (rr(4) == 0) r4 &= ~1u; else r4 &= ~1u;                       /* u16 aligned */
        uint32_t r3;
        switch (rr(4)) {
        case 0: r3 = r4; break;                                           /* in place */
        case 1: r3 = r4 + 2 * rr(64); break;                              /* overlapping */
        default: r3 = 0x30000 + rr(0x8000); break;                        /* separate, any alignment */
        }
        if (rr(2)) r3 &= ~1u;
        /* vertices: word 0 clip code, 1..3 x/y/z */
        for (uint32_t v = 0; v < nv && r5 + 16 * v + 16 <= SPU_LS_SIZE; v++) {
            uint8_t* q = ls0 + r5 + 16 * v;
            uint32_t cc = 0;
            if (rr(3) == 0) cc = 1u << rr(32);
            if (rr(16) == 0) cc = rnd();
            be32(q, cc); be32(q + 4, rfloat()); be32(q + 8, rfloat()); be32(q + 12, rfloat());
        }
        for (uint32_t i = 0; i < r6 + 40; i++) {
            uint32_t idx = rr(nv);
            if (rr(64) == 0) idx = rnd() & 0xFFFF;                         /* out of range: LS wrap */
            if (rr(16) == 0 && i >= 3) { uint32_t o; memcpy(&o, ls0 + ((r4 + 2 * (i - 1 - rr(2))) & 0x3FFFE), 2); idx = ((o & 0xFF) << 8) | (o >> 8); }   /* shared vertex */
            be16(ls0 + ((r4 + 2 * i) & 0x3FFFE), idx);
        }
        memset(r0, 0, sizeof *r0);
        for (int i = 0; i < 128; i++) for (int w = 0; w < 4; w++) r0->gpr[i]._u32[w] = rnd();
        r0->gpr[3]._u32[0] = r3; r0->gpr[4]._u32[0] = r4; r0->gpr[5]._u32[0] = r5; r0->gpr[6]._u32[0] = r6;
        for (int w = 1; w < 4; w++) { r0->gpr[3]._u32[w] = rr(2) ? r3 + rr(1000) : rnd(); r0->gpr[6]._u32[w] = rr(2) ? rr(2000) : rnd(); }
        for (int w = 0; w < 4; w++) r0->gpr[7]._u32[w] = rr(3) == 0 ? 0 : rnd();
        r0->gpr[0]._u32[0] = 0x4F38; r0->gpr[1]._u32[0] = 0x3FF00;
        /* ---- lifted ---- */
        memset(ctx, 0, offsetof(spu_context, ls_store));
        memcpy(ctx->ls_store, ls0, SPU_LS_SIZE);
        ctx->ls = ctx->ls_store;
        memcpy(ctx->gpr, r0->gpr, sizeof r0->gpr);
        ctx->host_depth = 1; ctx->pc = 0x42E0;
        LARGE_INTEGER a, b, c;
        QueryPerformanceCounter(&a);
        jobmod_dd413431e518_e1970_spu_func_000042E0(ctx);
        QueryPerformanceCounter(&b);
        /* ---- native ---- */
        memcpy(lsN, ls0, SPU_LS_SIZE);
        memcpy(rN, r0, sizeof *r0);
        if (mutate == 1) rN->gpr[7]._u32[0] ^= 0x80000000u;
        if (mutate == 2) lsN[r5 + 16 * rr(nv) + 7] ^= 1;
        const int done = r2nj_dd413_cull(lsN, rN->gpr);
        QueryPerformanceCounter(&c);
        if (!done) {
            decl++;
            if (memcmp(lsN, ls0, SPU_LS_SIZE) || memcmp(rN, r0, sizeof *r0)) { printf("case %ld: DECLINED BUT WROTE\n", it); bad++; }
            continue;
        }
        t_l += (double)(b.QuadPart - a.QuadPart); t_n += (double)(c.QuadPart - b.QuadPart);
        if (it < 64 && getenv("CULL_BENCH")) {   /* warm repeated timing, min of 32 */
            static uint8_t* lsB; if (!lsB) lsB = (uint8_t*)_aligned_malloc(SPU_LS_SIZE, 64);
            static double bl, bn; long long ml = 1LL << 62, mn = 1LL << 62;
            for (int rep = 0; rep < 32; rep++) {
                memcpy(ctx->ls_store, ls0, SPU_LS_SIZE); memcpy(ctx->gpr, r0->gpr, sizeof r0->gpr);
                LARGE_INTEGER x, y; unsigned long long t0 = __rdtsc();
                jobmod_dd413431e518_e1970_spu_func_000042E0(ctx);
                unsigned long long t1 = __rdtsc(); if ((long long)(t1 - t0) < ml) ml = (long long)(t1 - t0);
                memcpy(lsB, ls0, SPU_LS_SIZE); regs rb; memcpy(&rb, r0, sizeof rb);
                t0 = __rdtsc(); r2nj_dd413_cull(lsB, rb.gpr); t1 = __rdtsc();
                if ((long long)(t1 - t0) < mn) mn = (long long)(t1 - t0);
                (void)x; (void)y;
            }
            bl += (double)ml; bn += (double)mn;
            if (it == 63 || it == cases - 1) printf("bench (warm, min of 32, 64 cases): lifted %.0f cyc, native %.0f cyc, %.2fx\n", bl / 64, bn / 64, bl / bn);
        }
        int diff = 0;
        if (memcmp(lsN, ctx->ls_store, SPU_LS_SIZE)) {
            uint32_t i = 0; while (lsN[i] == ctx->ls_store[i]) i++;
            if (bad < 8) printf("case %ld: LS differs at 0x%05X (lifted %02X native %02X) r3=%05X r4=%05X r5=%05X r6=%u\n",
                                it, i, ctx->ls_store[i], lsN[i], r3, r4, r5, r6);
            diff = 1;
        }
        if (memcmp(&rN->gpr[3], &ctx->gpr[3], 16)) {
            if (bad < 8) printf("case %ld: r3 lifted %08X %08X %08X %08X native %08X %08X %08X %08X\n", it,
                                ctx->gpr[3]._u32[0], ctx->gpr[3]._u32[1], ctx->gpr[3]._u32[2], ctx->gpr[3]._u32[3],
                                rN->gpr[3]._u32[0], rN->gpr[3]._u32[1], rN->gpr[3]._u32[2], rN->gpr[3]._u32[3]);
            diff = 1;
        }
        if (memcmp(&rN->gpr[0], &ctx->gpr[0], 32) || memcmp(&rN->gpr[80], &ctx->gpr[80], 48 * 16)) {
            if (bad < 8) printf("case %ld: preserved regs differ\n", it);
            diff = 1;
        }
        if (diff) bad++; else { ok++; kept_tot += (long)rN->gpr[3]._u32[0]; }
    }
    printf("dd413_cull: %ld cases: %ld bit-exact, %ld MISMATCH, %ld declined (avg kept %.1f idx)\n",
           cases, ok, bad, decl, ok ? (double)kept_tot / ok : 0.0);
    if (t_n > 0) printf("time: lifted %.2f us/call, native %.2f us/call, %.2fx\n",
                        1e6 * t_l / f.QuadPart / (cases - decl), 1e6 * t_n / f.QuadPart / (cases - decl), t_l / t_n);
    return bad ? 1 : 0;
}
