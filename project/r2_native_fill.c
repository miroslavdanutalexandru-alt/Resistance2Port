/* R2 native SPU kernels 7 and 13 (R2_NATIVE_JOBS_FILL / R2_NATIVE_JOBS_DELAY,
 * both off by default). Picked from the PGO profile's basic-block counts of the
 * lifted SPU code (the two hottest SPU loops of the game that are not polling):
 *
 *   R2NJ_K_RAWB_MEMSET  rawprogB (the raw SPU 1 program) 0x13AE8: the rest of
 *                       its memset (0x13AB8) after the alignment checks:
 *                         0x13AE8: ai r2,r2,-16 ; stqd r7,0(r6) ; ai r6,r6,16 ;
 *                                  brnz r2 -> 0x13AE8
 *                         0x13AF8: r4 tail bytes (rotqmby / selb) ; 0x13B18:
 *                                  r3 = r8 ; return
 *                       ~1000 quadwords a call, ~15 % of all R2 SPU block counts.
 *   R2NJ_K_DELAY_48F0   jobmod_543fe71499dc_e4440 / jobmod_b50019c33e72_e3728
 *                       0x48F0: a busy delay (r3 >>= 2 ; do r3 -= 1 while
 *                       r3.w0) between two DMA polls of a job-sync word. Lifted
 *                       it burns a host core for nothing; native it leaves the
 *                       registers exactly as the loop does and waits the same
 *                       order of time with a thread yield + pause loop, so a
 *                       4-core CPU gets that core back for the game thread.
 *
 * Both are plain function kernels (r2nj_gate at the function top, hooks in
 * tools/hooks/spu/r2_rawprogB.json, r2_jobmod_543fe71499dc_e4440.json,
 * r2_jobmod_b50019c33e72_e3728.json) and run under the usual self-check. */
#include "spu_context.h"
#include "spu_helpers.h"
#include "r2_native_jobs.h"
#include <string.h>
#if defined(_WIN32)
__declspec(dllimport) int __stdcall SwitchToThread(void);   /* kernel32; no <windows.h> next to the SPU headers */
#else
#include <sched.h>
#endif
#if defined(__x86_64__) || defined(_M_X64)
#include <immintrin.h>
#endif

static u128 r2nj_ld(const uint8_t* ls, uint32_t a)
{
    u128 v;
    a &= SPU_LS_MASK & ~0xFu;
    for (int i = 0; i < 4; i++) {
        const uint8_t* p = ls + a + 4 * i;
        v._u32[i] = (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
    }
    return v;
}
static void r2nj_st(uint8_t* ls, uint32_t a, const u128* v)
{
    a &= SPU_LS_MASK & ~0xFu;
    for (int i = 0; i < 4; i++) {
        uint8_t* p = ls + a + 4 * i;
        const uint32_t w = v->_u32[i];
        p[0] = (uint8_t)(w >> 24); p[1] = (uint8_t)(w >> 16); p[2] = (uint8_t)(w >> 8); p[3] = (uint8_t)w;
    }
}

/* ---- kernel 7: rawprogB 0x13AE8 (memset body + tail + return) ----------- */
int r2nj_rawb_memset(uint8_t* ls, u128* gpr)
{
    const uint32_t c = gpr[2]._u32[0];
    if ((c & 15u) || c == 0 || c > R2NJ_LS_SIZE) return 0;
    const uint32_t n = c / 16u;
    uint8_t pat[16];
    for (int i = 0; i < 4; i++) {
        const uint32_t w = gpr[7]._u32[i];
        pat[i * 4] = (uint8_t)(w >> 24); pat[i * 4 + 1] = (uint8_t)(w >> 16);
        pat[i * 4 + 2] = (uint8_t)(w >> 8); pat[i * 4 + 3] = (uint8_t)w;
    }
    const int same = !memcmp(pat, pat + 1, 15);
    uint32_t a = gpr[6]._u32[0] & SPU_LS_MASK & ~0xFu, left = n;
    while (left) {
        uint32_t run = (R2NJ_LS_SIZE - a) / 16u;   /* quadwords before the LS wraps */
        if (run > left) run = left;
        if (same) memset(ls + a, pat[0], (size_t)run * 16u);
        else for (uint32_t i = 0; i < run; i++) memcpy(ls + a + i * 16u, pat, 16);
        left -= run;
        a = (a + run * 16u) & SPU_LS_MASK;
    }
    for (int i = 0; i < 4; i++) {
        gpr[2]._u32[i] -= 16u * n;
        gpr[6]._u32[i] += 16u * n;
    }
    /* 0x13AF8: the r4 leading bytes of the next quadword */
    if (gpr[4]._u32[0] != 0) {
        gpr[20] = spu_sfi(gpr[4], 0);
        gpr[17] = r2nj_ld(ls, gpr[6]._u32[0]);
        gpr[19] = spu_il(-1);
        gpr[18] = spu_rotqmby(gpr[19], gpr[20]);
        gpr[16] = spu_selb(gpr[7], gpr[17], gpr[18]);
        r2nj_st(ls, gpr[6]._u32[0], &gpr[16]);
    }
    /* 0x13B18 */
    gpr[3] = spu_ori(gpr[8], 0);
    return 1;
}

/* ---- kernel 13: 543fe / b50019 0x48F0 busy delay ----------------------- */
static void r2nj_delay_wait(uint32_t n)
{
#if defined(__x86_64__) || defined(_M_X64)
    /* the lifted loop takes about a cycle or two per pass; give the core away
     * once, then pause until roughly n TSC ticks have gone by */
    const uint64_t t0 = __rdtsc();
#if defined(_WIN32)
    SwitchToThread();
#else
    sched_yield();
#endif
    if (n > (1u << 20)) n = 1u << 20;
    while (__rdtsc() - t0 < n) _mm_pause();
#else
    (void)n;
#endif
}

int r2nj_delay_48f0(uint8_t* ls, u128* gpr)
{
    (void)ls;
    const u128 s = spu_rotmai(gpr[3], -2);
    const int32_t n = (int32_t)s._u32[0];
    if (n <= 0) return 0;   /* 0 / negative: the lifted loop wraps (2^32 passes) */
    for (int i = 0; i < 4; i++) gpr[3]._u32[i] = s._u32[i] - (uint32_t)n;
    r2nj_delay_wait((uint32_t)n);
    return 1;
}
