/*
 * R2_NATIVE_EMIT (NATIVE_RE §9.8 item 2e): the per-guest-draw description records of the bucket 2/4 tie pre-pass
 * (0066B024) that project/r2_native.cpp computes from the game's own data at the record-run callback, handed to the
 * RSX side (VKR2Native.cpp) which draws them natively into the shadow-mode oracle's private targets.
 * Plain C, shared by the port (PPU thread) and the RSX thread; no Vulkan / RPCS3 dependency.
 */
#pragma once
#include <stdint.h>

enum {
    R2NV_D_DEFERRED = 1u << 0,   /* 00664B54 deferred-patch draw: the index range is unknown at the callback */
    R2NV_D_HAS1690  = 1u << 1,
    R2NV_D_HAS181C  = 1u << 2,   /* r181c / r1820 valid (written by this draw or an earlier one of the run) */
    R2NV_D_HAS1834  = 1u << 3,
    R2NV_D_HAS183C  = 1u << 4,
    R2NV_D_UNP      = 1u << 5,   /* unpredicted state (08E4 from the FP ring, 1A00-1BFF, 1840-185C) may change at this draw */
    R2NV_D_REP      = 1u << 6,   /* the draw closes a report (rep valid) */
    R2NV_D_CLR      = 1u << 7,   /* the draw opens a report (zpass clear) */
    R2NV_D_COVF     = 1u << 8,   /* more constants than R2NV_MAX_C: cid/cv incomplete */
};

enum { R2NV_MAX_C = 64 };

struct r2nv_ndraw {
    uint32_t flags;
    uint32_t r1738, r1690, r181c, r1820, r1834, r183c, rep;
    uint32_t first;              /* DRAW_INDEX_ARRAY first index (24 bits, as the 0x1824 words carry it) */
    uint32_t count;              /* indices (the words split it into 256-index chunks: first + c, contiguous) */
    uint32_t nc;                 /* transform constants the callback writes for this draw */
    uint16_t cid[R2NV_MAX_C];
    uint32_t cv[R2NV_MAX_C][4];  /* raw f32 bits, the order the guest stores them (host u32 values) */
};

#ifdef __cplusplus
extern "C" {
#endif
/* VKR2Native.cpp: queue one run's records for the RSX thread, keyed by its FIFO-diff callback seq (only called with
   R2_NATIVE=shadow and R2_NATIVE_EMIT=1, in capture frames). n == 0 is valid (gate closed). */
void r2nv_push_run(uint32_t seq, const struct r2nv_ndraw* d, uint32_t n);
#ifdef __cplusplus
}
#endif
