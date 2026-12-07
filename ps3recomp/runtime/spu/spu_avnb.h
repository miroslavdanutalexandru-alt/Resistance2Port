/*
 * ps3recomp - SPU DMA side of RSX_AV_NEIGHBOUR_LAZY (rpcs3 Emu/RSX/port_avnb.h).
 *
 * With RSX_AV_NEIGHBOUR_SKIP=0 (accurate), an SPU DMA touching a page that a
 * render target only shares (its first or last page) faults and reads the
 * whole surface back from the GPU (R3 ADS: SPU job 422 at 0xC25A8800, the
 * byte after the 480x352 surface 0xC2503800, 3-15 ms per fault). The RSX side
 * records such pages in g_avnb_hint. A GET / PUT touching a recorded page asks
 * g_avnb_access first: it copies through the unprotected view, under the
 * texture cache lock, only when no cached surface / texture / ZCULL page owns
 * the bytes moved, else it returns 0 and the DMA takes the normal (faulting,
 * accurate) path. Both NULL until the RSX thread sets them (lazy path on).
 */
#ifndef SPU_AVNB_H
#define SPU_AVNB_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#if defined(_MSC_VER)
__declspec(selectany) volatile uint32_t* volatile g_avnb_hint = 0;
__declspec(selectany) int (*volatile g_avnb_access)(uint32_t ea, void* host, uint32_t size, int mode) = 0;
#else
__attribute__((weak)) volatile uint32_t* volatile g_avnb_hint = 0;
__attribute__((weak)) int (*volatile g_avnb_access)(uint32_t ea, void* host, uint32_t size, int mode) = 0;
#endif

/* Same slot hash as avnb::slot (port_avnb.h): the table holds page + 1. */
static inline uint32_t spu_avnb_slot(uint32_t page) { return (page * 0x9E3779B1u) >> 24; }

static inline int spu_avnb_hit(uint32_t ea, uint32_t n)
{
    volatile uint32_t* t = g_avnb_hint;
    if (!t || !n) return 0;
    const uint32_t last = (uint32_t)(((uint64_t)ea + n - 1) >> 12);
    for (uint32_t p = ea >> 12;; p++) {
        if (t[spu_avnb_slot(p)] == p + 1) return 1;
        if (p >= last) return 0;
    }
}

/* 1 = moved through the unprotected view (no fault); 0 = do the normal copy.
 * is_write: guest memory <- host (PUT), else host <- guest memory (GET). */
static inline int spu_avnb_copy(uint32_t ea, void* host, uint32_t n, int is_write)
{
    if (!spu_avnb_hit(ea, n)) return 0;
    int (*f)(uint32_t, void*, uint32_t, int) = g_avnb_access;
    return f && f(ea, host, n, is_write ? 2 : 1);
}

#ifdef __cplusplus
}
#endif

#endif /* SPU_AVNB_H */
