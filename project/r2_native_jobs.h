/* R2 native SPURS job kernels (native_hot round, see files/native_hot_r2.md).
 *
 * Native host replacements for hot leaf routines of lifted SPU job modules.
 * Each kernel works on a raw LS image (256 KB, big-endian words) plus the
 * 128-entry SPU register file exactly like the lifted function would and is
 * bit-exact with it (float ops reproduce the spu_helpers.h fast path, built
 * with the same flags as the lifted sources). A kernel either completes
 * (returns 1: LS and its output registers updated) or declines (returns 0:
 * NOTHING written) -- then the lifted code runs.
 *
 *   R2NJ_K_DD413_XFORM4   jobmod_dd413431e518_e1970 0x4030: unpack 80-byte
 *                         records of packed 16-bit positions, 4x4 matrix
 *                         transform, clip-code + transpose to 64-byte output
 *   R2NJ_K_EDGE_ZLIB      spuelf0 0x8240: Edge zlib inflate_fast
 *                         (ps3recomp/runtime/spu/native_edge_zlib.c)
 *   R2NJ_K_7DB0_GRAD      jobmod_7db0447de77b_eD748 0x9440: water height
 *                         field -> packed 2x s8 gradient (normal) map
 *   R2NJ_K_7DB0_UPBLEND   jobmod_7db0447de77b_eD748 0xAC48: 2x upsample of
 *                         the coarse water grid + blend with two ring buffers
 *   R2NJ_K_4154_PHASOR    jobmod_41541a94f5a5_e6848 0x81C0: ocean spectrum
 *                         phasor rotation (input of the 0x9F70 FFT)
 *   R2NJ_K_DD413_CULL     jobmod_dd413431e518_e1970 0x42E0: triangle cull
 *                         (clip codes + winding) + index compaction; output
 *                         $r3 = kept index count
 *   R2NJ_K_029D_MEMCPY    jobmod_029d48175a74_e1A6D8 (img 203, the 3 ms/run
 *                         job) 0x1DF90: its memcpy (byte-disjoint ranges)
 *   R2NJ_K_RAWB_MEMSET    rawprogB (raw SPU 1) 0x13AE8: the rest of its memset
 *                         (16-byte fill + tail bytes + return; r2_native_fill.c).
 *                         OFF by default: R2_NATIVE_JOBS_FILL=1 (or mask bit 7).
 *   R2NJ_K_4154_FFT_COL   jobmod_41541a94f5a5_e6848 0x4D88 / 0x4430 /
 *   R2NJ_K_4154_FFT_ROW   0x4030 / 0x47B0 (bits 8..11): the four radix stages
 *   R2NJ_K_4154_FFT_ROW0  of the ocean FFT (0x9F70: column + row pass, both
 *   R2NJ_K_4154_FFT_COL0  of its paths). Generated from the lifted loop bodies
 *                         by tools/native_jobs_test/gen_fft.py (two loop
 *                         iterations per ymm, same op order and rounding);
 *                         decline unless the shufb controls are whole-word
 *                         permutations and the line count is even.
 *   R2NJ_K_4154_COMPACT   0x9A88 loop at 0x9CBC (bit 12): in-place even-word
 *                         compaction after the FFT (hooked inside 0x9A88 via
 *                         r2nj_4154_compact; does all but the last iteration).
 *   R2NJ_K_DELAY_48F0     jobmod_543fe71499dc_e4440 / jobmod_b50019c33e72_e3728
 *                         0x48F0 (bit 13): a busy delay between two DMA polls;
 *                         native: same registers, thread yield + pause instead
 *                         of spinning (r2_native_fill.c). OFF by default:
 *                         R2_NATIVE_JOBS_DELAY=1 (or mask bit 13).
 *   R2NJ_K_C91A_MARK      jobmod_c91a4ce8a816_e8260 (img 225) 0x93B0 (bit 14):
 *                         per cell of a rows x cols byte grid, P = i*C + j*A + B
 *                         (fma), byte |= 0x80 unless P.x / P.z lie inside the box
 *                         $r3 / $r4 grown by 1.1 * radius. AVX2, 8 cells per step.
 *                         Switch R2_NATIVE_JOBS_C91A (0/1, overrides the mask bit).
 *   Kernel bits 0..6 and 8..12 are on by default: byte-exact on the offline
 *   fuzz (tools/native_jobs_test: lifted vs native, whole LS + registers;
 *   dd413 0x4030 also on replayed real inputs; bit 6, the 029d memcpy at
 *   0x1DF90, on the real img-203 capture replay) and guarded at run time by
 *   the self-check with confirm-before-disable. dd413 and the water kernels are
 *   AVX2-only (the FFT stages also need FMA); the baseline build clears their bits.
 *
 * Switches (read once; on/off switches take 1/on/true/yes, 0/off/false/no,
 * any case -- port_native_parse_bool, the same rules in all ports):
 *   R2_NATIVE_JOBS=1         native kernels on (DEFAULT). 0 = lifted only.
 *   R2_NATIVE_JOBS_MASK=0x1F7F kernels to replace (bit k = kernel k). Default =
 *                            the kernels proven byte-exact offline.
 *   R2_NATIVE_JOBS_CHECK=N   runtime self-check: the first 8 calls of each
 *                            kernel and then every Nth (default 4096; 0 = off)
 *                            run lifted on the real state and native on a copy;
 *                            LS + r0/r1/r80..r127 + output registers are
 *                            compared. A mismatch is re-run (lifted and native
 *                            again on copies of the same input); only a repeat-
 *                            able one disables the kernel for the rest of the
 *                            run (logged once; else counted as a race) -- the lifted result
 *                            is kept, so the game never sees the bad output.
 *   R2_NATIVE_JOBS_VERIFY=1  check every call (slow; for test runs).
 *   R2_NATIVE_JOBS_CHECK_ALL=1 check every call, never disable a kernel (the
 *                            lifted result is always kept), and log the first 8
 *                            mismatches / races per kernel in detail: differing
 *                            LS words (offset from $r3, native / lifted / input
 *                            as hex and float), differing registers, MXCSR.
 *   R2_NATIVE_JOBS_DUMP=<dir> with a mismatch: write its input (registers + LS)
 *                            once per kernel for njtest --replay.
 * The float kernels run in the SPU threads' MXCSR mode (RZ, FTZ|DAZ unless
 * SPU_NO_FTZ); a thread in another mode is switched for the whole gated call
 * (native, self-check reference, confirm) and back; logged once with the host
 * thread (its lifted SPU code is affected too: missing spu_thread_fp_init_ext).
 *   R2_NATIVE_JOBS_WATER=0   turns the water kernels (bits 2..4, 8..12) off; =1 adds
 *                            them even if the mask omits them (default: per
 *                            mask = on; [native] line: water-jobs).
 *   R2_NATIVE_JOBS_FILL=1    adds kernel 7 (rawprogB memset) to the mask.
 *   R2_NATIVE_JOBS_DELAY=1   adds kernel 13 (543fe/b50019 delay yield) to the mask.
 *   R2_NATIVE_JOBS_C91A=1    adds kernel 14 (c91a 0x93B0 grid marking) to the mask; 0 removes it.
 *   R2_NATIVE_JOBS_STATS=1   periodic per-kernel counters on stderr.
 *   R2_NATIVE_JOBS_WHY=1     with STATS: FFT-stage decline reasons on the
 *                            stats line (why: nofma / args / table).
 *   R2_NATIVE_JOBS_PROF=1    per-function profiler: times every hooked call
 *                            (native, or the lifted routine when the kernel is
 *                            masked off / declines) with rdtsc
 *                            and how much of it ran while the main thread sat in
 *                            the 0x006B8D3C job wait (its usleep poll was seen
 *                            < 1 ms earlier). Every ~3 s on stderr:
 *                            [native-jobs] prof <name> lifted N x us | native ...
 *                            Self-checks add paired lifted/native timings.
 *   PORT_NATIVE_EDGE_ZLIB=0  forces the zlib kernel off (old switch); =1 adds
 *                            it even if the mask omits it. */
#ifndef R2_NATIVE_JOBS_H
#define R2_NATIVE_JOBS_H

#include "spu_context.h"   /* u128 */
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    R2NJ_K_DD413_XFORM4 = 0,
    R2NJ_K_EDGE_ZLIB,
    R2NJ_K_7DB0_GRAD,
    R2NJ_K_7DB0_UPBLEND,
    R2NJ_K_4154_PHASOR,
    R2NJ_K_DD413_CULL,       /* dd413 0x42E0 */
    R2NJ_K_029D_MEMCPY,      /* 029d48175a74 (img 203) 0x1DF90 memcpy */
    R2NJ_K_RAWB_MEMSET,      /* rawprogB 0x13AE8: memset body + tail (r2_native_fill.c; R2_NATIVE_JOBS_FILL=1) */
    R2NJ_K_4154_FFT_COL = 8, /* 4154 0x4D88: ocean FFT column stage */
    R2NJ_K_4154_FFT_ROW,     /* 4154 0x4430: ocean FFT row stage */
    R2NJ_K_4154_FFT_ROW0,    /* 4154 0x4030: row stage of the other 0x9F70 path */
    R2NJ_K_4154_FFT_COL0,    /* 4154 0x47B0: column stage of the other 0x9F70 path */
    R2NJ_K_4154_COMPACT,     /* 4154 0x9CBC: in-place even-word compaction loop in 0x9A88 */
    R2NJ_K_DELAY_48F0,       /* 543fe / b50019 0x48F0: busy delay -> yield (r2_native_fill.c; R2_NATIVE_JOBS_DELAY=1) */
    R2NJ_K_C91A_MARK,        /* c91a4ce8a816 (img 225) 0x93B0: grid-cell marking (R2_NATIVE_JOBS_C91A) */
    R2NJ_K_COUNT
};

#define R2NJ_LS_SIZE 0x40000u

int         r2nj_kernel_run(int k, uint8_t* ls, u128* gpr);
const char* r2nj_kernel_name(int k);
uint32_t    r2nj_kernel_entry(int k);
uint64_t    r2nj_kernel_outregs(int k);
int         r2nj_fft_decline_reason(int k, const u128* gpr);
/* r2nj_kernel_run calls that found the thread's MXCSR outside the SPU mode
 * (and ran the kernel in it); g_r2nj_fp_seen = the first such MXCSR */
extern volatile uint32_t g_r2nj_fp_fixups, g_r2nj_fp_seen;
uint32_t    r2nj_fp_want(void);      /* SPU-mode MXCSR bits (of 0xE040) */
extern int  g_r2nj_fp_guard;         /* r2nj_kernel_run switches the mode (default 1) */

/* individual kernels (harness entry points) */
int r2nj_dd413_xform4(uint8_t* ls, u128* gpr);
int r2nj_7db0_grad(uint8_t* ls, u128* gpr);
int r2nj_7db0_upblend(uint8_t* ls, u128* gpr);
int r2nj_4154_phasor(uint8_t* ls, u128* gpr);
int r2nj_dd413_cull(uint8_t* ls, u128* gpr);
int r2nj_029d_memcpy(uint8_t* ls, u128* gpr);
int r2nj_rawb_memset(uint8_t* ls, u128* gpr);   /* r2_native_fill.c */
int r2nj_delay_48f0(uint8_t* ls, u128* gpr);    /* r2_native_fill.c */
int r2nj_4154_fft_4d88(uint8_t* ls, u128* gpr);
int r2nj_4154_fft_4430(uint8_t* ls, u128* gpr);
int r2nj_4154_fft_4030(uint8_t* ls, u128* gpr);
int r2nj_4154_fft_47b0(uint8_t* ls, u128* gpr);
int r2nj_c91a_mark(uint8_t* ls, u128* gpr);
/* 4154 0x9CBC compaction: LS word base + 4i = word base + 8i for
 * i = 0 .. k-1, k = (end - base) / 8 - 1 (the lifted loop then runs its
 * last iteration itself). Returns k, or 0 = declined (nothing written). */
uint32_t r2nj_4154_compact_ls(uint8_t* ls, uint32_t base, uint32_t end);
/* hook in the lifted 0x9A88 just before the 0x9CBC loop (gate + self-check) */
uint32_t r2nj_4154_compact(spu_context* ctx, uint32_t base, uint32_t end);
/* Gate called from the hook line at the top of each lifted target function
 * (tools/hooks/spu/r2_jobmod_dd413431e518_e1970.json, r2_spuelf0.json).
 * 1 = handled (the hook does SPU_RET). */
int r2nj_gate(spu_context* ctx, int k, void (*lifted)(spu_context*));

/* Kernels that can run native after the switches (and build) are applied
 * (bit k = kernel k; 0 when R2_NATIVE_JOBS=0). Reads the switches once. */
uint32_t r2nj_effective_mask(void);
/* 1 = kernel k can run native (r2nj_effective_mask bit k); R3: r3nj_kernel_active. */
int      r2nj_kernel_active(int k);

#ifdef __cplusplus
}
#endif
#endif
