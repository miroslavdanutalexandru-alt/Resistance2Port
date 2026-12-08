/*
 * R2_NATIVE: native-renderer run markers (tmp NATIVE_RE.md §6.1 Sprint 1, §9).
 *
 * Around every record-run callback of the bucket dispatcher 005A6458 (cb(records, n), kind 2) the hooks in
 * tools\hooks\r2.json write two NV4097 NO_OPERATION packets into the game's own command buffer:
 *
 *   begin: 0x40000000 | 5 << 18 | 0x0100, 'NATV', 1 << 31 | cap << 30 | bucket << 16 | run, emitter (the callback's
 *          address), seq, frame. With R2_FIFO_DIFF capturing this frame cap = 1 and seq / frame are the callback's
 *          fifodiff_index.csv seq and frame (else 0), so the oracle's passes join the FIFO-diff records.
 *   end:   0x40000000 | 2 << 18 | 0x0100, 'NATV', 0 << 31 | bucket << 16 | run
 *
 * The RSX side (VKR2Native.cpp, R2_NATIVE as well) sees them in FIFO order between the run's draws. The game's own
 * NOPs carry 0 or 0xDEADxxxx; only 'NATV' followed by a payload is a marker.
 *
 *   R2_NATIVE=0 / unset   off (default): each hook is one predicted branch on g_r2nv_on, nothing is written
 *   R2_NATIVE=1           markers only (Sprint 1: nothing is replaced yet)
 *   R2_NATIVE=shadow      markers + the shadow-mode oracle on the RSX side
 *   R2_NATIVE_BUCKETS=<list>   optional: only these bucket ids, e.g. "0x11,0x12,0x42-0x4B" (default all)
 *
 * The markers take 36 bytes of the command buffer per run. When the space between current and end is short they
 * are skipped (never the guest's reserve callback): the end marker only follows a written begin marker.
 */
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include "ppu_recomp.h"

extern "C" int g_r2nv_on;
int g_r2nv_on = 0;

namespace {

uint8_t g_buckets[256];     /* 1 = mark runs of this bucket */
uint32_t g_run = 0;         /* running run id (16 bits on the wire) */
uint32_t g_open_bucket = ~0u;
uint32_t g_open_run = 0;

inline uint32_t ld32(uint32_t ea) { const uint8_t* p = vm_base + ea; return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
inline void st32(uint32_t ea, uint32_t v) { uint8_t* p = vm_base + ea; p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }

/* the game's gcm context {begin, end, current, callback}: R30-0x7FEC is the TOC slot holding the address of the
   current-context pointer, so the context is [[R30-0x7FEC]] and current is [[[R30-0x7FEC]]+8]
   (005A6458 at 005A67FC..005A6830 and 005A6838..: lwz r7,-0x7FEC(r30); lwz r8,0(r7); lwz r29,8(r8)) */
inline bool ea_ok(uint32_t a) { return a >= 0x10000 && a < 0xF0000000u && !(a & 3); }
uint32_t ctx_ea(uint32_t r30)
{
    if (r30 < 0x10000 + 0x7FEC) return 0;
    const uint32_t pp = ld32(r30 - 0x7FEC);
    if (!ea_ok(pp)) return 0;
    const uint32_t c = ld32(pp);
    return ea_ok(c) ? c : 0;
}

bool emit(uint32_t r30, const uint32_t* w, uint32_t n)
{
    const uint32_t c = ctx_ea(r30);
    if (!c) return false;
    const uint32_t beg = ld32(c + 0), end = ld32(c + 4), cur = ld32(c + 8);
    if (!ea_ok(cur) || cur < beg || cur + 4 * n > end || cur + 4 * n < cur) return false;
    for (uint32_t i = 0; i < n; i++) st32(cur + 4 * i, w[i]);
    st32(c + 8, cur + 4 * n);
    return true;
}

void parse_buckets(const char* s)
{
    memset(g_buckets, 0, sizeof g_buckets);
    while (s && *s) {
        char* e = nullptr;
        unsigned long a = strtoul(s, &e, 0), b = a;
        if (e == s) break;
        if (*e == '-') { const char* t = e + 1; b = strtoul(t, &e, 0); if (e == t) b = a; }
        for (unsigned long i = a; i <= b && i < 256; i++) g_buckets[i] = 1;
        s = e;
        while (*s == ',' || *s == ' ' || *s == ';') s++;
    }
}

struct Init {
    Init()
    {
        const char* e = getenv("R2_NATIVE");
        if (!e || !*e || *e == '0' || !_stricmp(e, "off")) return;
        memset(g_buckets, 1, sizeof g_buckets);
        if (const char* b = getenv("R2_NATIVE_BUCKETS")) if (*b) parse_buckets(b);
        g_r2nv_on = 1;
    }
} s_init;

} // namespace

extern "C" int g_r2fd_on;
extern "C" uint32_t r2fd_cur_seq(uint32_t* frame);   /* r2_fifodiff.cpp */

/* 005A6458, before / after a record-run callback cb(records, n) (kind 2; R_24 bucket, R_7 the callback's OPD). The
   begin hook runs after r2fd_cb, so the FIFO-diff callback seq is known. */
extern "C" void r2nv_run(ppu_context* ctx, uint32_t begin, uint32_t bucket, uint32_t opd, uint32_t r30)
{
    (void)ctx;
    const uint32_t b = bucket & 0xFF;
    if (begin) {
        g_open_bucket = ~0u;
        if (bucket > 0x3FFF || !g_buckets[b]) return;
        const uint32_t run = g_run++ & 0xFFFF;
        const uint32_t emitter = (opd >= 0x10000 && !(opd & 3)) ? ld32(opd) : 0;
        uint32_t fd_frame = 0;
        const uint32_t seq = g_r2fd_on ? r2fd_cur_seq(&fd_frame) : 0;
        const uint32_t w[6] = { 0x40000000u | 5u << 18 | 0x0100u, 0x4E415456u, 1u << 31 | (seq ? 1u << 30 : 0u) | bucket << 16 | run,
                                emitter, seq, fd_frame };
        if (emit(r30, w, 6)) { g_open_bucket = bucket; g_open_run = run; }
    } else {
        if (g_open_bucket != bucket) return;
        g_open_bucket = ~0u;
        const uint32_t w[3] = { 0x40000000u | 2u << 18 | 0x0100u, 0x4E415456u, bucket << 16 | g_open_run };
        emit(r30, w, 3);
    }
}
