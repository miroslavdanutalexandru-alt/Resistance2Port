/*
 * ps3recomp - frame hitch logger (PORT_HITCH_LOG=1 turns it on; default off, a diagnostic).
 *
 * Hot paths (game, RSX, render, mixer threads) add the time they spent in a few
 * known-blocking places to per-category accumulators: one rdtsc pair and one
 * interlocked add, no lock, no I/O. Once per game frame the frame limiter
 * (project/stubs.cpp, r2_frame_period) calls port_hitch_frame(), which takes the
 * accumulators and prints a single [hitch] line for a frame over PORT_HITCH_MS
 * (default 25 ms, raised to 1.5x the last 5 s p50 unless PORT_HITCH_ADAPT=0; at most
 * PORT_HITCH_LINES=10 lines per 5 s) and a [hitch] 5 s summary (p50 / p99 / max frame time).
 * With it a [spike] line (PORT_SPIKE_LOG=0 off) lists every timed contributor of
 * that frame largest first (GPU busy from RSX_GPU_TIME timestamps, the top 3 guest
 * wait sites, SPU job lane time, RSX readbacks / blits / texture uploads / shader
 * compiles ...), the event counts (draws, submits, forced ZCULL submits, ads-rb
 * kicks, same-slot texture re-uploads) and the top SPU job images. Shares the
 * [hitch] per-frame line cap (PORT_HITCH_LINES, default 10 per 5 s).
 *
 * Header-only (selectany state) so C runtime libs, the RPCS3 RSX library and the
 * port all share one copy without a link dependency. The reporting half is
 * compiled where PORT_HITCH_IMPLEMENTATION is defined (stubs.cpp).
 */
#ifndef PORT_HITCH_H
#define PORT_HITCH_H
#include <stdint.h>
#include <stdlib.h>
#include <intrin.h>

#ifdef __cplusplus
extern "C" {
#endif

enum port_hitch_cat {
    PH_LIMIT = 0,   /* main thread: frame limiter wait (stubs.cpp)                       */
    PH_TICK,        /* main thread: per-frame PC extras (overlay, benchmark, Reflex sleep) */
    PH_SYNC,        /* main thread: blocking lv2 waits (event queue/flag, semaphore, cond) */
    PH_PAD,         /* game thread: cellPadGetData                                         */
    PH_RSX,         /* rsx::thread: longest flip-to-flip interval (max, not a sum)         */
    PH_PRESENT,     /* rsx::thread: present_frame (DLSS, overlays, submit, vkQueuePresent) */
    PH_ACQUIRE,     /* rsx::thread: vkAcquireNextImageKHR                                  */
    PH_GPUWAIT,     /* rsx::thread: waits for an older frame's command buffer (GPU bound)  */
    PH_DLSS,        /* rsx::thread: r2aa_on_flip (upscaler dispatch)                       */
    PH_PIPE,        /* render thread: pipeline / shader compile stalls (VKR2Pipe)          */
    PH_TEX,         /* rsx::thread: texture uploads (incl. texture-pack hashing)           */
    PH_AUDIO,       /* mixer thread: late guest block wait                                 */
    PH_PRESENT_IV,  /* rsx::thread: longest present-to-present interval (max, not a sum)   */
    PH_FIFOIDLE,    /* rsx::thread: FIFO empty, waiting for the PPU to put commands         */
    PH_LABEL,       /* rsx::thread: NV406E semaphore acquire waits (label not yet released) */
    PH_ZCULL,       /* rsx::thread: ZCULL / occlusion report reads waiting for the GPU      */
    PH_HARDSYNC,    /* rsx::thread: flush_command_queue(hard_sync) (submit + GPU idle)      */
    PH_SUBMIT,      /* rsx::thread: command buffer submits (vkQueueSubmit)                  */
    PH_RSXLIMIT,    /* rsx::thread: RPCS3 flip frame limiter sleep                          */
    PH_RING,        /* PPU (any thread): command ring wrap, waiting for the RSX to drain it */
    PH_AVFLUSH,     /* PPU / SPU (any thread): fault on a GPU-written surface, RSX readback */
    PH_MAINRSX,     /* frame-loop thread's share of PH_RING + PH_AVFLUSH (not "game" time)  */
    /* [spike] contributors (R2 perf 2026-11-15; listed only on the >PORT_HITCH_MS line) */
    PH_GPU,         /* GPU: primary command buffer execution time (RSX_GPU_TIME timestamps)  */
    PH_READBACK,    /* rsx::thread: texture-cache flush / ads-rb readback waits              */
    PH_BLIT,        /* rsx::thread: blit engine (image copies / scaling)                     */
    PH_DRAW,        /* rsx::thread: draw calls (count only)                                  */
    PH_ZFORCE,      /* rsx::thread: forced ZCULL submits (idle / crit flush; count only)     */
    PH_ADSKICK,     /* rsx::thread: ads-rb early readback copies kicked (count only)         */
    PH_REUPLOAD,    /* rsx::thread: texture re-uploads, same address and size (count only)   */
    PH_GPURAW,      /* GPU: per-command-buffer begin->end sum, overlaps counted twice (RSX_GPU_TIME_UNION evidence) */
    PH_RPASS,       /* rsx/offloader: vkCmdBeginRenderPass calls (count only)                 */
    PH_BARRIER,     /* rsx/offloader: vkCmdPipelineBarrier calls from vk::insert_*_barrier (count only) */
    PH_INSTDRAW,    /* rsx::thread: draw clauses issued as one hardware-instanced draw (count only) */
    PH_DSDIRECT,    /* rsx/offloader: scaled depth/stencil copies as one NEAREST blit (RSX_DEPTH_BLIT_DIRECT; count only) */
    PH_DSCARRIER,   /* rsx/offloader: scaled depth/stencil copies through the typeless colour carrier (count only) */
    /* why each command buffer was submitted (g_port_submit_why, counted in close_and_submit; count only) */
    PH_SW_OTHER, PH_SW_BINDDMA, PH_SW_AV, PH_SW_ZHINT, PH_SW_ZHARD, PH_SW_BLIT, PH_SW_LABEL, PH_SW_ADS, PH_SW_PRESENT, PH_SW_HARD,
    PH_COUNT
};

#define PORT_HITCH_LR_SLOTS 6
#define PORT_HITCH_JOB_IMGS 1024

typedef struct port_hitch_state {
    volatile int64_t acc[PH_COUNT];   /* TSC ticks since the last frame                 */
    volatile int64_t mx[PH_COUNT];    /* longest single event since the last frame      */
    volatile long    cnt[PH_COUNT];   /* events since the last frame                    */
    volatile double  tsc_per_ns;      /* calibrated by port_hitch_frame (0: not yet)    */
    volatile unsigned long main_tid;  /* host thread id of the game's frame loop        */
    volatile int     off;             /* PORT_HITCH_LOG=0                               */
    /* main thread only: guest waits (usleep / lwmutex / lwcond) by guest call site, QPC ticks */
    uint32_t         lr[PORT_HITCH_LR_SLOTS];
    int64_t          lr_qpc[PORT_HITCH_LR_SLOTS];
    /* [spike]: SPU job wall time by job image id (spu_drain.c [spu-jobs]), QPC ticks + runs since the last frame */
    volatile int64_t job_qpc[PORT_HITCH_JOB_IMGS];
    volatile long    job_runs[PORT_HITCH_JOB_IMGS];
} port_hitch_state;

#ifdef __cplusplus
__declspec(selectany) port_hitch_state g_port_hitch = {};
#else
__declspec(selectany) port_hitch_state g_port_hitch = { { 0 } };
#endif

/* Optional job-image classifier set by the game project (R2: main.cpp): a short class name
 * ("phys", "pcf", "water", ...) for an SPU job image id, or NULL. Tags the [spike] and
 * [spu-jobs] job lists and sums [spike] SPU time per class (PORT_SPU_JOB_TAGS=0 off). */
typedef const char* (*port_hitch_job_tag_fn)(int img);
__declspec(selectany) port_hitch_job_tag_fn g_port_hitch_job_tag = 0;
static __inline const char* port_hitch_job_tag(int img)
{
    const port_hitch_job_tag_fn f = g_port_hitch_job_tag;
    const char* t = f ? f(img) : 0;
    return t ? t : "";
}

/* Optional guest wait-site namer set by the game project (R2: main.cpp): "class:name" for a frame-loop
 * guest call site ("rsx:occlusion-report", "spu:job-list", ...), or NULL. Used by the [spike] cause: line
 * and its 5 s tally. */
typedef const char* (*port_hitch_site_fn)(uint32_t lr);
__declspec(selectany) port_hitch_site_fn g_port_hitch_site_name = 0;

/* [spike] cause: the longest single SPU job since the last frame (racy max, diagnostics only). Separate from
 * g_port_hitch so the shared state's layout does not change. */
typedef struct port_hitch_jobmax_state { volatile int64_t qpc; volatile long img; } port_hitch_jobmax_state;
#ifdef __cplusplus
__declspec(selectany) port_hitch_jobmax_state g_port_hitch_jobmax = {};
#else
__declspec(selectany) port_hitch_jobmax_state g_port_hitch_jobmax = { 0 };
#endif

/* [spike] tex-upload split: where the time of the texture uploads (VKTexture.cpp upload_image, rsx::thread) went
 * since the last frame, in TSC ticks. conv = CPU conversion / guest-memory snapshot into the upload heap (with
 * RSX_TEX_PAR_CONV, the wall time the thread spent dispatching and joining the workers), heap = upload-heap and
 * scratch-buffer allocation (a heap grow syncs DMA and creates a new buffer), mm = applying the queued page
 * protection before the guest read (RSX_GUEST_SRC_MMFLUSH), cs = compute-shader pipelines compiled on first use
 * (deswizzle / byteswap variants), total = the whole upload_image call; rec = total minus the rest (command
 * recording, barriers, layout transitions). mx_* = the split of the longest upload (racy, diagnostics only).
 * cs_mono is never reset (VKCompute.cpp adds every compute compile; upload_image takes the delta).
 * Separate from g_port_hitch so the shared state's layout does not change. */
typedef struct port_texsplit_state {
    volatile int64_t conv, heap, mm, cs, total, bytes;
    volatile long    n, par, grows;
    volatile int64_t mx_total, mx_conv, mx_heap, mx_mm, mx_cs, mx_bytes;
    volatile int64_t cs_mono;
} port_texsplit_state;
#ifdef __cplusplus
__declspec(selectany) port_texsplit_state g_port_texsplit = {};
#else
__declspec(selectany) port_texsplit_state g_port_texsplit = { 0 };
#endif

static __inline void port_texsplit_add(int64_t conv, int64_t heap, int64_t mm, int64_t cs, int64_t total, int64_t bytes,
                                       int par, int grew)
{
    _InterlockedExchangeAdd64((volatile long long*)&g_port_texsplit.conv, conv);
    _InterlockedExchangeAdd64((volatile long long*)&g_port_texsplit.heap, heap);
    _InterlockedExchangeAdd64((volatile long long*)&g_port_texsplit.mm, mm);
    _InterlockedExchangeAdd64((volatile long long*)&g_port_texsplit.cs, cs);
    _InterlockedExchangeAdd64((volatile long long*)&g_port_texsplit.total, total);
    _InterlockedExchangeAdd64((volatile long long*)&g_port_texsplit.bytes, bytes);
    _InterlockedIncrement(&g_port_texsplit.n);
    if (par) _InterlockedIncrement(&g_port_texsplit.par);
    if (grew) _InterlockedExchangeAdd(&g_port_texsplit.grows, grew);
    if (total > g_port_texsplit.mx_total) {
        g_port_texsplit.mx_conv = conv; g_port_texsplit.mx_heap = heap; g_port_texsplit.mx_mm = mm;
        g_port_texsplit.mx_cs = cs; g_port_texsplit.mx_bytes = bytes; g_port_texsplit.mx_total = total;
    }
}

/* PORT_HITCH_RSX_SPLIT (default off; 1 = rsx::thread flip intervals over 25 ms, <ms> >= 5 = that threshold): a
 * "[hitch] rsx flip" line per long flip-to-flip interval of rsx::thread (the [hitch] line only has its length,
 * rsx-iv): the rsx-cpu split of that interval (PORT_RSX_CPU_PROF, forced to every frame unless set), the thread's
 * CPU time against the wall time (off-cpu = blocked in the kernel / driver, sleeping in a wait, or preempted) and
 * the timed waits of the interval. While on, the timed categories are also added to the never-reset totals below;
 * off, one load and branch per event. At most PORT_HITCH_LINES (10) lines per 5 s. fn is set by port_hitch_frame
 * (stubs.cpp) and called on rsx::thread by port_rcpu_flip. */
typedef struct port_hitch_split_state {
    volatile int     on;
    double           thr_ms;
    volatile int64_t acc[PH_COUNT];
    volatile long    cnt[PH_COUNT];
    void (*volatile fn)(int sampled);
} port_hitch_split_state;

#ifdef __cplusplus
__declspec(selectany) port_hitch_split_state g_port_hsplit = {};
#else
__declspec(selectany) port_hitch_split_state g_port_hsplit = { 0 };
#endif

/* R2_OFFCPU=1 (default off; needs PORT_HITCH_LOG=1): where the frame-loop thread's "game" time goes when it is
 * not running guest code. The [hitch] line's game = frame time minus the waits it already names, and cpu = the
 * thread's own CPU time; on heavy levels game is 30-70 ms with cpu 6-10, and the rest was unnamed. This times,
 * on the frame-loop thread only, every outermost lv2 syscall (by number), every outermost HLE import (by NID) and
 * every guest-memory protection fault (the RSX texture / surface cache write-protects pages; a guest store into
 * one runs the cache's flush inside the fault). Each span is net of the waits [hitch] already counts inside it
 * (counted below), so the "[offcpu]" line adds up against game - cpu; what is left is preemption / page-in /
 * time not inside any span. Single-threaded: written and read on the frame-loop thread only. Off: one load and
 * branch per syscall / HLE call / fault. */
#define PORT_OFFCPU_SC  1024
#define PORT_OFFCPU_HLE 256
typedef struct port_offcpu_hle_slot { uint32_t nid; uint32_t n; int64_t ticks; } port_offcpu_hle_slot;
typedef struct port_offcpu_state {
    volatile int on;
    int          depth;                     /* outermost span only (an HLE handler may run lifted code / syscalls) */
    int64_t      counted;                   /* monotonic: frame-loop ticks [hitch] already names (waits, faults) */
    int64_t      counted_qpc;               /* same, for the QPC-timed guest waits (usleep, lwmutex, lwcond) */
    double       tsc_per_qpc;
    int64_t      sc_ticks[PORT_OFFCPU_SC];
    uint32_t     sc_n[PORT_OFFCPU_SC];
    port_offcpu_hle_slot hle[PORT_OFFCPU_HLE];
    int64_t      flt_ticks, flt_max;
    uint32_t     flt_n;
    /* guest stores by this thread to a line marked in the SPU reservation bitmap (spu_coherency.c s_coh_bitmap):
     * each takes the lock-line lock and walks the holders. The marks are sticky (never cleared), so most of
     * these may notify nobody: live = the ones that really took an SPU's reservation. */
    uint32_t     coh_n, coh_live;
    int64_t      coh_ticks, coh_lock_ticks;
    void (*coh_stats)(uint32_t* marked_lines, uint32_t* holders, uint32_t* live_resv);   /* set by spu_coherency.c */
    const char* (*hle_name)(uint32_t nid);  /* set by ppu_hle.cpp; NID -> import name */
} port_offcpu_state;
#ifdef __cplusplus
__declspec(selectany) port_offcpu_state g_port_offcpu = {};
#else
__declspec(selectany) port_offcpu_state g_port_offcpu = { 0 };
#endif

typedef struct port_offcpu_span { uint64_t t0; int64_t c0, q0; int live; } port_offcpu_span;

static __inline uint64_t port_hitch_t0(void) { return __rdtsc(); }

static __inline int port_offcpu_main(void)
{
#if defined(_M_X64) || defined(__x86_64__)
    return g_port_hitch.main_tid && __readgsdword(0x48) == g_port_hitch.main_tid;
#else
    return 0;
#endif
}

static __inline void port_hitch_add_ticks(int cat, int64_t d)
{
    if (d <= 0 || g_port_hitch.off) return;
    if (g_port_offcpu.on && (cat == PH_LIMIT || cat == PH_TICK || cat == PH_SYNC || cat == PH_PAD || cat == PH_MAINRSX)
        && port_offcpu_main())
        g_port_offcpu.counted += d;
    _InterlockedExchangeAdd64((volatile long long*)&g_port_hitch.acc[cat], d);
    _InterlockedIncrement(&g_port_hitch.cnt[cat]);
    if (g_port_hsplit.on) {
        _InterlockedExchangeAdd64((volatile long long*)&g_port_hsplit.acc[cat], d);
        _InterlockedIncrement(&g_port_hsplit.cnt[cat]);
    }
    if (d > g_port_hitch.mx[cat]) g_port_hitch.mx[cat] = d;   /* racy max: diagnostics only */
}

/* PORT_HITCH_LOG=1 turns the logger on (default off). The game's main sets g_port_hitch.off from it before any
 * thread starts, so while it is off the timed sites below cost one load and branch after their rdtsc. */
static __inline int port_hitch_env_on(void)
{
    const char* e = getenv("PORT_HITCH_LOG");
    return e && *e && *e != '0';
}

/* Time since port_hitch_t0() into a category. */
static __inline void port_hitch_end(int cat, uint64_t t0)
{
    if (g_port_hitch.off) return;   /* PORT_HITCH_LOG unset: no second rdtsc */
    port_hitch_add_ticks(cat, (int64_t)(__rdtsc() - t0));
}

/* A wait polled in steps (e.g. the RSX semaphore acquire loop): call once per
 * poll iteration; the gaps between calls under 0.5 ms are summed, and a longer
 * gap starts a new wait (the event count). */
static __inline void port_hitch_poll_step(int cat, uint64_t* last)
{
    if (g_port_hitch.off) return;
    const uint64_t now = __rdtsc();
    const double k = g_port_hitch.tsc_per_ns;
    const int64_t d = (int64_t)(now - *last);
    *last = now;
    if (k > 0.0 && d > 0 && (double)d < k * 5e5) {
        _InterlockedExchangeAdd64((volatile long long*)&g_port_hitch.acc[cat], d);
        if (d > g_port_hitch.mx[cat]) g_port_hitch.mx[cat] = d;
        if (g_port_hsplit.on) _InterlockedExchangeAdd64((volatile long long*)&g_port_hsplit.acc[cat], d);
    } else {
        _InterlockedIncrement(&g_port_hitch.cnt[cat]);
        if (g_port_hsplit.on) _InterlockedIncrement(&g_port_hsplit.cnt[cat]);
    }
}

static __inline void port_hitch_add_ns(int cat, uint64_t ns)
{
    const double k = g_port_hitch.tsc_per_ns;
    port_hitch_add_ticks(cat, (int64_t)((double)ns * (k > 0.0 ? k : 3.0)));
}

/* Longest-interval categories (PH_RSX): keeps the max only. */
static __inline void port_hitch_max_ticks(int cat, int64_t d)
{
    if (g_port_hitch.off) return;
    if (d > g_port_hitch.mx[cat]) g_port_hitch.mx[cat] = d;
    _InterlockedIncrement(&g_port_hitch.cnt[cat]);
}

/* Count-only [spike] categories (PH_DRAW, PH_ZFORCE, ...). */
static __inline void port_hitch_count(int cat, long n)
{
    if (n > 0 && !g_port_hitch.off) _InterlockedExchangeAdd(&g_port_hitch.cnt[cat], n);
}

/* One finished SPU job: its image id and wall time in QPC ticks (spu_drain.c). */
static __inline void port_hitch_spu_job(int img, int64_t qpc)
{
    if (g_port_hitch.off || qpc <= 0) return;
    if (img < 0 || img >= PORT_HITCH_JOB_IMGS) img = 0;
    _InterlockedExchangeAdd64((volatile long long*)&g_port_hitch.job_qpc[img], qpc);
    _InterlockedIncrement(&g_port_hitch.job_runs[img]);
    if (qpc > g_port_hitch_jobmax.qpc) { g_port_hitch_jobmax.qpc = qpc; g_port_hitch_jobmax.img = img; }
}

/* 1 on the game's frame-loop thread (set by port_hitch_frame). */
static __inline int port_hitch_on_main(void)
{
#if defined(_M_X64) || defined(__x86_64__)
    return g_port_hitch.main_tid && __readgsdword(0x48) == g_port_hitch.main_tid;   /* TEB ClientId.UniqueThread */
#else
    return 0;
#endif
}

/* A guest thread blocked inside an HLE call until the RSX catches up (ring wrap,
 * surface readback). These are not guest usleeps, so without this the frame
 * loop's share read as "game" (PPU) time in the [hitch] line. */
static __inline void port_hitch_end_ppu_rsx(int cat, uint64_t t0)
{
    if (g_port_hitch.off) return;
    const int64_t d = (int64_t)(__rdtsc() - t0);
    port_hitch_add_ticks(cat, d);
    if (port_hitch_on_main()) port_hitch_add_ticks(PH_MAINRSX, d);
}

/* A guest wait on the frame-loop thread (sys_timer usleep, lwmutex, lwcond): its
 * guest call site and QPC ticks, so a [hitch] line names what the game waited on.
 * Written and read on the main thread only (no atomics). */
static __inline void port_hitch_guest_wait(uint32_t lr, int64_t qpc)
{
    int i, lo = 0;
    if (g_port_hitch.off || !port_hitch_on_main()) return;
    if (g_port_offcpu.on) g_port_offcpu.counted_qpc += qpc;
    for (i = 0; i < PORT_HITCH_LR_SLOTS; i++) {
        if (g_port_hitch.lr[i] == lr) { g_port_hitch.lr_qpc[i] += qpc; return; }
        if (g_port_hitch.lr_qpc[i] < g_port_hitch.lr_qpc[lo]) lo = i;
    }
    if (g_port_hitch.lr_qpc[lo] <= qpc) { g_port_hitch.lr[lo] = lr; g_port_hitch.lr_qpc[lo] = qpc; }
}

/* R2_OFFCPU spans (see port_offcpu_state). enter/leave pair per syscall / HLE import; only the outermost span
 * on the frame-loop thread is timed, net of the named waits and faults inside it. */
static __inline void port_offcpu_enter(port_offcpu_span* s)
{
    s->live = 0;
    if (!g_port_offcpu.on || !port_hitch_on_main()) return;
    s->live = g_port_offcpu.depth++ == 0 ? 1 : 2;
    if (s->live == 1) { s->c0 = g_port_offcpu.counted; s->q0 = g_port_offcpu.counted_qpc; s->t0 = __rdtsc(); }
}
static __inline int64_t port_offcpu_close(port_offcpu_span* s)
{
    if (!s->live) return -1;
    g_port_offcpu.depth--;
    if (s->live != 1) return -1;
    const double d = (double)(int64_t)(__rdtsc() - s->t0) - (double)(g_port_offcpu.counted - s->c0)
                   - (double)(g_port_offcpu.counted_qpc - s->q0) * g_port_offcpu.tsc_per_qpc;
    return d > 0.0 ? (int64_t)d : 0;
}
static __inline void port_offcpu_leave_sc(port_offcpu_span* s, uint32_t num)
{
    const int64_t d = port_offcpu_close(s);
    if (d < 0) return;
    if (num >= PORT_OFFCPU_SC) num = PORT_OFFCPU_SC - 1;
    g_port_offcpu.sc_ticks[num] += d; g_port_offcpu.sc_n[num]++;
}
static __inline void port_offcpu_leave_hle(port_offcpu_span* s, uint32_t nid)
{
    unsigned i, k;
    const int64_t d = port_offcpu_close(s);
    if (d < 0) return;
    i = (nid * 2654435761u) >> 24;
    for (k = 0; k < PORT_OFFCPU_HLE; k++, i = (i + 1) & (PORT_OFFCPU_HLE - 1)) {
        port_offcpu_hle_slot* e = &g_port_offcpu.hle[i];
        if (e->n && e->nid != nid) continue;
        e->nid = nid; e->ticks += d; e->n++;
        return;
    }
}
/* A guest-memory protection fault handled on this thread, its handler time in QPC ticks (project/main.cpp VEH). */
static __inline void port_offcpu_fault_qpc(int64_t qpc)
{
    int64_t t;
    if (!g_port_offcpu.on || qpc <= 0 || !port_hitch_on_main()) return;
    t = (int64_t)((double)qpc * g_port_offcpu.tsc_per_qpc);
    g_port_offcpu.counted_qpc += qpc;
    g_port_offcpu.flt_ticks += t; g_port_offcpu.flt_n++;
    if (t > g_port_offcpu.flt_max) g_port_offcpu.flt_max = t;
}
/* Coherent store timing: t0 = port_offcpu_coh_t0() before the lock (0 = not timed), tl = rdtsc after it is held,
 * lr0 = g_spu_lr_raise read under the lock before the notify (the notify bumps it once per reservation taken). */
static __inline uint64_t port_offcpu_coh_t0(void)
{
    return (g_port_offcpu.on && port_hitch_on_main()) ? __rdtsc() : 0;
}
static __inline void port_offcpu_coh_end(uint64_t t0, uint64_t tl, int live)
{
    if (!t0) return;
    const uint64_t t1 = __rdtsc();
    g_port_offcpu.coh_n++;
    if (live) g_port_offcpu.coh_live++;
    g_port_offcpu.coh_ticks += (int64_t)(t1 - t0);
    if (tl) g_port_offcpu.coh_lock_ticks += (int64_t)(tl - t0);
}

/* ------------------------------------------------------------------------- */
/* rsx::thread CPU time by category (PORT_RSX_CPU_PROF, default off; 1 = every frame;
 * N = 1 in N; needs PORT_HITCH_LOG=1).
 * Exclusive time: the thread is always in exactly one category. Scopes (port_rcpu_scope) switch the current one
 * and restore the previous on exit; everything outside a scope is RC_FIFO (command decode / method handlers,
 * which also holds the FIFO-empty and semaphore-acquire waits: the summary subtracts PH_FIFOIDLE and PH_LABEL
 * from it). One rdtsc and two plain adds per switch, written by rsx::thread only (other threads fail the thread
 * id check and return at once); the frame loop reads the 64-bit accumulators without a lock every 5 s. */
enum port_rcpu_cat {
    RC_FIFO = 0,  /* decode, method handlers, idle and label waits (outside every scope)            */
    RC_STATE,     /* draw begin/end bookkeeping, program env + constants, descriptors, dynamic state  */
    RC_SHADER,    /* VP/FP resolve + pipeline lookup                                                 */
    RC_VERTEX,    /* vertex / index upload and vertex layout (vertex_cache)                          */
    RC_TEXTURE,   /* texture cache lookups, uploads, sampler setup, view binding                     */
    RC_SURFACE,   /* surface cache: framebuffer bind / memory locks                                  */
    RC_DRAW,      /* draw command recording                                                          */
    RC_ZCULL,     /* ZCULL / occlusion report handling (incl. waits for results)                     */
    RC_SUBMIT,    /* flush_command_queue: close + submit the command buffer (incl. hard-sync waits)   */
    RC_READBACK,  /* texture-cache flush / ads-rb readback waits                                     */
    RC_PRESENT,   /* flip: present, DLSS/AA, overlays, frame limiter                                 */
    RC_BLIT,      /* blit engine                                                                     */
    RC_COUNT
};

typedef struct port_rcpu_state {
    volatile unsigned long tid;       /* rsx::thread id; 0 = profiler off / not bound */
    volatile unsigned long atid;      /* tid while the current frame is sampled, else 0 (port_rcpu_flip) */
    uint32_t         every;           /* sample 1 frame in every (PORT_RSX_CPU_PROF, default off)        */
    volatile uint32_t flips, flips_sampled; /* flip_command calls; flip intervals that were sampled  */
    int              cur;
    uint64_t         last;
    volatile int64_t acc[RC_COUNT];   /* TSC ticks, monotonic (the reader takes differences) */
} port_rcpu_state;

#ifdef __cplusplus
__declspec(selectany) port_rcpu_state g_port_rcpu = {};
#else
__declspec(selectany) port_rcpu_state g_port_rcpu = { 0 };
#endif

/* PORT_HITCH_RSX_SPLIT method split (on with the split, PORT_HITCH_RSX_METH=0 off): rsx::thread decode self time
 * (RC_FIFO; nested scopes such as state/texture/submit excluded) per FIFO method register
 * and per housekeeping pass, reset at every flip. A long flip's "[hitch] rsx flip" line is followed by a
 * "[hitch] rsx decode" line naming the top methods. Two rdtsc per method while on; off, one load and branch.
 * Written and read on rsx::thread only. */
#define PORT_RMETH_HK_LIGHT 0x4000
#define PORT_RMETH_HK_FULL  0x4001
#define PORT_RMETH_HK_IDLE  0x4002   /* both passes while the FIFO is idle: inside fifo-idle, not decode */
#define PORT_RMETH_KEYS     0x4003
typedef struct port_rcpu_meth_state {
    int      on;
    uint32_t nt;
    int64_t  t[PORT_RMETH_KEYS];
    uint32_t n[PORT_RMETH_KEYS];
    uint16_t touched[PORT_RMETH_KEYS];
} port_rcpu_meth_state;

#ifdef __cplusplus
__declspec(selectany) port_rcpu_meth_state g_port_rmeth = {};
#else
__declspec(selectany) port_rcpu_meth_state g_port_rmeth = { 0 };
#endif

/* PORT_HITCH_RSX_METH: NV0039_BUFFER_NOTIFY (0x2328, the memory-to-memory copy) by phase (nv0039.cpp), in rsx::thread wall
 * ticks (nested profiler scopes such as a zcull wait or a fault's GPU readback included). Printed after the method line
 * of a long flip and reset with it. rsx::thread only. */
enum { PORT_NV39_PRE = 0, PORT_NV39_INVAL, PORT_NV39_MM, PORT_NV39_COPY, PORT_NV39_WBAR, PORT_NV39_PHASES };
typedef struct port_rnv39_state {
    int64_t  t[PORT_NV39_PHASES];
    int64_t  copy_max;      /* slowest single copy */
    int64_t  fault_t;       /* rsx::thread time in the access-violation hook during the copies */
    uint64_t bytes;         /* bytes written */
    uint32_t n, n_local, n_overlap, n_faulted, faults, inval_pages;
} port_rnv39_state;

#ifdef __cplusplus
__declspec(selectany) port_rnv39_state g_port_rnv39 = {};
#else
__declspec(selectany) port_rnv39_state g_port_rnv39 = { 0 };
#endif

/* Command buffer submits on rsx::thread, never reset (the per-frame PH_SUBMIT count is reset by the frame thread):
 * rsx::thread compares it before/after a ZCULL hint for the [spike] zcull-forced count. */
__declspec(selectany) volatile uint64_t g_port_rsx_submit_serial = 0;

/* [spike] submit reasons: a flush site stores its PH_SW_* here before flush_command_queue; the submit counts it
 * and resets it to PH_SW_OTHER. rsx::thread only (a stale value from another thread only mislabels one submit). */
__declspec(selectany) volatile long g_port_submit_why = PH_SW_OTHER;
static __inline void port_submit_counted(void)
{
    const long w = g_port_submit_why;
    g_port_submit_why = PH_SW_OTHER;
    port_hitch_count((w >= PH_SW_OTHER && w <= PH_SW_HARD) ? (int)w : PH_SW_OTHER, 1);
}

/* Called once on rsx::thread before its FIFO loop. */
static __inline void port_rcpu_bind(void)
{
#if defined(_M_X64) || defined(__x86_64__)
    const char* e = getenv("PORT_RSX_CPU_PROF");
    const char* h = getenv("PORT_HITCH_LOG");
    if ((e && *e == '0') || !(h && *h && *h != '0')) return;
    /* unset: off (diagnostic; 1 = every frame, N >= 2: 1 in N; two rdtsc per scope cost ~0.4 ms per sampled frame
     * at 2400 draws). PORT_HITCH_RSX_SPLIT also turns it on (every frame unless this is set). */
    const char* sp = getenv("PORT_HITCH_RSX_SPLIT");
    const int split = sp && *sp && *sp != '0';
    if (!split && !(e && *e >= '1' && *e <= '9')) return;
    if (split) {
        const double v = atof(sp);
        g_port_hsplit.thr_ms = v >= 5.0 ? v : 25.0;
        g_port_hsplit.on = 1;
        const char* m = getenv("PORT_HITCH_RSX_METH");
        g_port_rmeth.on = !(m && *m == '0');
    }
    const int ev = e && *e >= '1' && *e <= '9' ? atoi(e) : split ? 1 : 8;
    g_port_rcpu.every = ev < 1 ? 1u : (uint32_t)ev;
    g_port_rcpu.cur = RC_FIFO;
    g_port_rcpu.last = __rdtsc();
    g_port_rcpu.tid = __readgsdword(0x48);
    g_port_rcpu.atid = g_port_rcpu.every <= 1 ? g_port_rcpu.tid : 0;
#endif
}

/* Switch to cat; returns the previous category for port_rcpu_leave, or -1 (not rsx::thread / off). */
static __inline int port_rcpu_enter(int cat)
{
#if defined(_M_X64) || defined(__x86_64__)
    if (__readgsdword(0x48) != g_port_rcpu.atid) return -1;
    const uint64_t now = __rdtsc();
    const int prev = g_port_rcpu.cur;
    g_port_rcpu.acc[prev] += (int64_t)(now - g_port_rcpu.last);
    g_port_rcpu.last = now;
    g_port_rcpu.cur = cat;
    return prev;
#else
    (void)cat; return -1;
#endif
}

static __inline void port_rcpu_leave(int prev)
{
    if (prev < 0 || !g_port_rcpu.atid) return;   /* sampling stopped inside the scope: drop it */
    const uint64_t now = __rdtsc();
    g_port_rcpu.acc[g_port_rcpu.cur] += (int64_t)(now - g_port_rcpu.last);
    g_port_rcpu.last = now;
    g_port_rcpu.cur = prev;
}

/* Accrue the open interval now (idle loops on rsx::thread): a long wait (pause, alt-tab) is counted in the frames it
 * spans, so the [hitch] summary drops it with the discarded frames instead of adding it to the first frame after it. */
static __inline void port_rcpu_tick(void)
{
#if defined(_M_X64) || defined(__x86_64__)
    if (__readgsdword(0x48) != g_port_rcpu.atid) return;
    const uint64_t now = __rdtsc();
    g_port_rcpu.acc[g_port_rcpu.cur] += (int64_t)(now - g_port_rcpu.last);
    g_port_rcpu.last = now;
#endif
}

/* Decode time so far (RC_FIFO), open interval accrued. */
static __inline int64_t port_rmeth_fifo(void)
{
    port_rcpu_tick();
    return g_port_rcpu.acc[RC_FIFO];
}

/* Around a FIFO method handler / housekeeping pass: begin returns a mark, or -1 (off / not a sampled rsx::thread frame). */
static __inline int64_t port_rmeth_begin(void)
{
#if defined(_M_X64) || defined(__x86_64__)
    if (!g_port_rmeth.on || __readgsdword(0x48) != g_port_rcpu.atid) return -1;
    return port_rmeth_fifo();
#else
    return -1;
#endif
}

static __inline void port_rmeth_end(uint32_t key, int64_t mark)
{
#if defined(_M_X64) || defined(__x86_64__)
    if (mark < 0 || key >= PORT_RMETH_KEYS || __readgsdword(0x48) != g_port_rcpu.atid) return;
    const int64_t d = port_rmeth_fifo() - mark;
    if (g_port_rmeth.n[key]++ == 0 && g_port_rmeth.nt < PORT_RMETH_KEYS) g_port_rmeth.touched[g_port_rmeth.nt++] = (uint16_t)key;
    if (d > 0) g_port_rmeth.t[key] += d;
#else
    (void)key; (void)mark;
#endif
}

/* rsx::thread, at each flip_command before its scope opens (only RC_FIFO is current): starts or stops sampling, so
 * a sampled interval is a whole flip-to-flip frame. The summary scales sampled time by flips / flips_sampled. */
static __inline void port_rcpu_flip(void)
{
#if defined(_M_X64) || defined(__x86_64__)
    if (!g_port_rcpu.tid || __readgsdword(0x48) != g_port_rcpu.tid) return;
    const int was_on = g_port_rcpu.atid != 0;
    if (was_on) g_port_rcpu.flips_sampled = g_port_rcpu.flips_sampled + 1;
    const uint32_t n = g_port_rcpu.flips + 1;
    g_port_rcpu.flips = n;
    if (g_port_hsplit.on) {   /* PORT_HITCH_RSX_SPLIT: report the interval that ends here */
        void (*const f)(int) = g_port_hsplit.fn;
        if (f) {
            if (was_on) {
                const uint64_t t = __rdtsc();
                g_port_rcpu.acc[g_port_rcpu.cur] += (int64_t)(t - g_port_rcpu.last);
                g_port_rcpu.last = t;
            }
            f(was_on);
        }
    }
    const int want = g_port_rcpu.every <= 1 || n % g_port_rcpu.every == 0;
    if (want == was_on) return;
    const uint64_t now = __rdtsc();
    if (was_on) g_port_rcpu.acc[g_port_rcpu.cur] += (int64_t)(now - g_port_rcpu.last);
    g_port_rcpu.cur = RC_FIFO;
    g_port_rcpu.last = now;
    g_port_rcpu.atid = want ? g_port_rcpu.tid : 0;
#endif
}

/* Once per game frame, on the frame-loop thread. target_fps <= 0: uncapped.
 * discard = 1 after a pause / long wait that is not a hitch. */
void port_hitch_frame(double target_fps, int discard);

#ifdef __cplusplus
}

/* rsx::thread CPU category scope (PORT_RSX_CPU_PROF) */
struct port_rcpu_scope
{
    int prev;
    explicit port_rcpu_scope(int cat) : prev(port_rcpu_enter(cat)) {}
    ~port_rcpu_scope() { port_rcpu_leave(prev); }
    port_rcpu_scope(const port_rcpu_scope&) = delete;
    port_rcpu_scope& operator=(const port_rcpu_scope&) = delete;
};
#endif

/* ------------------------------------------------------------------------- */
/* Asynchronous log lines for hot threads (render / RSX / frame loop). A printf
 * + fflush there blocks on the CRT stream lock and the file write: the [pipe]
 * line every 5 s on the render thread cost a ~21 ms present (one [hitch] per 5 s
 * in every run). port_log_async formats into a buffer under a short lock; a
 * writer thread flushes it every 100 ms. PORT_LOG_SYNC=1: write at once. */
#ifdef __cplusplus
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string>
#include <mutex>
#include <thread>
#include <chrono>
#include <condition_variable>
struct port_alog_queue
{
    std::mutex mtx;
    std::condition_variable cv;
    std::string out, err;
    bool started = false;
    int sync = -1;
};
inline port_alog_queue& port_alog_q()
{
    static port_alog_queue* q = new port_alog_queue();   /* never destroyed: the writer outlives static teardown */
    return *q;
}
inline void port_alog_drain()
{
    auto& q = port_alog_q();
    std::string o, e;
    { std::lock_guard<std::mutex> lk(q.mtx); o.swap(q.out); e.swap(q.err); }
    if (!o.empty()) { fwrite(o.data(), 1, o.size(), stdout); fflush(stdout); }
    if (!e.empty()) { fwrite(e.data(), 1, e.size(), stderr); fflush(stderr); }
}
inline void port_log_async(int to_stderr, const char* fmt, ...)
{
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    auto& q = port_alog_q();
    if (q.sync < 0) { const char* s = getenv("PORT_LOG_SYNC"); q.sync = (s && *s && *s != '0') ? 1 : 0; }
    if (q.sync) { FILE* f = to_stderr ? stderr : stdout; fputs(buf, f); fflush(f); return; }
    bool start = false;
    {
        std::lock_guard<std::mutex> lk(q.mtx);
        (to_stderr ? q.err : q.out) += buf;
        if (!q.started) { q.started = true; start = true; }
    }
    if (start) {
        atexit([] { port_alog_drain(); });
        std::thread([] {
            auto& q = port_alog_q();
            for (;;) {
                { std::unique_lock<std::mutex> lk(q.mtx);
                  q.cv.wait_for(lk, std::chrono::milliseconds(100)); }
                port_alog_drain();
            }
        }).detach();
    }
}
#endif

/* ------------------------------------------------------------------------- */
/* Present-to-present intervals: what the display is actually handed, as opposed
 * to the game's CPU frame time above. Called by the RSX display engine
 * (RSXDisplayEngine.cpp, PORT_HITCH_PRESENT_IMPL) right after each successful
 * present_frame -- with FIFO the present / acquire blocks on the swap chain, so
 * this follows scan-out closely; an even 60 fps reads p50 16.7 / p99 ~17. Every
 * 5 s on that thread:
 *   [hitch] present 5 s: N presents, interval p50/p99/max, sd, uneven M
 *   (|interval - median| > 4 ms), and at a fixed PORT_DISPLAY_HZ refresh how many
 *   frames would be held 1 / 2 / 3 / 4+ refreshes ("if no VRR": with G-Sync the
 *   display follows the interval instead). A mix of 2 and 3 = judder.
 * Per frame, the longest interval goes into the [hitch] line as present-iv. */
#if defined(__cplusplus) && defined(PORT_HITCH_PRESENT_IMPL)
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include <algorithm>
#include <vector>
static inline void port_hitch_present(void)
{
    static uint64_t last = 0, t_sum = 0;
    static std::vector<float> iv;
    if (g_port_hitch.off) return;
    const uint64_t now = __rdtsc();
    const double k = g_port_hitch.tsc_per_ns;
    if (!last || k <= 0.0) { last = now; t_sum = now; return; }
    const int64_t d = (int64_t)(now - last);
    last = now;
    port_hitch_max_ticks(PH_PRESENT_IV, d);
    const double ms = (double)d / (k * 1e6);
    if (ms < 1000.0) iv.push_back((float)ms);   /* a load / pause gap is not pacing */
    if ((double)(now - t_sum) < k * 5e9) return;
    t_sum = now;
    if (iv.size() < 8) { iv.clear(); return; }
    std::vector<float> s(iv);
    std::sort(s.begin(), s.end());
    const size_t n = s.size();
    const float p50 = s[n / 2], p99 = s[(std::min)(n - 1, (n * 99) / 100)], mx = s[n - 1];
    double mean = 0.0, sd = 0.0;
    for (float v : s) mean += v;
    mean /= (double)n;
    unsigned uneven = 0;
    for (float v : iv) { sd += (v - mean) * (v - mean); if (fabs(v - p50) > 4.0) uneven++; }
    double hz = 0.0;
    if (const char* h = getenv("PORT_DISPLAY_HZ")) hz = atof(h);
    char held[112] = "";
    if (hz >= 20.0) {
        unsigned r[4] = { 0, 0, 0, 0 };
        const double per = 1000.0 / hz;
        for (float v : iv) { long c = lround(v / per); c = c < 1 ? 1 : c > 4 ? 4 : c; r[c - 1]++; }
        snprintf(held, sizeof held, " | at %.0f Hz if no VRR, refreshes held 1/2/3/4+: %u/%u/%u/%u", hz, r[0], r[1], r[2], r[3]);
    }
    port_log_async(1, "[hitch] present 5 s: %zu presents (%.1f/s), interval p50 %.1f p99 %.1f max %.1f ms (sd %.2f), uneven %u%s\n",
            n, 1000.0 / mean, p50, p99, mx, sqrt(sd / (double)n), uneven, held);
    iv.clear();
}
#endif

/* ------------------------------------------------------------------------- */
#ifdef PORT_HITCH_IMPLEMENTATION
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <algorithm>
#include <vector>
#include "../../runtime/syscalls/ps3_waitstat.h"

/* PORT_HITCH_RSX_METH: the decode self time of the flip interval by method register (top 8) and housekeeping pass.
 * dec = the line's decode ms (RC_FIFO minus fifo-idle and label); label = the semaphore-acquire wait, which runs inside
 * the NV406E acquire handler (0x0068) and so is in that method's time; f = ms per TSC tick. */
static void port_hitch_rsx_meth_line(double dec, double label, double f)
{
    enum { TOP = 8 };
    uint32_t top[TOP]; int nt = 0;
    double sum = 0.0;
    for (uint32_t j = 0; j < g_port_rmeth.nt; j++) {
        const uint32_t key = g_port_rmeth.touched[j];
        if (key == PORT_RMETH_HK_IDLE) continue;
        sum += (double)g_port_rmeth.t[key] * f;
        if (key >= 0x4000) continue;
        int p = nt < TOP ? nt++ : TOP;
        if (p == TOP) { if (g_port_rmeth.t[key] <= g_port_rmeth.t[top[TOP - 1]]) continue; p = TOP - 1; }
        while (p > 0 && g_port_rmeth.t[top[p - 1]] < g_port_rmeth.t[key]) { top[p] = top[p - 1]; p--; }
        top[p] = key;
    }
    char ms[512]; int o = 0;
    ms[0] = 0;
    for (int i = 0; i < nt && o < (int)sizeof ms - 48; i++)
        o += snprintf(ms + o, sizeof ms - o, " 0x%04x %.2f/%u", top[i] << 2, (double)g_port_rmeth.t[top[i]] * f, g_port_rmeth.n[top[i]]);
    port_log_async(1, "[hitch] rsx decode %.1f ms by method (offset ms/calls, self time):%s | housekeeping light %.2f/%u full %.2f/%u (fifo idle %.2f/%u)"
                      " | outside handlers (FIFO fetch, flow control, loop) %.1f (0x0068 includes the label wait)\n",
                   dec, ms, (double)g_port_rmeth.t[PORT_RMETH_HK_LIGHT] * f, g_port_rmeth.n[PORT_RMETH_HK_LIGHT],
                   (double)g_port_rmeth.t[PORT_RMETH_HK_FULL] * f, g_port_rmeth.n[PORT_RMETH_HK_FULL],
                   (double)g_port_rmeth.t[PORT_RMETH_HK_IDLE] * f, g_port_rmeth.n[PORT_RMETH_HK_IDLE], (std::max)(0.0, dec + label - sum));
    const port_rnv39_state* v = &g_port_rnv39;
    if (v->n)
        port_log_async(1, "[hitch] rsx nv0039 (0x2328 wall ms): %u copies %.2f MB (dst local mem %u, overlapping %u) | barriers %.2f"
                          " | preinval %.2f (%u pages) | lock + mm_flush %.2f | copy %.2f (max %.3f; %u copies faulted, %u faults,"
                          " %.2f in the fault hook) | unlock + write barrier %.2f\n",
                       v->n, (double)v->bytes / 1048576.0, v->n_local, v->n_overlap, (double)v->t[PORT_NV39_PRE] * f,
                       (double)v->t[PORT_NV39_INVAL] * f, v->inval_pages, (double)v->t[PORT_NV39_MM] * f,
                       (double)v->t[PORT_NV39_COPY] * f, (double)v->copy_max * f, v->n_faulted, v->faults, (double)v->fault_t * f,
                       (double)v->t[PORT_NV39_WBAR] * f);
}

static void port_hitch_rsx_meth_reset(void)
{
    for (uint32_t j = 0; j < g_port_rmeth.nt; j++) {
        const uint32_t key = g_port_rmeth.touched[j];
        g_port_rmeth.t[key] = 0;
        g_port_rmeth.n[key] = 0;
    }
    g_port_rmeth.nt = 0;
    memset(&g_port_rnv39, 0, sizeof g_port_rnv39);
}

/* PORT_HITCH_RSX_SPLIT: rsx::thread, at every flip (port_rcpu_flip). sampled = the rsx-cpu split covers the interval. */
static void port_hitch_rsx_split(int sampled)
{
    static uint64_t t_prev = 0, win_t0 = 0;
    static int64_t rc_prev[RC_COUNT], ph_prev[PH_COUNT];
    static long cn_prev[PH_COUNT];
    static ULONG64 cyc_prev = 0;
    static unsigned lines = 0, skipped = 0, cap = 10;
    const uint64_t now = __rdtsc();
    const double k = g_port_hitch.tsc_per_ns;
    ULONG64 cyc = 0;
    const int have_cyc = QueryThreadCycleTime(GetCurrentThread(), &cyc) != 0;
    int64_t rc[RC_COUNT], ph[PH_COUNT];
    long cn[PH_COUNT];
    for (int i = 0; i < RC_COUNT; i++) rc[i] = g_port_rcpu.acc[i];
    for (int i = 0; i < PH_COUNT; i++) { ph[i] = g_port_hsplit.acc[i]; cn[i] = g_port_hsplit.cnt[i]; }
    if (!t_prev) {
        if (const char* m = getenv("PORT_HITCH_LINES")) { const int v = atoi(m); cap = v < 0 ? 0u : v > 1000 ? 1000u : (unsigned)v; }
        port_log_async(1, "[hitch] rsx flip split on (PORT_HITCH_RSX_SPLIT): rsx::thread flip intervals over %.0f ms are listed with "
                          "their rsx-cpu split (every frame sampled: PORT_RSX_CPU_PROF=%u), thread cpu vs wall and the timed waits\n",
                       g_port_hsplit.thr_ms, g_port_rcpu.every);
        win_t0 = now;
    } else if (k > 0.0) {
        if ((double)(now - win_t0) >= k * 5e9) {
            if (skipped) port_log_async(1, "[hitch] rsx flip: %u more long flips in the last 5 s not listed\n", skipped);
            lines = skipped = 0;
            win_t0 = now;
        }
        const double f = 1.0 / (k * 1e6);
        const double iv = (double)(now - t_prev) * f;
        if (iv > g_port_hsplit.thr_ms && iv < 2000.0) {
            if (lines >= cap) skipped++;
            else {
                lines++;
                double ms[PH_COUNT]; long c[PH_COUNT];
                for (int i = 0; i < PH_COUNT; i++) { ms[i] = (double)(ph[i] - ph_prev[i]) * f; c[i] = cn[i] - cn_prev[i]; }
                const double cpu = have_cyc && cyc_prev ? (double)(cyc - cyc_prev) * f : -1.0;
                const double waits = ms[PH_FIFOIDLE] + ms[PH_LABEL] + ms[PH_ZCULL] + ms[PH_HARDSYNC] + ms[PH_GPUWAIT] + ms[PH_ACQUIRE] + ms[PH_RSXLIMIT];
                const double off = cpu >= 0.0 ? (std::max)(0.0, iv - cpu) : -1.0;
                char rs[512] = " | rsx-cpu: not sampled (PORT_RSX_CPU_PROF > 1)";
                double dec = -1.0, dec_label = 0.0;
                if (sampled) {
                    double r[RC_COUNT] = {};
                    for (int i = 0; i < RC_COUNT; i++) r[i] += (double)(rc[i] - rc_prev[i]) * f;
                    const double idle = (std::min)(r[RC_FIFO], ms[PH_FIFOIDLE]);
                    const double label = (std::min)(r[RC_FIFO] - idle, ms[PH_LABEL]);
                    dec = r[RC_FIFO] - idle - label;
                    dec_label = label;
                    snprintf(rs, sizeof rs, " | rsx-cpu: decode %.1f state %.1f shader %.1f vertex %.1f tex %.1f surface %.1f draw %.1f"
                                            " zcull %.1f submit %.1f readback %.1f present %.1f blit %.1f (+ fifo-idle %.1f label %.1f)",
                             r[RC_FIFO] - idle - label, r[RC_STATE], r[RC_SHADER], r[RC_VERTEX], r[RC_TEXTURE], r[RC_SURFACE], r[RC_DRAW],
                             r[RC_ZCULL], r[RC_SUBMIT], r[RC_READBACK], r[RC_PRESENT], r[RC_BLIT], idle, label);
                }
                port_log_async(1, "[hitch] rsx flip %.1f ms: thread cpu %.1f off-cpu %.1f (outside the timed waits >= %.1f)%s"
                                  " | waits fifo-idle %.1f label %.1f/%ld zcull %.1f/%ld hard-sync %.1f/%ld gpu-wait %.1f acquire %.1f rsx-limit %.1f"
                                  " | present %.1f dlss %.1f submits %ld tex %.1f/%ld pipe %.1f/%ld | guest threads on rsx: ring %.1f/%ld av-flush %.1f/%ld\n",
                               iv, cpu, off, off >= 0.0 ? (std::max)(0.0, off - waits) : -1.0, rs,
                               ms[PH_FIFOIDLE], ms[PH_LABEL], c[PH_LABEL], ms[PH_ZCULL], c[PH_ZCULL], ms[PH_HARDSYNC], c[PH_HARDSYNC],
                               ms[PH_GPUWAIT], ms[PH_ACQUIRE], ms[PH_RSXLIMIT], ms[PH_PRESENT], ms[PH_DLSS], c[PH_SUBMIT],
                               ms[PH_TEX], c[PH_TEX], ms[PH_PIPE], c[PH_PIPE], ms[PH_RING], c[PH_RING], ms[PH_AVFLUSH], c[PH_AVFLUSH]);
                if (dec >= 0.0 && g_port_rmeth.on) port_hitch_rsx_meth_line(dec, dec_label, f);
            }
        }
    }
    port_hitch_rsx_meth_reset();
    t_prev = now;
    cyc_prev = have_cyc ? cyc : 0;
    for (int i = 0; i < RC_COUNT; i++) rc_prev[i] = rc[i];
    for (int i = 0; i < PH_COUNT; i++) { ph_prev[i] = ph[i]; cn_prev[i] = cn[i]; }
}

/* R2_OFFCPU reporting (port_hitch_frame): lv2 syscall names for the common numbers, others print as "sc<N>". */
static const char* port_offcpu_sc_name(unsigned n)
{
    switch (n) {
    case 41: return "ppu_thread_exit"; case 43: return "ppu_thread_yield"; case 44: return "ppu_thread_join";
    case 82: return "event_flag_create"; case 85: return "event_flag_wait"; case 87: return "event_flag_set";
    case 90: return "semaphore_create"; case 92: return "semaphore_wait"; case 94: return "semaphore_post";
    case 97: return "lwmutex_lock"; case 98: return "lwmutex_unlock";
    case 100: return "mutex_create"; case 102: return "mutex_lock"; case 104: return "mutex_unlock";
    case 107: return "cond_wait"; case 108: return "cond_signal"; case 109: return "cond_signal_all";
    case 113: return "lwcond_wait"; case 115: return "lwcond_signal";
    case 130: return "event_queue_receive"; case 134: return "event_port_create"; case 138: return "event_port_send";
    case 141: return "timer_usleep"; case 142: return "timer_sleep"; case 145: return "time_get_current_time";
    case 173: return "spu_group_start"; case 178: return "spu_group_join"; case 190: return "spu_write_mb";
    case 403: return "tty_write";
    case 801: return "fs_open"; case 802: return "fs_read"; case 803: return "fs_write"; case 804: return "fs_close";
    case 809: return "fs_fstat"; case 818: return "fs_lseek";
    default: return 0;
    }
}
struct port_offcpu_item { int hle; uint32_t id; int64_t ticks; uint32_t n; };
/* Top entries of a syscall table + HLE table, largest first, as "name ms/calls, ...". */
static size_t port_offcpu_top(char* out, size_t cap, const int64_t* sct, const uint32_t* scn,
                              const port_offcpu_hle_slot* hle, double k, int max_items, double* sc_ms, double* hle_ms)
{
    port_offcpu_item top[12]; int nt = 0;
    const int lim = max_items < 12 ? max_items : 12;
    double ss = 0.0, hs = 0.0;
    auto push = [&](const port_offcpu_item& it) {
        int p = nt < lim ? nt : lim;
        while (p > 0 && top[p - 1].ticks < it.ticks) { if (p < lim) top[p] = top[p - 1]; p--; }
        if (p < lim) { top[p] = it; if (nt < lim) nt++; }
    };
    for (unsigned i = 0; i < PORT_OFFCPU_SC; i++)
        if (scn[i]) { ss += (double)sct[i]; push({ 0, i, sct[i], scn[i] }); }
    for (unsigned i = 0; i < PORT_OFFCPU_HLE; i++)
        if (hle[i].n) { hs += (double)hle[i].ticks; push({ 1, hle[i].nid, hle[i].ticks, hle[i].n }); }
    *sc_ms = ss / (k * 1e6); *hle_ms = hs / (k * 1e6);
    size_t o = 0; out[0] = 0;
    for (int i = 0; i < nt && o < cap - 80; i++) {
        const double ms = (double)top[i].ticks / (k * 1e6);
        if (ms < 0.05) break;
        if (top[i].hle) {
            const char* nm = g_port_offcpu.hle_name ? g_port_offcpu.hle_name(top[i].id) : 0;
            if (nm && *nm) o += snprintf(out + o, cap - o, "%shle:%s %.1f/%u", o ? ", " : "", nm, ms, top[i].n);
            else o += snprintf(out + o, cap - o, "%shle:0x%08X %.1f/%u", o ? ", " : "", top[i].id, ms, top[i].n);
        } else {
            const char* nm = port_offcpu_sc_name(top[i].id);
            o += snprintf(out + o, cap - o, "%ssc%u%s%s %.1f/%u", o ? ", " : "", top[i].id, nm ? ":" : "", nm ? nm : "", ms, top[i].n);
        }
    }
    if (!o) snprintf(out, cap, "none");
    return o;
}
static void port_offcpu_reset_frame(void)
{
    memset(g_port_offcpu.sc_ticks, 0, sizeof g_port_offcpu.sc_ticks);
    memset(g_port_offcpu.sc_n, 0, sizeof g_port_offcpu.sc_n);
    memset(g_port_offcpu.hle, 0, sizeof g_port_offcpu.hle);
    g_port_offcpu.flt_ticks = g_port_offcpu.flt_max = 0; g_port_offcpu.flt_n = 0;
}

extern "C" void port_hitch_frame(double target_fps, int discard)
{
    static int init = 0, on = 1;
    static double thr_ms = 25.0;
    static LARGE_INTEGER qf, q0;
    static uint64_t tsc0 = 0, last = 0, sum_t0 = 0;
    static std::vector<float> win;
    static unsigned n_over = 0, n_2x = 0, lines_s = 0, dropped = 0, n_disc = 0;
    static unsigned lines_cap = 10;     /* PORT_HITCH_LINES: per-frame lines per 5 s window */
    static int adapt = 1;               /* PORT_HITCH_ADAPT=0: fixed threshold */
    static double adapt_p50 = 0.0;      /* previous window's p50 */
    static ps3_waitstat* ws = NULL;
    static unsigned long long ws_prev4[4] = { 0, 0, 0, 0 };
    static ULONG64 cyc_prev = 0;
    static double sm_game = 0, sm_gw = 0, sm_cpu = 0, sm_fifo = 0, sm_label = 0, sm_zcull = 0, sm_hard = 0, sm_rlim = 0, sm_sub = 0, sm_lim = 0;
    static double sm_mrsx = 0, sm_ring = 0, sm_av = 0;
    static double sm_gpu = 0, sm_gpuraw = 0, sm_spu = 0, sm_draw = 0, sm_rb = 0, sm_rp = 0, sm_bar = 0;
    static double sm_why[PH_SW_HARD - PH_DSDIRECT + 1] = {};
    static long sm_gpu_n = 0;
    static int spike_on = 1;
    static int cause_on = 1;            /* PORT_SPIKE_CAUSE=0: no [spike] cause: lines / 5 s tally */
    static double cause_ms = 30.0;      /* PORT_SPIKE_CAUSE_MS: frames at or over this go into the 5 s cause tally */
    struct cause_tally { const char* n; unsigned c; double ms; };
    static cause_tally ctally[16];
    static int nctally = 0;
    static unsigned ctally_frames = 0;
    static unsigned cause_lines = 0;     /* [spike] cause: lines this 5 s window (cap 10; the 5 s tally counts all) */
    static double prev_ft = 0.0;
    if (!init) {
        init = 1;
        on = port_hitch_env_on();
        g_port_hitch.off = !on;
        { const char* s = getenv("PORT_SPIKE_LOG"); spike_on = !(s && *s == '0'); }
        { const char* s = getenv("PORT_SPIKE_CAUSE"); cause_on = !(s && *s == '0'); }
        if (const char* m = getenv("PORT_SPIKE_CAUSE_MS")) { const double v = atof(m); if (v >= 5.0) cause_ms = v; }
        if (const char* m = getenv("PORT_HITCH_MS")) { const double v = atof(m); if (v >= 5.0) thr_ms = v; }
        if (const char* m = getenv("PORT_HITCH_LINES")) { const int v = atoi(m); lines_cap = v < 0 ? 0u : v > 1000 ? 1000u : (unsigned)v; }
        { const char* a = getenv("PORT_HITCH_ADAPT"); adapt = !(a && *a == '0'); }
        QueryPerformanceFrequency(&qf);
        QueryPerformanceCounter(&q0);
        tsc0 = __rdtsc();
        last = tsc0; sum_t0 = tsc0;
        g_port_hitch.main_tid = GetCurrentThreadId();
        win.reserve(1024);
        if (on) fprintf(stderr, "[hitch] logger on: frames over %.0f ms (or 2x the %.1f fps target, or 1.5x the last 5 s p50) are listed "
                                "with a breakdown, at most %u per 5 s; 5 s summary p50/p99/max (PORT_HITCH_LOG=0 off, PORT_HITCH_MS=<ms>, "
                                "PORT_HITCH_LINES=<n>, PORT_HITCH_ADAPT=0)\n", thr_ms, target_fps, lines_cap);
        ws = ps3_waitstat_self();
        g_port_hsplit.fn = on ? port_hitch_rsx_split : NULL;
        if (on) {
            const char* oc = getenv("R2_OFFCPU");
            if (oc && *oc && *oc != '0') {
                g_port_offcpu.on = 1;
                fprintf(stderr, "[offcpu] on (R2_OFFCPU=1): frame-loop time outside guest code by lv2 syscall, HLE import and"
                                " page fault, on listed [hitch] frames and every 5 s\n");
            }
        }
    }
    if (!on) return;
    const uint64_t now = __rdtsc();
    {   /* TSC rate against QPC over the whole run (stable after the first second) */
        LARGE_INTEGER q; QueryPerformanceCounter(&q);
        const double ns = (double)(q.QuadPart - q0.QuadPart) * 1e9 / (double)qf.QuadPart;
        if (ns > 2e8) g_port_hitch.tsc_per_ns = (double)(now - tsc0) / ns;
    }
    const double k = g_port_hitch.tsc_per_ns;
    double ms[PH_COUNT], mxms[PH_COUNT]; long cnt[PH_COUNT];
    for (int i = 0; i < PH_COUNT; i++) {
        const int64_t a = _InterlockedExchange64((volatile long long*)&g_port_hitch.acc[i], 0);
        const int64_t m = _InterlockedExchange64((volatile long long*)&g_port_hitch.mx[i], 0);
        cnt[i] = _InterlockedExchange(&g_port_hitch.cnt[i], 0);
        ms[i] = k > 0.0 ? (double)a / (k * 1e6) : 0.0;
        mxms[i] = k > 0.0 ? (double)m / (k * 1e6) : 0.0;
    }
    /* the main thread's own guest waits (usleep polls, lwmutex / lwcond) from the [thrcpu] accounting:
     * spin = usleep < 1 ms (poll loops), sleep = usleep >= 1 ms */
    double ws_ms = 0.0, ws_spin = 0.0, ws_sleep = 0.0, ws_lwm = 0.0, ws_lwc = 0.0;
    if (ws) {
        const double f = 1000.0 / (double)qf.QuadPart;
        const unsigned long long s0 = ws->short_qpc, s1 = ws->long_qpc, s2 = ws->lwm_block_qpc, s3 = ws->lwc_wait_qpc;
        ws_spin = (double)(s0 - ws_prev4[0]) * f; ws_sleep = (double)(s1 - ws_prev4[1]) * f;
        ws_lwm = (double)(s2 - ws_prev4[2]) * f;  ws_lwc = (double)(s3 - ws_prev4[3]) * f;
        ws_prev4[0] = s0; ws_prev4[1] = s1; ws_prev4[2] = s2; ws_prev4[3] = s3;
        ws_ms = ws_spin + ws_sleep + ws_lwm + ws_lwc;
    }
    /* the guest call sites the frame loop waited at longest (top 3 for [spike]) */
    uint32_t top_lr = 0; double top_ms = 0.0;
    uint32_t t3_lr[3] = { 0, 0, 0 }; double t3_ms[3] = { 0.0, 0.0, 0.0 };
    uint32_t all_lr[PORT_HITCH_LR_SLOTS]; double all_ms[PORT_HITCH_LR_SLOTS];   /* every slot, for [spike] cause: */
    for (int i = 0; i < PORT_HITCH_LR_SLOTS; i++) {
        const double v = (double)g_port_hitch.lr_qpc[i] * 1000.0 / (double)qf.QuadPart;
        all_lr[i] = g_port_hitch.lr[i]; all_ms[i] = v;
        if (v > top_ms) { top_ms = v; top_lr = g_port_hitch.lr[i]; }
        for (int t = 0; t < 3; t++)
            if (v > t3_ms[t]) {
                for (int u = 2; u > t; u--) { t3_ms[u] = t3_ms[u - 1]; t3_lr[u] = t3_lr[u - 1]; }
                t3_ms[t] = v; t3_lr[t] = g_port_hitch.lr[i]; break; }
        g_port_hitch.lr[i] = 0; g_port_hitch.lr_qpc[i] = 0;
    }
    /* SPU job wall time by job image since the last frame (top 4 for [spike]) */
    double spu_ms = 0.0; long spu_runs = 0;
    int j4_img[4] = { -1, -1, -1, -1 }; double j4_ms[4] = { 0, 0, 0, 0 }; long j4_runs[4] = { 0, 0, 0, 0 };
    const char* cls_n[8]; double cls_ms[8]; long cls_runs[8]; int ncls = 0;
    for (int i = 0; i < PORT_HITCH_JOB_IMGS; i++) {
        if (!g_port_hitch.job_runs[i] && !g_port_hitch.job_qpc[i]) continue;
        const double v = (double)_InterlockedExchange64((volatile long long*)&g_port_hitch.job_qpc[i], 0) * 1000.0 / (double)qf.QuadPart;
        const long r = _InterlockedExchange(&g_port_hitch.job_runs[i], 0);
        spu_ms += v; spu_runs += r;
        {   /* per job class (g_port_hitch_job_tag) */
            const char* tg = port_hitch_job_tag(i);
            if (*tg) {
                int c = 0;
                while (c < ncls && strcmp(cls_n[c], tg)) c++;
                if (c == ncls && ncls < 8) { cls_n[ncls] = tg; cls_ms[ncls] = 0.0; cls_runs[ncls] = 0; ncls++; }
                if (c < ncls) { cls_ms[c] += v; cls_runs[c] += r; }
            }
        }
        for (int t = 0; t < 4; t++)
            if (v > j4_ms[t]) {
                for (int u = 3; u > t; u--) { j4_ms[u] = j4_ms[u - 1]; j4_img[u] = j4_img[u - 1]; j4_runs[u] = j4_runs[u - 1]; }
                j4_ms[t] = v; j4_img[t] = i; j4_runs[t] = r; break; }
    }
    double jmax_ms = 0.0; long jmax_img = -1;
    {
        const int64_t q = _InterlockedExchange64((volatile long long*)&g_port_hitch_jobmax.qpc, 0);
        if (q > 0) { jmax_ms = (double)q * 1000.0 / (double)qf.QuadPart; jmax_img = g_port_hitch_jobmax.img; }
    }
    /* tex-upload split since the last frame (g_port_texsplit) */
    enum { TS_CONV, TS_HEAP, TS_MM, TS_CS, TS_TOTAL, TS_N };
    double ts[TS_N] = {}, tsx[TS_N] = {}, ts_mb = 0.0, tsx_kb = 0.0;
    long ts_n = 0, ts_par = 0, ts_grows = 0;
    static double sm_ts[TS_N] = {}, sm_ts_mb = 0.0, sm_tsx[TS_N] = {}, sm_tsx_kb = 0.0;
    static long sm_ts_n = 0, sm_ts_par = 0, sm_ts_grows = 0;
    {
        volatile int64_t* const src[TS_N] = { &g_port_texsplit.conv, &g_port_texsplit.heap, &g_port_texsplit.mm,
                                              &g_port_texsplit.cs, &g_port_texsplit.total };
        volatile int64_t* const srcx[TS_N] = { &g_port_texsplit.mx_conv, &g_port_texsplit.mx_heap, &g_port_texsplit.mx_mm,
                                               &g_port_texsplit.mx_cs, &g_port_texsplit.mx_total };
        const double f = k > 0.0 ? 1.0 / (k * 1e6) : 0.0;
        for (int i = 0; i < TS_N; i++) ts[i] = (double)_InterlockedExchange64((volatile long long*)src[i], 0) * f;
        /* the longest upload: mx_total last, so the writer's next compare starts from 0 */
        for (int i = 0; i < TS_N; i++) tsx[i] = (double)_InterlockedExchange64((volatile long long*)srcx[i], 0) * f;
        ts_mb = (double)_InterlockedExchange64((volatile long long*)&g_port_texsplit.bytes, 0) / (1024.0 * 1024.0);
        tsx_kb = (double)_InterlockedExchange64((volatile long long*)&g_port_texsplit.mx_bytes, 0) / 1024.0;
        ts_n = _InterlockedExchange(&g_port_texsplit.n, 0);
        ts_par = _InterlockedExchange(&g_port_texsplit.par, 0);
        ts_grows = _InterlockedExchange(&g_port_texsplit.grows, 0);
        if (ts_n && !discard) {
            for (int i = 0; i < TS_N; i++) sm_ts[i] += ts[i];
            if (tsx[TS_TOTAL] > sm_tsx[TS_TOTAL]) { for (int i = 0; i < TS_N; i++) sm_tsx[i] = tsx[i]; sm_tsx_kb = tsx_kb; }
            sm_ts_mb += ts_mb; sm_ts_n += ts_n; sm_ts_par += ts_par; sm_ts_grows += ts_grows;
        }
    }
    /* CPU time the frame-loop thread actually ran: "game" minus this = preempted / not scheduled */
    double cpu_ms = -1.0;
    {
        ULONG64 cyc = 0;
        if (QueryThreadCycleTime(GetCurrentThread(), &cyc) && k > 0.0) {
            if (cyc_prev) cpu_ms = (double)(cyc - cyc_prev) / (k * 1e6);
            cyc_prev = cyc;
        }
    }
    const double ft = k > 0.0 ? (double)(now - last) / (k * 1e6) : 0.0;
    last = now;
    /* rsx::thread CPU split: per-frame deltas, so a discarded frame's interval (pause, alt-tab) is dropped and not
     * counted as decode work in the 5 s summary */
    static int64_t rc_last[RC_COUNT] = {};
    static int64_t rc_win[RC_COUNT] = {};
    for (int i = 0; i < RC_COUNT; i++) {
        const int64_t a = g_port_rcpu.acc[i];
        if (!(k <= 0.0 || discard)) rc_win[i] += a - rc_last[i];
        rc_last[i] = a;
    }
    static uint32_t rc_fl_last = 0, rc_fs_last = 0;
    static uint64_t rc_fl_win = 0, rc_fs_win = 0;   /* flips and sampled flips in the window (PORT_RSX_CPU_PROF=N) */
    {
        const uint32_t fl = g_port_rcpu.flips, fs = g_port_rcpu.flips_sampled;
        if (!(k <= 0.0 || discard)) { rc_fl_win += (uint32_t)(fl - rc_fl_last); rc_fs_win += (uint32_t)(fs - rc_fs_last); }
        rc_fl_last = fl; rc_fs_last = fs;
    }
    if (k <= 0.0 || discard) { n_disc += discard ? 1 : 0; if (g_port_offcpu.on) port_offcpu_reset_frame(); return; }

    win.push_back((float)ft);
    const double waits = ms[PH_LIMIT] + ms[PH_TICK] + ms[PH_SYNC] + ws_ms + ms[PH_PAD] + ms[PH_MAINRSX];
    const double game = (std::max)(0.0, ft - waits);
    {   /* 5 s means, so the steady state (not only the hitches) shows where the frame goes */
        sm_game += game; sm_gw += ws_ms; sm_cpu += cpu_ms > 0.0 ? cpu_ms : 0.0;
        sm_fifo += ms[PH_FIFOIDLE]; sm_label += ms[PH_LABEL]; sm_zcull += ms[PH_ZCULL]; sm_hard += ms[PH_HARDSYNC];
        sm_rlim += ms[PH_RSXLIMIT]; sm_sub += cnt[PH_SUBMIT]; sm_lim += ms[PH_LIMIT];
        sm_mrsx += ms[PH_MAINRSX]; sm_ring += ms[PH_RING]; sm_av += ms[PH_AVFLUSH];
        sm_gpu += ms[PH_GPU]; sm_gpuraw += ms[PH_GPURAW]; sm_gpu_n += cnt[PH_GPU]; sm_spu += spu_ms; sm_draw += cnt[PH_DRAW]; sm_rb += ms[PH_READBACK];
        sm_rp += cnt[PH_RPASS]; sm_bar += cnt[PH_BARRIER];
        for (int i = PH_DSDIRECT; i <= PH_SW_HARD; i++) sm_why[i - PH_DSDIRECT] += cnt[i];
    }
    /* R2_OFFCPU: this frame's spans, and the 5 s window totals */
    static int64_t oc_wsc[PORT_OFFCPU_SC]; static uint32_t oc_wscn[PORT_OFFCPU_SC];
    static port_offcpu_hle_slot oc_whle[PORT_OFFCPU_HLE];
    static double oc_wflt = 0.0, oc_woff = 0.0, oc_wcpu_n = 0.0;
    static uint32_t oc_wfltn = 0; static int64_t oc_wfltmax = 0;
    char oc_line[1024] = "";
    if (g_port_offcpu.on) {
        g_port_offcpu.tsc_per_qpc = k * 1e9 / (double)qf.QuadPart;
        char top[640]; double sc_ms = 0.0, hle_ms = 0.0;
        port_offcpu_top(top, sizeof top, g_port_offcpu.sc_ticks, g_port_offcpu.sc_n, g_port_offcpu.hle, k, 8, &sc_ms, &hle_ms);
        const double flt_ms = (double)g_port_offcpu.flt_ticks / (k * 1e6), flt_mx = (double)g_port_offcpu.flt_max / (k * 1e6);
        if (cpu_ms >= 0.0) {
            const double off = (std::max)(0.0, game - cpu_ms);
            snprintf(oc_line, sizeof oc_line, "[offcpu] %.1f ms | game %.1f - cpu %.1f = %.1f not running guest code"
                     " (or running host code inside these) = faults %.1f/%u (max %.1f) + syscalls %.1f + hle %.1f + rest %.1f"
                     " (preempted / page-in / outside any span) | top: %s\n",
                     ft, game, cpu_ms, off, flt_ms, g_port_offcpu.flt_n, flt_mx, sc_ms, hle_ms,
                     (std::max)(0.0, off - flt_ms - sc_ms - hle_ms), top);
            oc_woff += off; oc_wcpu_n += 1.0;
        }
        for (unsigned i = 0; i < PORT_OFFCPU_SC; i++) { oc_wsc[i] += g_port_offcpu.sc_ticks[i]; oc_wscn[i] += g_port_offcpu.sc_n[i]; }
        for (unsigned i = 0; i < PORT_OFFCPU_HLE; i++) {
            const port_offcpu_hle_slot& s = g_port_offcpu.hle[i];
            if (!s.n) continue;
            unsigned j = (s.nid * 2654435761u) >> 24;
            for (unsigned t = 0; t < PORT_OFFCPU_HLE; t++, j = (j + 1) & (PORT_OFFCPU_HLE - 1))
                if (!oc_whle[j].n || oc_whle[j].nid == s.nid) { oc_whle[j].nid = s.nid; oc_whle[j].n += s.n; oc_whle[j].ticks += s.ticks; break; }
        }
        oc_wflt += flt_ms; oc_wfltn += g_port_offcpu.flt_n;
        if (g_port_offcpu.flt_max > oc_wfltmax) oc_wfltmax = g_port_offcpu.flt_max;
        port_offcpu_reset_frame();
    }
    /* [spike] cause: the frame loop's own time split into serial parts (they add up to the frame time, unlike the
     * [spike] top: list, where RSX / GPU / SPU-lane entries overlap the waits). The largest part is the cause; guest
     * wait sites are named by g_port_hitch_site_name ("class:name"). SPU lane time is parallel work, so the SPU
     * side is judged by the frame loop's waits on it (class "spu"), not by spu-jobs(lane-sum). */
    struct cause_part { const char* n; uint32_t lr; double v; };
    cause_part cp[PORT_HITCH_LR_SLOTS + 8];
    int ncp = 0;
    double cls_spu_wait = 0.0, cls_rsx_wait = 0.0;
    const int cause_now = cause_on && ft >= cause_ms;
    if (cause_now) {
        const port_hitch_site_fn sf = g_port_hitch_site_name;
        double slots = 0.0;
        cp[ncp++] = { "ppu:game", 0, game };
        cp[ncp++] = { "pc:extras(reflex)", 0, ms[PH_TICK] };
        cp[ncp++] = { "pc:limiter", 0, ms[PH_LIMIT] };
        cp[ncp++] = { "lv2:sync", 0, ms[PH_SYNC] };
        cp[ncp++] = { "pad", 0, ms[PH_PAD] };
        cp[ncp++] = { "rsx:ring/readback", 0, ms[PH_MAINRSX] };
        for (int i = 0; i < PORT_HITCH_LR_SLOTS; i++) {
            if (!all_lr[i] || all_ms[i] <= 0.0) continue;
            const char* sn = sf ? sf(all_lr[i]) : 0;
            if (!sn) sn = "guest:wait";
            cp[ncp++] = { sn, all_lr[i], all_ms[i] };
            slots += all_ms[i];
            if (!strncmp(sn, "spu:", 4)) cls_spu_wait += all_ms[i];
            else if (!strncmp(sn, "rsx:", 4)) cls_rsx_wait += all_ms[i];
        }
        if (ws_ms - slots > 0.05) cp[ncp++] = { "guest:other-waits", 0, ws_ms - slots };
        std::sort(cp, cp + ncp, [](const cause_part& a, const cause_part& b) { return a.v > b.v; });
        /* 5 s tally, every frame at or over PORT_SPIKE_CAUSE_MS (not capped like the per-frame lines) */
        ctally_frames++;
        int c = 0;
        while (c < nctally && strcmp(ctally[c].n, cp[0].n)) c++;
        if (c == nctally && nctally < 16) { ctally[nctally].n = cp[0].n; ctally[nctally].c = 0; ctally[nctally].ms = 0.0; nctally++; }
        if (c < nctally) { ctally[c].c++; ctally[c].ms += cp[0].v; }
    }
    const double period = target_fps > 0.0 ? 1000.0 / target_fps : 0.0;
    /* adaptive: a game steadily over the fixed threshold (30-40 fps under 25 ms) lists only frames well above its
     * own p50, not every frame; the list is capped per 5 s window (the summary counts the rest) */
    const double thr = (std::max)((std::max)(thr_ms, period * 1.5), adapt ? adapt_p50 * 1.5 : 0.0);
    const int over2x = period > 0.0 && ft > 2.0 * period;
    if (ft > thr || over2x) {
        n_over += ft > thr; n_2x += over2x;
        if (!(ft > thr) && adapt) { /* over 2x a target the game does not reach: counted, not listed */ }
        else if (lines_s++ < lines_cap) {
            char cpu[32] = "";
            if (cpu_ms >= 0.0) snprintf(cpu, sizeof cpu, " (cpu %.1f)", cpu_ms);
            port_log_async(1, "[hitch] %.1f ms%s (prev %.1f) | game %.1f%s limiter %.1f extras %.1f sync %.1f guestwait %.1f"
                            " (spin %.1f sleep %.1f lwm %.1f lwc %.1f, top 0x%08X %.1f) pad %.2f on-rsx %.1f"
                            " | rsx-iv %.1f present %.1f (acquire %.1f gpu-wait %.1f dlss %.1f) fifo-idle %.1f label %.1f/%ld zcull %.1f/%ld"
                            " hard-sync %.1f/%ld submits %ld rsx-limit %.1f pipe %.1f/%ld tex %.1f/%ld (max %.1f)"
                            " | guest threads on rsx: ring %.1f/%ld av-flush %.1f/%ld | audio-wait %.1f | present-iv %.1f/%ld\n",
                    ft, over2x ? " >2x" : "", prev_ft, game, cpu, ms[PH_LIMIT], ms[PH_TICK], ms[PH_SYNC], ws_ms,
                    ws_spin, ws_sleep, ws_lwm, ws_lwc, top_lr, top_ms, ms[PH_PAD], ms[PH_MAINRSX],
                    mxms[PH_RSX], ms[PH_PRESENT], ms[PH_ACQUIRE], ms[PH_GPUWAIT], ms[PH_DLSS], ms[PH_FIFOIDLE],
                    ms[PH_LABEL], cnt[PH_LABEL], ms[PH_ZCULL], cnt[PH_ZCULL], ms[PH_HARDSYNC], cnt[PH_HARDSYNC], cnt[PH_SUBMIT],
                    ms[PH_RSXLIMIT], ms[PH_PIPE], cnt[PH_PIPE],
                    ms[PH_TEX], cnt[PH_TEX], mxms[PH_TEX], ms[PH_RING], cnt[PH_RING], ms[PH_AVFLUSH], cnt[PH_AVFLUSH],
                    ms[PH_AUDIO], mxms[PH_PRESENT_IV], cnt[PH_PRESENT_IV]);
            if (oc_line[0]) port_log_async(1, "%s", oc_line);
            if (spike_on) {
                /* [spike]: every timed contributor of this frame, largest first, then the event counts. RSX/GPU
                 * entries overlap the main thread's waits (they are what it waited for), so they do not add up. */
                struct { const char* n; double v; long c; uint32_t lr; } e[32];
                int ne = 0;
#define PH_SPK(name, val, count) do { e[ne].n = name; e[ne].v = (val); e[ne].c = (count); e[ne].lr = 0; ne++; } while (0)
                PH_SPK("game(ppu)", game, -1);
                for (int t = 0; t < 3; t++)
                    if (t3_lr[t]) { e[ne].n = "wait@"; e[ne].v = t3_ms[t]; e[ne].c = -1; e[ne].lr = t3_lr[t]; ne++; }
                PH_SPK("gpu-busy", ms[PH_GPU], cnt[PH_GPU]);
                PH_SPK("spu-jobs(lane-sum)", spu_ms, spu_runs);
                PH_SPK("rsx-fifo-idle", ms[PH_FIFOIDLE], -1);
                PH_SPK("present", ms[PH_PRESENT], -1);
                PH_SPK("gpu-wait", ms[PH_GPUWAIT], cnt[PH_GPUWAIT]);
                PH_SPK("dlss", ms[PH_DLSS], -1);
                PH_SPK("readback", ms[PH_READBACK], cnt[PH_READBACK]);
                PH_SPK("blit", ms[PH_BLIT], cnt[PH_BLIT]);
                PH_SPK("tex-upload", ms[PH_TEX], cnt[PH_TEX]);
                PH_SPK("pipe-compile", ms[PH_PIPE], cnt[PH_PIPE]);
                PH_SPK("zcull-read", ms[PH_ZCULL], cnt[PH_ZCULL]);
                PH_SPK("hard-sync", ms[PH_HARDSYNC], cnt[PH_HARDSYNC]);
                PH_SPK("label", ms[PH_LABEL], cnt[PH_LABEL]);
                PH_SPK("submit", ms[PH_SUBMIT], cnt[PH_SUBMIT]);
                PH_SPK("av-flush", ms[PH_AVFLUSH], cnt[PH_AVFLUSH]);
                PH_SPK("ring", ms[PH_RING], cnt[PH_RING]);
                PH_SPK("audio-wait", ms[PH_AUDIO], -1);
#undef PH_SPK
                std::sort(e, e + ne, [](const auto& a, const auto& b) { return a.v > b.v; });
                char top[640]; size_t o = 0;
                for (int i = 0; i < ne && o < sizeof top - 64; i++) {
                    if (e[i].v < 0.05) break;
                    if (e[i].lr) o += snprintf(top + o, sizeof top - o, "%s%s0x%08X %.1f", i ? ", " : "", e[i].n, e[i].lr, e[i].v);
                    else if (e[i].c >= 0) o += snprintf(top + o, sizeof top - o, "%s%s %.1f/%ld", i ? ", " : "", e[i].n, e[i].v, e[i].c);
                    else o += snprintf(top + o, sizeof top - o, "%s%s %.1f", i ? ", " : "", e[i].n, e[i].v);
                }
                char jobs[384] = ""; size_t jo = 0;
                for (int t = 0; t < 4 && j4_img[t] >= 0 && jo < sizeof jobs - 48; t++) {
                    const char* tg = port_hitch_job_tag(j4_img[t]);
                    jo += snprintf(jobs + jo, sizeof jobs - jo, "%simg %d%s%s %.1f/%ld", t ? ", " : "", j4_img[t],
                                   *tg ? ":" : "", tg, j4_ms[t], j4_runs[t]);
                }
                if (ncls && jo < sizeof jobs - 48) {
                    jo += snprintf(jobs + jo, sizeof jobs - jo, " | spu by class:");
                    for (int c = 0; c < ncls && jo < sizeof jobs - 32; c++)
                        jo += snprintf(jobs + jo, sizeof jobs - jo, " %s %.1f/%ld", cls_n[c], cls_ms[c], cls_runs[c]);
                }
                port_log_async(1, "[spike] %.1f ms | top: %s | counts: draws %ld (instanced clauses %ld) submits %ld zcull-forced %ld ads-kicks %ld"
                                  " tex-uploads %ld (same-slot %ld) readbacks %ld blits %ld render-passes %ld barriers %ld | spu top jobs: %s\n",
                        ft, top, cnt[PH_DRAW], cnt[PH_INSTDRAW], cnt[PH_SUBMIT], cnt[PH_ZFORCE], cnt[PH_ADSKICK], cnt[PH_TEX], cnt[PH_REUPLOAD],
                        cnt[PH_READBACK], cnt[PH_BLIT], cnt[PH_RPASS], cnt[PH_BARRIER], jo ? jobs : "none timed");
                port_log_async(1, "[spike] submit reasons: bind-dma %ld av-flush %ld zcull-hint %ld zcull-hard %ld blit %ld label %ld"
                                  " ads %ld present %ld hard-sync %ld other %ld | depth scale copies: direct %ld carrier %ld\n",
                        cnt[PH_SW_BINDDMA], cnt[PH_SW_AV], cnt[PH_SW_ZHINT], cnt[PH_SW_ZHARD], cnt[PH_SW_BLIT], cnt[PH_SW_LABEL],
                        cnt[PH_SW_ADS], cnt[PH_SW_PRESENT], cnt[PH_SW_HARD], cnt[PH_SW_OTHER], cnt[PH_DSDIRECT], cnt[PH_DSCARRIER]);
                if (ts_n) {
                    const double rec = (std::max)(0.0, ts[TS_TOTAL] - ts[TS_CONV] - ts[TS_HEAP] - ts[TS_MM] - ts[TS_CS]);
                    const double xrec = (std::max)(0.0, tsx[TS_TOTAL] - tsx[TS_CONV] - tsx[TS_HEAP] - tsx[TS_MM] - tsx[TS_CS]);
                    port_log_async(1, "[spike] tex-upload %.1f ms/%ld (conv %.1f / heap-wait %.1f / mm-protect %.1f / cs-compile %.1f"
                                      " / rec %.1f) %.1f MB, %ld parallel, %ld heap grows | longest %.1f ms (conv %.1f heap %.1f mm %.1f"
                                      " cs %.1f rec %.1f, %.0f KB)\n",
                            ts[TS_TOTAL], ts_n, ts[TS_CONV], ts[TS_HEAP], ts[TS_MM], ts[TS_CS], rec, ts_mb, ts_par, ts_grows,
                            tsx[TS_TOTAL], tsx[TS_CONV], tsx[TS_HEAP], tsx[TS_MM], tsx[TS_CS], xrec, tsx_kb);
                }

            }
        } else dropped++;
    }
    /* own gate and cap, independent of the [hitch] threshold, its line cap and PORT_SPIKE_LOG */
    if (cause_now && ncp > 0 && cause_lines++ < 10) {
        char cs[512]; size_t co = 0;
        for (int i = 0; i < ncp && i < 3 && co < sizeof cs - 96; i++) {
            if (i && cp[i].v < 0.05) break;
            const char* sep = i == 0 ? "" : i == 1 ? " | then " : ", ";
            if (cp[i].lr) co += snprintf(cs + co, sizeof cs - co, "%s%s@0x%08X %.1f", sep, cp[i].n, cp[i].lr, cp[i].v);
            else co += snprintf(cs + co, sizeof cs - co, "%s%s %.1f", sep, cp[i].n, cp[i].v);
            if (i == 0) co += snprintf(cs + co, sizeof cs - co, " (%.0f%%)", ft > 0.0 ? cp[0].v * 100.0 / ft : 0.0);
        }
        char jm[64] = "none";
        if (jmax_img >= 0) {
            const char* tg = port_hitch_job_tag((int)jmax_img);
            snprintf(jm, sizeof jm, "img %ld%s%s %.1f ms", jmax_img, *tg ? ":" : "", tg, jmax_ms);
        }
        char gb[24] = "n/a";
        if (cnt[PH_GPU]) snprintf(gb, sizeof gb, "%.1f", ms[PH_GPU]);
        port_log_async(1, "[spike] cause: %s | spu: frame-loop waits %.1f, lane-sum %.1f/%ld (parallel, not frame time),"
                          " longest job %s | rsx: frame-loop waits %.1f, rsx-iv %.1f fifo-idle %.1f gpu-busy %s\n",
                cs, cls_spu_wait, spu_ms, spu_runs, jm, cls_rsx_wait, mxms[PH_RSX], ms[PH_FIFOIDLE], gb);
    }
    prev_ft = ft;
    if ((double)(now - sum_t0) >= k * 5e9 && !win.empty()) {
        std::vector<float> s(win);
        std::sort(s.begin(), s.end());
        const size_t n = s.size();
        const float p50 = s[n / 2], p99 = s[(std::min)(n - 1, (n * 99) / 100)], mx = s[n - 1];
        adapt_p50 = p50;
        double sd = 0.0, mean = 0.0;
        for (float v : s) mean += v;
        mean /= (double)n;
        for (float v : win) sd += (v - mean) * (v - mean);
        const double dn = (double)n;
        char extra[64] = "";
        if (dropped) snprintf(extra, sizeof extra, " (%u lines not shown)", dropped);
        char gpu_s[48] = "n/a";
        if (sm_gpu_n) snprintf(gpu_s, sizeof gpu_s, "%.1f (cb-sum %.1f)", sm_gpu / dn, sm_gpuraw / dn);
        /* rsx::thread CPU split (PORT_RSX_CPU_PROF): decode = RC_FIFO minus the FIFO-empty and label waits it holds */
        char rcpu_s[384] = "";
        if (g_port_rcpu.tid && rc_fs_win) {
            const double rc_scale = (double)rc_fl_win / (double)rc_fs_win;   /* 1 when every frame is sampled */
            double r[RC_COUNT], tot = 0.0;
            for (int i = 0; i < RC_COUNT; i++) {
                r[i] = (double)rc_win[i] / (k * 1e6) / dn * rc_scale;
                tot += r[i];
            }
            const double idle = (std::min)(r[RC_FIFO], sm_fifo / dn);
            const double label = (std::min)(r[RC_FIFO] - idle, sm_label / dn);
            const double decode = r[RC_FIFO] - idle - label;
            const double busy = tot - idle - label - r[RC_READBACK] - r[RC_PRESENT];
            const double dpf = sm_draw / dn;
            snprintf(rcpu_s, sizeof rcpu_s,
                     " | rsx-cpu per frame: work %.1f (%.1f us/draw) = decode %.2f state %.2f shader %.2f vertex %.2f tex %.2f surface %.2f"
                     " draw %.2f zcull %.2f submit %.2f blit %.2f; present %.2f readback %.2f label %.2f idle %.2f",
                     busy, dpf > 0.0 ? busy * 1000.0 / dpf : 0.0, decode, r[RC_STATE], r[RC_SHADER], r[RC_VERTEX], r[RC_TEXTURE],
                     r[RC_SURFACE], r[RC_DRAW], r[RC_ZCULL], r[RC_SUBMIT], r[RC_BLIT], r[RC_PRESENT], r[RC_READBACK], label, idle);
        }
        char why_s[320];
        {
#define PH_W(c) (sm_why[(c) - PH_DSDIRECT] / dn)
            snprintf(why_s, sizeof why_s, " | submit reasons per frame: bind-dma %.1f av-flush %.1f zcull-hint %.1f zcull-hard %.1f blit %.1f"
                     " label %.1f ads %.1f present %.1f hard-sync %.1f other %.1f | depth scale copies direct %.1f carrier %.1f",
                     PH_W(PH_SW_BINDDMA), PH_W(PH_SW_AV), PH_W(PH_SW_ZHINT), PH_W(PH_SW_ZHARD), PH_W(PH_SW_BLIT), PH_W(PH_SW_LABEL),
                     PH_W(PH_SW_ADS), PH_W(PH_SW_PRESENT), PH_W(PH_SW_HARD), PH_W(PH_SW_OTHER), PH_W(PH_DSDIRECT), PH_W(PH_DSCARRIER));
#undef PH_W
        }
        port_log_async(1, "[hitch] 5 s: %zu frames, frame time p50 %.1f p99 %.1f max %.1f ms (sd %.2f) | over %.0f ms: %u, over 2x target: %u%s"
                          " | per frame: game %.1f (cpu %.1f) guestwait %.1f on-rsx %.2f limiter %.1f | rsx fifo-idle %.1f label %.1f zcull %.2f hard-sync %.2f"
                          " rsx-limit %.1f submits %.1f | guest threads on rsx: ring %.2f av-flush %.2f | gpu-busy %s spu-jobs(lane-sum) %.1f"
                          " draws %.0f render-passes %.0f barriers %.0f readback %.2f%s%s\n",
                n, p50, p99, mx, sqrt(sd / dn), thr, n_over, n_2x, extra,
                sm_game / dn, sm_cpu / dn, sm_gw / dn, sm_mrsx / dn, sm_lim / dn, sm_fifo / dn, sm_label / dn, sm_zcull / dn, sm_hard / dn,
                sm_rlim / dn, sm_sub / dn, sm_ring / dn, sm_av / dn, gpu_s, sm_spu / dn, sm_draw / dn, sm_rp / dn, sm_bar / dn, sm_rb / dn, rcpu_s, why_s);
        if (g_port_offcpu.on) {
            char top[1024]; double sc_ms = 0.0, hle_ms = 0.0;
            port_offcpu_top(top, sizeof top, oc_wsc, oc_wscn, oc_whle, k, 12, &sc_ms, &hle_ms);
            port_log_async(1, "[offcpu] 5 s per frame: game - cpu %.1f = faults %.2f (%.1f per frame, longest %.1f ms) + syscalls %.2f"
                              " + hle %.2f + rest %.2f | top over 5 s (ms/calls): %s\n",
                    oc_wcpu_n > 0.0 ? oc_woff / oc_wcpu_n : 0.0, oc_wflt / dn, (double)oc_wfltn / dn, (double)oc_wfltmax / (k * 1e6),
                    sc_ms / dn, hle_ms / dn,
                    (std::max)(0.0, (oc_wcpu_n > 0.0 ? oc_woff / oc_wcpu_n : 0.0) - (oc_wflt + sc_ms + hle_ms) / dn), top);
            memset(oc_wsc, 0, sizeof oc_wsc); memset(oc_wscn, 0, sizeof oc_wscn); memset(oc_whle, 0, sizeof oc_whle);
            oc_wflt = oc_woff = oc_wcpu_n = 0.0; oc_wfltn = 0; oc_wfltmax = 0;
            /* SPU reservation-bitmap stores (cf. Killzone 2 port #121: sticky marks -> notifications nobody needs) */
            uint32_t cm = 0, ch = 0, cl = 0;
            if (g_port_offcpu.coh_stats) g_port_offcpu.coh_stats(&cm, &ch, &cl);
            port_log_async(1, "[offcpu] coh 5 s: frame-loop stores to SPU-marked lines %u (%.0f per frame), %.3f ms per frame"
                              " (lock wait %.3f), took a live SPU reservation %u, wasted %u | lines marked %u, holders %u, live now %u\n",
                    g_port_offcpu.coh_n, (double)g_port_offcpu.coh_n / dn, (double)g_port_offcpu.coh_ticks / (k * 1e6) / dn,
                    (double)g_port_offcpu.coh_lock_ticks / (k * 1e6) / dn, g_port_offcpu.coh_live,
                    g_port_offcpu.coh_n - g_port_offcpu.coh_live, cm, ch, cl);
            g_port_offcpu.coh_n = g_port_offcpu.coh_live = 0; g_port_offcpu.coh_ticks = g_port_offcpu.coh_lock_ticks = 0;
        }
        if (cause_on && ctally_frames) {
            std::sort(ctally, ctally + nctally, [](const cause_tally& a, const cause_tally& b) { return a.c > b.c; });
            char ts[640]; size_t to = 0;
            for (int c = 0; c < nctally && to < sizeof ts - 64; c++)
                to += snprintf(ts + to, sizeof ts - to, "%s%s %u (avg %.1f ms)", c ? ", " : "", ctally[c].n, ctally[c].c,
                               ctally[c].ms / (double)ctally[c].c);
            port_log_async(1, "[spike] causes 5 s: %u frames >= %.0f ms, largest frame-loop part: %s (PORT_SPIKE_CAUSE=0 off)\n",
                    ctally_frames, cause_ms, ts);
        }
        if (sm_ts_n) {
            const double rec = (std::max)(0.0, sm_ts[TS_TOTAL] - sm_ts[TS_CONV] - sm_ts[TS_HEAP] - sm_ts[TS_MM] - sm_ts[TS_CS]);
            const double xrec = (std::max)(0.0, sm_tsx[TS_TOTAL] - sm_tsx[TS_CONV] - sm_tsx[TS_HEAP] - sm_tsx[TS_MM] - sm_tsx[TS_CS]);
            port_log_async(1, "[spike] tex-upload 5 s: %.1f ms/%ld (conv %.1f / heap-wait %.1f / mm-protect %.1f / cs-compile %.1f"
                              " / rec %.1f) %.1f MB, %ld parallel (RSX_TEX_PAR_CONV), %ld heap grows | longest %.1f ms (conv %.1f"
                              " heap %.1f mm %.1f cs %.1f rec %.1f, %.0f KB)\n",
                    sm_ts[TS_TOTAL], sm_ts_n, sm_ts[TS_CONV], sm_ts[TS_HEAP], sm_ts[TS_MM], sm_ts[TS_CS], rec, sm_ts_mb, sm_ts_par,
                    sm_ts_grows, sm_tsx[TS_TOTAL], sm_tsx[TS_CONV], sm_tsx[TS_HEAP], sm_tsx[TS_MM], sm_tsx[TS_CS], xrec, sm_tsx_kb);
        }
        for (int i = 0; i < TS_N; i++) { sm_ts[i] = 0.0; sm_tsx[i] = 0.0; }
        sm_ts_mb = sm_tsx_kb = 0.0; sm_ts_n = sm_ts_par = sm_ts_grows = 0;
        nctally = 0; ctally_frames = 0; cause_lines = 0;
        sm_game = sm_gw = sm_cpu = sm_fifo = sm_label = sm_zcull = sm_hard = sm_rlim = sm_sub = sm_lim = 0.0;
        sm_mrsx = sm_ring = sm_av = 0.0;
        for (int i = 0; i < RC_COUNT; i++) rc_win[i] = 0;
        rc_fl_win = rc_fs_win = 0;
        sm_gpu = sm_gpuraw = sm_spu = sm_draw = sm_rb = sm_rp = sm_bar = 0.0; sm_gpu_n = 0;
        for (double& w : sm_why) w = 0.0;
        win.clear(); n_over = n_2x = dropped = n_disc = lines_s = 0;
        sum_t0 = now;
    }
}
#endif /* PORT_HITCH_IMPLEMENTATION */

#endif /* PORT_HITCH_H */
