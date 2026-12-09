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
 *   R2_NATIVE=shadow      markers + the shadow-mode oracle on the RSX side; with R2_FIFO_DIFF capturing, also the S2a
 *                         word-oracle records <R2_FIFO_DIFF dir>\ncs_f<frame>.txt for the bucket 2/4 tie runs
 *                         (NATIVE_RE §9.8 2a/2b; checked by tools\diag\word_oracle.py), and since slice 2 the
 *                         bucket 0x13 / 0x14 tie runs of 00670A78 (+ its 0066B9D4 handoff) / 0066E324 (§9.11), the
 *                         0x34 / 0x35 tie runs of 00671B88 (+ 00671000) / 0066D830 (§9.14) and the moby bucket 0x30
 *                         runs of 0069C6C4 (§9.15), and the
 *                         shrub / foliage runs (buckets 3 / 5, 0x11, 0x12, 0x20, 0x21, 0x26, 0x2E, 0x32, 0x33, 0x42-0x44;
 *                         §12, r2_native_shrub.cpp; 0x2A not modelled)
 *   R2_NATIVE_BUCKETS=<list>   optional: only these bucket ids, e.g. "0x11,0x12,0x42-0x4B" (default all)
 *   R2_NATIVE_RECORD=<dir>     shadow: records for every tie run (implies R2_NATIVE_EMIT), keyed by an own seq
 *                         0x80000000 | n that the markers carry (cap = 1) instead of the FIFO-diff seq; the RSX side keeps
 *                         those of the cpu-replay capture frame (NATIVE_RE §9.10). The ncs_f text still uses the FIFO-diff seq.
 *
 * The markers take 36 bytes of the command buffer per run. When the space between current and end is short they
 * are skipped (never the guest's reserve callback): the end marker only follows a written begin marker.
 */
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <cstdarg>
#include <cmath>
#include <mutex>
#include <atomic>
#include <string>
#include <vector>
#include <map>
#include <set>
#include <unordered_map>
#include <array>
#include "ppu_recomp.h"
#include "r2_native_rec.h"

extern "C" int g_r2nv_on;
int g_r2nv_on = 0;
static int g_r2nv_shadow = 0;   /* R2_NATIVE=shadow: also write the S2a ncs_f<frame>.txt word-oracle records */
static int g_r2nv_emit = 0;     /* + R2_NATIVE_EMIT=1: also hand the records to the RSX side (r2nv_push_run, r2_native_rec.h) */
static int g_r2nv_record = 0;   /* + R2_NATIVE_RECORD=<dir>: records for every run, own seq (the RSX keeps the capture frame's) */
static int g_r2nv_mark = 0;     /* R2_NATIVE set: the NATV begin / end markers are written */
extern "C" int g_r2nv_vfy;
int g_r2nv_vfy = 0;             /* R2_NATIVE_VERIFY=1: every predicted run is checked live (r2_native_verify.cpp) */
extern "C" void r2nv_vfy_begin(uint32_t bucket, uint32_t emitter);
extern "C" void r2nv_vfy_pred(int ok, uint32_t draws, const char* body, size_t len);
extern "C" void r2nv_vfy_put0(uint32_t ctx, uint32_t cur0);
extern "C" void r2nv_vfy_end(uint32_t bucket, uint32_t ctx, uint32_t cur1);
static std::atomic<uint32_t> g_rec_seq{0};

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
        const bool nat = e && *e && *e != '0' && _stricmp(e, "off");
        if (const char* v = getenv("R2_NATIVE_VERIFY")) g_r2nv_vfy = *v && *v != '0';
        if (!nat && !g_r2nv_vfy) return;
        memset(g_buckets, 1, sizeof g_buckets);
        if (const char* b = getenv("R2_NATIVE_BUCKETS")) if (*b) parse_buckets(b);
        g_r2nv_on = 1;
        if (!nat) return;   /* R2_NATIVE_VERIFY alone: predictors + live check, no markers in the guest FIFO */
        g_r2nv_mark = 1;
        g_r2nv_shadow = !_stricmp(e, "shadow");
        if (const char* m = getenv("R2_NATIVE_EMIT")) g_r2nv_emit = g_r2nv_shadow && *m && *m != '0';
        if (const char* r = getenv("R2_NATIVE_RECORD")) if (g_r2nv_shadow && *r) g_r2nv_record = g_r2nv_emit = 1;
    }
} s_init;

} // namespace

extern "C" int g_r2fd_on;
extern "C" uint32_t r2fd_cur_seq(uint32_t* frame);   /* r2_fifodiff.cpp */
extern "C" const char* r2fd_dir(void);               /* r2_fifodiff.cpp: the R2_FIFO_DIFF folder */

void func_00693C00(ppu_context* ctx);   /* tie world-view rows: out[16] = f(r4 view 4x4, r5 inst+0x80 3x4) (pure leaf) */

namespace {

/* ---- S2a word oracle: descriptor records for the bucket 2/4 tie pre-pass callback 0066B024 (NATIVE_RE §9.8 2a/2b) ----
 * Written only with R2_NATIVE=shadow, in R2_FIFO_DIFF capture frames: <R2_FIFO_DIFF dir>\ncs_f<frame>.txt. For every
 * guest draw the callback will emit, the tokens are the NV4097 words the run's records imply, computed from the same
 * guest data the callback reads (and the lifted 00693C00 for c[25..27]); nothing is written to guest memory except the
 * 00693C00 output / red zone in free stack below r1. The checker (tools\diag\word_oracle.py) compares them with the
 * FIFO. RE: 0066B024 (q16\dec10.c), 00668328 / 00668194 (dec9.c), 00664B54 (dec2.c), 00AD74F4. */
inline uint16_t ld16(uint32_t ea) { const uint8_t* p = vm_base + ea; return (uint16_t)(p[0] << 8 | p[1]); }
inline uint8_t ld8(uint32_t ea) { return vm_base[ea]; }

struct NcsFile {
    FILE* f = nullptr;
    uint32_t frame = 0xFFFFFFFFu;
} g_ncs;

void ncs_open(uint32_t frame)
{
    if (g_ncs.frame == frame && g_ncs.f) return;
    if (g_ncs.f) { fclose(g_ncs.f); g_ncs.f = nullptr; }
    g_ncs.frame = frame;
    char path[512];
    snprintf(path, sizeof path, "%s\\ncs_f%06u.txt", r2fd_dir(), frame);
    g_ncs.f = fopen(path, "w");
    if (g_ncs.f) fputs("# R2NCS 1\n", g_ncs.f);
}

void tok(std::string& s, const char* fmt, ...)
{
    char b[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    s += ' ';
    s += b;
}

void tok_c(std::string& s, uint32_t n, const uint32_t* v)
{
    tok(s, "c%u=%08X,%08X,%08X,%08X", n, v[0], v[1], v[2], v[3]);
}

/* run state the callback has written so far (emitted as tokens on every draw, so per-draw coverage holds) */
struct NcsState {
    bool has_1690 = false, has_181c = false, has_1834 = false, has_183c = false;
    uint32_t r1738 = 0, r1690 = 0, r181c = 0, r1820 = 0, r1834 = 0, r183c = 0;
    /* every transform constant the run has written, in FIFO order (later writes win: the flag-change VP upload's
       constants come after the prologue c20 and before the record's c16/c17/c21/c24/c25-27/c32-35) */
    std::map<uint32_t, std::array<uint32_t, 4>> c;
    /* flag-change state (006B6F5C vertex formats, 00A927D8 VP, 00A931B4 FP): registers written in this run */
    std::map<uint32_t, uint32_t> reg;
    uint32_t vpw_n = 0, vpw_h = 0;  /* the last VP upload of the run: instructions, FNV-1a of its 0B80 words */
    bool has_vpw = false, fp_unp = false;
    /* constants the run wrote with values the model cannot know (moby guppy bones from the SPU): not in c */
    std::set<uint32_t> cunk;
    void setc(uint32_t id, const uint32_t* v) { auto& a = c[id]; memcpy(a.data(), v, 16); cunk.erase(id); }
    void unkc(uint32_t id) { c.erase(id); cunk.insert(id); }
};

/* 006B6F5C(gctx, tab, n, mask): 1740+4*i = fmt for the masked entries, then 1740+4*i = 2 for ((old | 7) & ~new) */
void ncs_va_formats(NcsState& st, uint32_t tab, uint32_t n, uint32_t mask, uint16_t& va_mask)
{
    uint64_t now = 0;
    for (uint32_t j = 0; j < n; j++) {
        const uint32_t e = tab + 4 * j, i = ld8(e) & 0x3F;
        const uint64_t bit = i < 32 ? (uint64_t)(1u << i) : 0; /* slw: shift amounts 32-63 give 0 */
        if (!(mask & bit)) continue;
        now |= bit;
        st.reg[0x1740 + 4 * i] = (uint32_t)ld8(e + 2) << 4 | (uint32_t)ld8(e + 3) << 8 | ld8(e + 1);
    }
    uint64_t off = ((uint64_t)va_mask | 7) & ~now;
    va_mask = (uint16_t)now;
    for (uint32_t i = 0; off; i++, off >>= 1)
        if (off & 1) st.reg[0x1740 + 4 * i] = 2;
}

/* 00A927D8(gctx, vp): 1E9C = slot, ucode in 0B80 bursts, 1EA0 = slot, 1FF0/1FF4, 1EF8, then the program's constants */
void ncs_vp(NcsState& st, uint32_t vp)
{
    const uint32_t ni = ld16(vp), slot = ld16(vp + 2), code = vp + ld16(vp + 0x12);
    st.reg[0x1E9C] = slot;
    uint32_t h = 2166136261u;
    for (uint32_t w = 0; w < ni * 4; w++) {
        const uint32_t v = ld32(code + 4 * w);
        for (int b = 3; b >= 0; b--) { h ^= (v >> (8 * b)) & 0xFF; h *= 16777619u; }
    }
    st.vpw_n = ni; st.vpw_h = h; st.has_vpw = true;
    st.reg[0x1EA0] = slot;
    st.reg[0x1FF0] = ld32(vp + 4);
    st.reg[0x1FF4] = ld32(vp + 8);
    st.reg[0x1EF8] = ld32(vp + 0xC);
    const uint32_t nc = ld16(vp + 0x16), vals = vp + ((nc * 4 + 0x27) & ~0xFu);
    for (uint32_t j = 0; j < nc; j++) {
        uint32_t v[4];
        for (int q = 0; q < 4; q++) v[q] = ld32(vals + 16 * j + 4 * q);
        st.setc(ld32(vp + 0x18 + 4 * j), v);
    }
}

/* 00A931B4(gctx, fp): same FP -> 00A92F98 only (08E4); else 00A93104: 08E4, 1D60 = fp+8, 0B40-0B64 (TEX_COORD_CONTROL).
   08E4 is fp+0xC unless fp+0x14 != 0 (then the ucode is copied to a ring on every call: unpredictable). */
void ncs_fp(NcsState& st, uint32_t fp, uint32_t& fp_cur)
{
    if (fp != fp_cur) {
        fp_cur = fp;
        st.reg[0x1D60] = ld32(fp + 8);
        uint32_t a = ld16(fp + 6), b = (uint32_t)ld16(fp + 4) << 4;
        for (uint32_t j = 0; j < 10; j++, a >>= 1, b >>= 1) st.reg[0x0B40 + 4 * j] = (a & 1) | (b & 0x10);
    }
    if (ld32(fp + 0x14)) { st.reg.erase(0x08E4); st.fp_unp = true; }
    else st.reg[0x08E4] = ld32(fp + 0xC);
}

void ncs_bucket2(ppu_context* ctx, uint32_t bucket, uint32_t opd, uint32_t seq, uint32_t frame, uint32_t seq_rec)
{
    const uint32_t emitter = ld32(opd), toc = ld32(ld32(opd + 4) - 0x6E88);   /* the emitter's r30 = [r2-0x6E88] (0xD70F00); TOC-0x7Fxx slots are r30-relative */
    const uint32_t recs = (uint32_t)ctx->gpr[3], n = (uint32_t)ctx->gpr[4];
    static std::mutex mu;   /* 005A6458 single-threaded is unverified */
    std::lock_guard<std::mutex> lk(mu);
    if (seq) ncs_open(frame);   /* seq 0: R2_NATIVE_RECORD outside a FIFO-diff capture frame, records only */
    std::string body;
    uint32_t draws = 0;
    static std::vector<r2nv_ndraw> nd;   /* R2_NATIVE_EMIT: the same draws as records */
    nd.clear();

    const uint32_t cfg = ld32(toc - 0x7FF8);
    const uint32_t pool = ld32(cfg + 0x60);
    const bool gate = n && ld8(ld32(ld32(toc - 0x7EE0)) + 0xC80) != 0 && ld32(pool + (uint32_t)ld16(recs + 8) * 0x100 + 0xB0) != 0;
    if (gate) {
        NcsState st;
        { const uint32_t c20[4] = {0x40000000u, 0x40000000u, 0x40000000u, 0x3F800000u}; st.setc(20, c20); }
        /* the gcm context's cached VP / FP / enabled vertex arrays as the callback starts (it updates them; we track) */
        const uint32_t gctx = ld32(ld32(toc - 0x8000));
        uint32_t vp_cur = ld32(gctx + 0x60), fp_cur = ld32(gctx + 0x5C);
        uint16_t va_mask = ld16(gctx + 0x18);
        const uint32_t va_tabs = ld32(toc - 0x7ED4), va_cfg = ld32(toc - 0x7F08);
        const uint32_t vp_tab = ld32(toc - 0x7F10), fp_tab = ld32(toc - 0x7F0C);
        const uint32_t mat_base = ld32(ld32(toc - 0x7F90));
        const uint32_t rep_base = ld32(cfg + 0x6C), rep_n = ld32(cfg + 0x68);
        const uint32_t kf = ld32(toc - 0x7EDC);
        float k; memcpy(&k, &kf, 4);
        /* the deferred-patch list (00664B54): [[TOC-0x7FFC]+0x18] grows by 8 per deferred draw while < [+0x1C] */
        const uint32_t pl = ld32(toc - 0x7FFC);
        uint32_t pl_cur = ld32(pl + 0x18);
        const uint32_t pl_end = ld32(pl + 0x1C);
        uint32_t prev_flags = 0xFFFFFFFFu, prev_mat = 0xFFFFFFFFu, prev_cull = 0, leaf194 = 0;
        const uint32_t r1 = (uint32_t)ctx->gpr[1];
        const uint32_t out_ea = (r1 - 0x800) & ~0xFu;

        for (uint32_t i = 0; i < n; i++) {
            const uint32_t rec = recs + i * 0x10;
            const uint32_t flags = ld16(rec + 2) >> 12;
            const uint32_t mw = ld32(rec + 4), meshes = mw & ~0xFu, lod = mw & 0xF;
            const uint32_t idx = ld16(rec + 0xA), mask = ld16(rec + 0xC);
            const uint32_t inst = pool + (uint32_t)ld16(rec + 8) * 0x100;
            const bool rep = idx < rep_n && rep_base + idx != 0;
            std::string unp;
            if (flags != prev_flags) {
                /* 0066B024 flag change, in FIFO order: vertex formats, VP (if it changed), FP */
                ncs_va_formats(st, ld32(va_cfg + 0x44), ld32(va_cfg + 0x40), ld32(va_tabs + 4 * (flags & 7)), va_mask);
                const uint32_t vp = ld32(vp_tab + (flags & 7) * 4 + 0x10C);
                if (vp != vp_cur) { vp_cur = vp; ncs_vp(st, vp); }
                st.fp_unp = false;
                ncs_fp(st, ld32(fp_tab + flags * 4 + 0x900), fp_cur);
                if (st.fp_unp) unp = "flags"; /* 08E4 from the ring */
                leaf194 = flags & 1;
            }
            const uint32_t cull = ld16(inst + 0xEA);
            if (cull != prev_cull) { st.has_1834 = true; st.r1834 = 0x901 - cull; }
            prev_cull = cull;
            {
                ppu_context c2 = *ctx;
                c2.gpr[1] = (r1 - 0x400) & ~0xFu;
                c2.gpr[3] = out_ea;
                c2.gpr[4] = ld32(inst + 0xB0);
                c2.gpr[5] = inst + 0x80;
                func_00693C00(&c2);
                for (int j = 0; j < 3; j++) {
                    uint32_t v[4];
                    for (int q = 0; q < 4; q++) v[q] = ld32(out_ea + 16 * j + 4 * q);
                    st.setc(25 + j, v);
                }
            }
            for (int j = 0; j < 4; j++) {
                uint32_t v[4];
                for (int q = 0; q < 4; q++) v[q] = ld32(inst + 16 * j + 4 * q);
                st.setc(32 + j, v);
            }
            const uint32_t mat_idx = ld16(meshes + 0x28);
            if (mat_idx != prev_mat) {
                const uint32_t mat = mat_base + mat_idx * 0x80;
                const uint32_t m0e = ld32(mat + 0x38);
                float f; memcpy(&f, &m0e, 4);
                f *= k;
                { uint32_t c24[4] = {0, 0, 0, 0}; memcpy(&c24[2], &f, 4); st.setc(24, c24); }
                st.r183c = ((ld8(mat + 0x13) ^ 2u) >> 1) & 1; st.has_183c = true;
                if (!(flags & 4)) { const uint32_t c21[4] = {ld32(mat + 0x68), ld32(mat + 0x34), 0, 0}; st.setc(21, c21); }
                unp = "flags"; /* 00A92CDC: 1A00-1BFF + 1840-185C */
                prev_mat = mat_idx;
            }
            if (leaf194) unp = "flags"; /* 00668194 path: units 0xC / 9 / 0xB */
            prev_flags = flags;
            { const uint32_t c16[4] = {ld32(meshes + 0x30), ld32(meshes + 0x34), ld32(meshes + 0x38), 0}; st.setc(16, c16); }
            { uint32_t c17[4]; for (int j = 0; j < 4; j++) c17[j] = ld32(inst + 0xC0 + 4 * j); st.setc(17, c17); }

            uint32_t m = (leaf194 ? (mask & 0x7FFFFFFFu) : mask) << 1 | 1;
            bool first = true;
            for (uint32_t mesh = meshes; m; m >>= 1, mesh += 0x40) {
                if (!(m & 1)) continue;
                st.r1738 = ((uint32_t)ld16(mesh + 4) * 0x14 + ld32(inst + 0xD4)) & 0x7FFFFFFFu;
                if (leaf194) {
                    const uint32_t s4 = (uint32_t)ld16(mesh + 6) * 4 + ld32(inst + 0xD8);
                    st.r1690 = ((s4 - st.r1738) & 0x1FFFFFFFu) | (s4 & 0x80000000u);
                    st.has_1690 = true;
                }
                const uint32_t off = ld16(mesh + 0x10 + 4 * lod), cnt = ld16(mesh + 0x12 + 4 * lod);
                bool deferred = false;
                if (ld32(inst + 0xB4) != 0 && pl_cur < pl_end) { deferred = true; pl_cur += 8; }
                std::string d;
                char hb[32];
                snprintf(hb, sizeof hb, "d %u", draws);
                d = hb;
                tok(d, "0310=00000000"); tok(d, "0304=00000000"); tok(d, "0A70=00000001"); tok(d, "0A74=00000001");
                tok(d, "1738=%08X", st.r1738);
                if (st.has_1690) tok(d, "1690=%08X", st.r1690);
                if (!deferred) {
                    st.r181c = ld32(inst + 0xDC) & 0x1FFFFFFFu;
                    st.r1820 = (ld32(inst + 0xDC) >> 31) | 0x10u;
                    st.has_181c = true;
                } else {
                    st.has_181c = false; /* the deferred patch writes 181C/1820 later: unknown until the next direct write */
                }
                if (st.has_181c) { tok(d, "181C=%08X", st.r181c); tok(d, "1820=%08X", st.r1820); }
                if (st.has_1834) tok(d, "1834=%08X", st.r1834);
                if (st.has_183c) tok(d, "183C=%08X", st.r183c);
                for (const auto& [m, v] : st.reg) tok(d, "%04X=%08X", m, v);
                if (st.has_vpw) tok(d, "vpw=%X:%08X", st.vpw_n, st.vpw_h);
                for (const auto& [id, v] : st.c) tok_c(d, id, v.data());
                if (deferred) tok(d, "draw=05:I:?");
                else {
                    std::string r = "draw=05:I:";
                    const uint32_t base = ld32(mesh) + off;
                    if (!cnt) r += "-";
                    for (uint32_t c = 0; c < cnt; c += 256) {
                        snprintf(hb, sizeof hb, "%s%X+%X", c ? "," : "", (base + c) & 0xFFFFFFu, cnt - c < 256 ? cnt - c : 256u);
                        r += hb;
                    }
                    d += ' ';
                    d += r; /* not through tok(): its 256-byte buffer would cut long range lists */
                }
                if (first && rep) tok(d, "clr=1");
                if (first && !unp.empty()) tok(d, "unp=%s", unp.c_str());
                const bool last = (m >> 1) == 0;
                if (last && rep) tok(d, "rep=%08X", (((rep_base + idx) << 4) + 0x1000u) | 0x1000000u);
                body += d;
                body += '\n';
                if (g_r2nv_emit) {
                    r2nv_ndraw& r = nd.emplace_back();
                    memset(&r, 0, sizeof r);
                    r.flags = R2NV_D_HAS1738 | (deferred ? R2NV_D_DEFERRED : 0u) | (st.has_1690 ? R2NV_D_HAS1690 : 0u) | (st.has_181c ? R2NV_D_HAS181C : 0u) |
                              (st.has_1834 ? R2NV_D_HAS1834 : 0u) | (st.has_183c ? R2NV_D_HAS183C : 0u) |
                              (first && !unp.empty() ? R2NV_D_UNP : 0u) | (first && rep ? R2NV_D_CLR : 0u) | (last && rep ? R2NV_D_REP : 0u);
                    r.r1738 = st.r1738; r.r1690 = st.r1690; r.r181c = st.r181c; r.r1820 = st.r1820; r.r1834 = st.r1834; r.r183c = st.r183c;
                    r.rep = (((rep_base + idx) << 4) + 0x1000u) | 0x1000000u;
                    r.first = (ld32(mesh) + off) & 0xFFFFFFu;
                    r.count = cnt;
                    for (const auto& [id, v] : st.c) {
                        if (r.nc == R2NV_MAX_C) { r.flags |= R2NV_D_COVF; break; }
                        r.cid[r.nc] = (uint16_t)id; memcpy(r.cv[r.nc], v.data(), 16); r.nc++;
                    }
                }
                draws++;
                first = false;
            }
        }
    }
    if (g_r2nv_emit && seq_rec) r2nv_push_run(seq_rec, nd.data(), (uint32_t)nd.size());
    if (g_r2nv_vfy) r2nv_vfy_pred(1, draws, body.data(), body.size());
    if (!seq || !g_ncs.f) return;
    fprintf(g_ncs.f, "run seq %u bucket 0x%02X emitter 0x%08X draws %u\n%s", seq, bucket & 0xFF, emitter, draws, body.c_str());
    fflush(g_ncs.f);
}

/* ---- slice 2 (NATIVE_RE Â§9.11): tie buckets 0x13 (00670A78, its flags&8 handoff 0066B9D4) and 0x14 (0066E324) ----
 * Same contract as ncs_bucket2: tokens for every guest draw the callback will emit, computed from the guest data the
 * callback reads, nothing written to guest memory. Differences from slice 1: every register word goes through one map
 * (NcsState::reg, also handed to the RSX side as wm/wv), the 006B7E4C CALL block and the 006B7EBC 7-word packet are
 * decoded from guest memory with a generic NV4097 parser, and the FP constant patches are simulated on an overlay so the
 * ring copy 00A92F98 makes (08E4 unpredictable) can be checked by content (R2NV_D_FPH). Texture binds (00A92CDC:
 * 1A00-1BFF, 1840-185C) are tracked against the gcm context's caches and mark the next draw unp=flags.
 * RE: q16\dec10.c (00670A78, 0066E324), dec13.c (0066F3A4, 006692E8, 00667D98, 00ADE73C, 006B7EBC, 006B7E4C, 0064D8F0,
 * 00ADE680), dec14.c (0066B9D4, 0066C6CC, 006686E0, 00668474, 00668010), dec15.c (00ADE858), dec12.c (00A93104,
 * 00A92F98), native\dec9.c (00668194), NCS_MAP_0x13.md, NATIVE_RE Â§9.9 (exact maths). */
struct S2 {
    NcsState st;
    uint32_t toc = 0, tocp = 0, gctx = 0;
    uint32_t mat_s = 0, mat_base = 0, fp_tab = 0, vp_tab = 0, va_cfg = 0, cnt_tab = 0, lm_def = 0;
    uint32_t tex[15] = {};
    uint32_t vp_cur = 0, fp_cur = 0, pcache = 0;
    uint16_t va_mask = 0;
    uint32_t cload = 0;
    bool cload_ok = false;   /* the RSX's TRANSFORM_CONSTANT_LOAD pointer is known (blocks may write 1F00 without 1EFC) */
    bool unp = false;
    std::unordered_map<uint32_t, uint32_t> ov;   /* simulated FP patches: word EA -> value */
    bool fph = false;
    uint32_t fph_len = 0, fph_hash = 0;
    uint32_t pl_cur = 0, pl_end = 0;
    std::string body;
    uint32_t draws = 0;
    std::vector<r2nv_ndraw>* nd = nullptr;
    /* the callbacks' material / FP trackers (0x13: r1+0x90/0x92/0x94, 0x14: r1+0x80/0x82/0x84; both start -1/-1/0) */
    uint32_t m1 = 0xFFFF, m2 = 0xFFFF, fpc = 0;
};

inline uint32_t rotl16(uint32_t x) { return x << 16 | x >> 16; }
inline uint32_t s2_rd(const S2& s, uint32_t ea) { const auto it = s.ov.find(ea); return it != s.ov.end() ? it->second : ld32(ea); }

/* f + f as the PPU's fadds rounds it (round to nearest, no flush), in integer maths (NATIVE_RE Â§9.9) */
uint32_t f32_dbl(uint32_t x)
{
    const uint32_t e = (x >> 23) & 0xFF, sg = x & 0x80000000u;
    if (e == 0) return sg | ((x & 0x7FFFFFFFu) << 1);
    if (e < 254) return x + 0x800000u;
    if (e == 254) return sg | 0x7F800000u;
    return (x & 0x7FFFFFu) ? (x | 0x400000u) : x;
}

void s2_c(S2& s, uint32_t id, uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
    const uint32_t v[4] = {a, b, c, d};
    s.st.setc(id, v);
    s.cload = id + 1; s.cload_ok = true;
}
void s2_c_ea(S2& s, uint32_t id, uint32_t ea) { s2_c(s, id, ld32(ea), ld32(ea + 4), ld32(ea + 8), ld32(ea + 12)); }

void s2_tex(S2& s, uint32_t unit, uint32_t t)
{
    if (s.tex[unit] == t) return;
    s.tex[unit] = t;
    s.unp = true;   /* 00A92CDC: 1A00+0x20*unit .. and 1840+4*unit, not predicted */
}

/* One NV4097 register word as the RSX sees it (transform constants / program words collected as RSX loads them) */
void s2_reg(S2& s, uint32_t m, uint32_t v, uint32_t& cw, std::vector<uint32_t>& vpw, bool& vp_on)
{
    if (m == 0x0100) return;
    if (m == 0x1EFC) { s.cload = v; s.cload_ok = true; return; }
    if (m >= 0x1F00 && m < 0x1F80) {
        if (!s.cload_ok) { s.unp = true; return; }
        const uint32_t idx = s.cload * 4 + (m - 0x1F00) / 4;
        s.st.c[idx / 4][idx % 4] = v;
        cw++;
        return;
    }
    if (m == 0x1E9C) { s.st.reg[m] = v; vpw.clear(); vp_on = true; return; }
    if (m >= 0x0B80 && m < 0x0C00) { if (vp_on) vpw.push_back(v); return; }
    s.st.reg[m] = v;
}

/* Words the guest makes the RSX execute (the 006B7E4C CALL block up to its RETURN, or the 7-word 006B7EBC packet).
   Anything but plain method headers (jumps, calls, a packet running past the end) makes the rest unpredicted.
   rd(i): word i of the block (guest memory, or a copy the model made: 0x57 overlay, r2_native_overlay.cpp) */
template <class Rd>
void s2_words_rd(S2& s, Rd rd, uint32_t max, bool until_return)
{
    std::vector<uint32_t> vpw;
    bool vp_on = false;
    uint32_t i = 0;
    while (i < max) {
        const uint32_t h = rd(i);
        if ((h & 0xFFFF0003u) == 0x00020000u) { if (!until_return) s.unp = true; break; }   /* RETURN */
        /* JUMP / old JUMP / CALL, bits 16-17 / 31, another subchannel: not followed */
        if ((h & 3) || (h & 0xA003E000u)) { s.unp = true; break; }
        const uint32_t m0 = h & 0x1FFCu, cnt = (h >> 18) & 0x7FFu;
        const bool ni = (h & 0x40000000u) != 0;
        i++;
        if (i + cnt > max) { s.unp = true; break; }
        uint32_t cw = 0;
        for (uint32_t j = 0; j < cnt; j++) s2_reg(s, ni ? m0 : m0 + 4 * j, rd(i + j), cw, vpw, vp_on);
        if (cw & 3) s.unp = true;   /* a partial constant: the other components are the RSX's, not tracked */
        s.cload += cw / 4;
        i += cnt;
    }
    if (until_return && i >= max) s.unp = true;
    if (vp_on) {
        uint32_t hsh = 2166136261u;
        for (uint32_t v : vpw)
            for (int b = 3; b >= 0; b--) { hsh ^= (v >> (8 * b)) & 0xFF; hsh *= 16777619u; }
        s.st.vpw_n = (uint32_t)vpw.size() / 4; s.st.vpw_h = hsh; s.st.has_vpw = true;
    }
}
void s2_words(S2& s, uint32_t ea, uint32_t max, bool until_return)
{
    s2_words_rd(s, [ea](uint32_t i) { return ld32(ea + 4 * i); }, max, until_return);
}

/* 006B7E4C(p): CALL the prebuilt block p (its entry becomes the context's +0x60, the packet cache resets) */
void s2_call(S2& s, uint32_t p)
{
    const uint32_t entry = ld32(s.tocp - 0x8000) + p * 8;
    s.vp_cur = entry;
    s.pcache = 0xFFFFFFFFu;
    s2_words(s, ld32(entry) + 4 * (uint32_t)ld16(entry + 4), 4096, true);
}

/* 006B7EBC(sel): the 7-word packet sel of the current block's table, when it is not the cached one */
void s2_packet(S2& s, uint32_t sel)
{
    if (sel == s.pcache) return;
    s2_words(s, ld32(s.vp_cur) + sel * 0x20, 7, false);
    s.pcache = sel;
}

/* FP constant patches: slot s0 + j (j < n, slot < [fp+0x14]) writes rotl16 of the 4 words at src + 16j into every
   16-byte row its u16 list (at fp + [fp + tbl + 4j]: count, indices) names, rows at fp + [fp+0x10] */
void s2_patch(S2& s, uint32_t fp, uint32_t s0, uint32_t n, uint32_t tbl, uint32_t src)
{
    const uint32_t lim = ld32(fp + 0x14), code = fp + ld32(fp + 0x10);
    for (uint32_t j = 0; j < n; j++) {
        if (s0 + j >= lim) continue;
        const uint32_t list = fp + ld32(fp + tbl + 4 * j), cnt = ld16(list);
        for (uint32_t q = 1; q <= cnt; q++) {
            const uint32_t dst = code + (uint32_t)ld16(list + 2 * q) * 16;
            for (uint32_t w = 0; w < 4; w++) s.ov[dst + 4 * w] = rotl16(ld32(src + 16 * j + 4 * w));
        }
    }
}

/* 00A92F98: 08E4 = [fp+0xC], or (fp+0x14 != 0) a ring copy of the patched ucode made now: hash its content */
void s2_fp_ring(S2& s, uint32_t fp)
{
    if (!ld32(fp + 0x14)) { s.st.reg[0x08E4] = ld32(fp + 0xC); s.fph = false; return; }
    s.st.reg.erase(0x08E4);
    s.unp = true;
    const uint32_t len = ld32(fp), code = fp + ld32(fp + 0x10);
    uint32_t h = 2166136261u;
    for (uint32_t b = 0; b < len; b++) {
        const uint32_t w = s2_rd(s, code + (b & ~3u));
        h ^= (w >> (8 * (3 - (b & 3)))) & 0xFF;
        h *= 16777619u;
    }
    s.fph = len != 0 && len < 0x10000;
    s.fph_len = len; s.fph_hash = h;
}

/* 00A931B4: the same FP -> 00A92F98 only; else 00A93104: 00A92F98, 1D60 = [fp+8], 0B40-0B64 */
void s2_fp(S2& s, uint32_t fp)
{
    const bool same = fp == s.fp_cur;
    s2_fp_ring(s, fp);
    if (same) return;
    s.fp_cur = fp;
    s.st.reg[0x1D60] = ld32(fp + 8);
    uint32_t a = ld16(fp + 6), b = (uint32_t)ld16(fp + 4) << 4;
    for (uint32_t j = 0; j < 10; j++, a >>= 1, b >>= 1) s.st.reg[0x0B40 + 4 * j] = (a & 1) | (b & 0x10);
}

void s2_vp(S2& s, uint32_t vp)
{
    if (vp == s.vp_cur) return;
    s.vp_cur = vp;
    ncs_vp(s.st, vp);
    s.cload_ok = false;
}

/* tex unit 7 and 1AEC (TEXTURE_CONTROL0 of unit 7): 0066F3A4 / 006692E8 / 0066C6CC tails, 0066B9D4 phase 1 */
void s2_1aec(S2& s, uint32_t tex7, uint32_t mat)
{
    s2_tex(s, 7, tex7);
    const uint32_t m = ld32(mat + 0x3C);
    s.st.reg[0x1AEC] = (ld32(tex7 + 0xC) & 0x87F87FFFu) | m << 27 | m << 15;
}
void s2_1aec_sel(S2& s, uint32_t sel, uint32_t tex7, uint32_t mat)
{
    if (sel & 6) { s2_1aec(s, tex7, mat); return; }
    if (s.tex[7] != 0) { s.tex[7] = 0; s.st.reg[0x1AEC] = 0; }
}
void s2_1aec_off(S2& s) { if (s.tex[7] != 0) { s.tex[7] = 0; s.st.reg[0x1AEC] = 0; } }

void s2_mat1_state(S2& s, uint32_t mat)
{
    for (uint32_t u = 0; u < 4; u++) s2_tex(s, u, ld32(mat + 4 * u));
    s2_c(s, 21, ld32(mat + 0x68), 0, 0, 0);
    s.st.reg[0x183C] = ((ld8(mat + 0x13) ^ 2u) >> 1) & 1;
}

void s2_tex12(S2& s, uint32_t lm)
{
    s2_tex(s, 12, lm == 0xFFFF ? s.lm_def : ld32(s.mat_s + 0x70) + lm * 0x20);
}

uint32_t s2_1e98(uint32_t rep_base, uint32_t rep_n, uint32_t idx)
{
    const uint32_t r = idx < rep_n ? rep_base + idx : 0;
    return (0x2000000u - (((r - 1) >> 7) & 0x1000000u)) | ((r << 4) + 0x1000u);
}

/* One guest draw: the tokens of the run state now + DRAW_INDEX_ARRAY base..cnt (256-index words), and its record */
void s2_emit(S2& s, uint32_t base, uint32_t cnt, bool deferred)
{
    std::string d;
    char hb[32];
    snprintf(hb, sizeof hb, "d %u", s.draws);
    d = hb;
    for (const auto& [m, v] : s.st.reg) tok(d, "%04X=%08X", m, v);
    if (s.st.has_vpw) tok(d, "vpw=%X:%08X", s.st.vpw_n, s.st.vpw_h);
    for (const auto& [id, v] : s.st.c) tok_c(d, id, v.data());
    if (deferred) tok(d, "draw=05:I:?");
    else {
        std::string r = "draw=05:I:";
        if (!cnt) r += "-";
        for (uint32_t c = 0; c < cnt; c += 256) {
            snprintf(hb, sizeof hb, "%s%X+%X", c ? "," : "", (base + c) & 0xFFFFFFu, cnt - c < 256 ? cnt - c : 256u);
            r += hb;
        }
        d += ' ';
        d += r;
    }
    const bool unp = s.unp;
    if (unp) tok(d, "unp=flags");
    s.unp = false;
    s.body += d;
    s.body += '\n';
    if (s.nd) {
        r2nv_ndraw& r = s.nd->emplace_back();
        memset(&r, 0, sizeof r);
        auto has = [&](uint32_t m, uint32_t& out) { const auto it = s.st.reg.find(m); if (it == s.st.reg.end()) return false; out = it->second; return true; };
        uint32_t dummy = 0;
        r.flags = (has(0x1738, r.r1738) ? R2NV_D_HAS1738 : 0u) | (deferred ? R2NV_D_DEFERRED : 0u) | (unp ? R2NV_D_UNP : 0u) |
                  (has(0x1690, r.r1690) ? R2NV_D_HAS1690 : 0u) |
                  (has(0x181C, r.r181c) && has(0x1820, r.r1820) ? R2NV_D_HAS181C : 0u) |
                  (has(0x1834, r.r1834) ? R2NV_D_HAS1834 : 0u) | (has(0x183C, r.r183c) ? R2NV_D_HAS183C : 0u) |
                  (has(0x1E98, dummy) ? R2NV_D_COND : 0u) | (s.st.cunk.empty() ? 0u : R2NV_D_CINC);
        r.first = base & 0xFFFFFFu;
        r.count = cnt;
        for (const auto& [id, v] : s.st.c) {
            if (r.nc == R2NV_MAX_C) { r.flags |= R2NV_D_COVF; break; }
            r.cid[r.nc] = (uint16_t)id; memcpy(r.cv[r.nc], v.data(), 16); r.nc++;
        }
        for (const auto& [m, v] : s.st.reg) {
            if (r.nw == R2NV_MAX_W) { r.flags |= R2NV_D_WOVF; break; }
            r.wm[r.nw] = (uint16_t)m; r.wv[r.nw] = v; r.nw++;
        }
        if (s.fph && !s.st.reg.count(0x08E4)) { r.flags |= R2NV_D_FPH; r.fp_len = s.fph_len; r.fp_hash = s.fph_hash; }
    }
    s.draws++;
}

/* 00664B54 for one mesh: a deferred-patch draw, or 181C/1820 + DRAW_INDEX_ARRAY */
void s2_draw(S2& s, uint32_t mesh, uint32_t lod, uint32_t inst)
{
    const uint32_t off = ld16(mesh + 0x10 + 4 * lod), cnt = ld16(mesh + 0x12 + 4 * lod);
    const bool deferred = ld32(inst + 0xB4) != 0 && s.pl_cur < s.pl_end;
    if (deferred) { s.pl_cur += 8; s.st.reg.erase(0x181C); s.st.reg.erase(0x1820); }
    else {
        s.st.reg[0x181C] = ld32(inst + 0xDC) & 0x1FFFFFFFu;
        s.st.reg[0x1820] = (ld32(inst + 0xDC) >> 31) | 0x10u;
    }
    s2_emit(s, ld32(mesh) + off, cnt, deferred);
}

/* the leaves: the first mesh, then one per set mask bit (mesh += 0x40); 1738 per mesh, 1690 by formula */
enum { L1690_NONE, L1690_D0, L1690_D8 };
void s2_meshes(S2& s, uint32_t mesh, uint32_t inst, uint32_t lod, uint32_t mask, int f1690, bool tex4_first)
{
    uint32_t m = mask << 1 | 1;
    bool first = true;
    for (; m; m >>= 1, mesh += 0x40) {
        if (!(m & 1)) continue;
        const uint32_t r1738 = ((uint32_t)ld16(mesh + 4) * 0x14 + ld32(inst + 0xD4)) & 0x7FFFFFFFu;
        s.st.reg[0x1738] = r1738;
        if (first && tex4_first) s2_tex(s, 4, ld32(s.mat_s + 0x48) + (uint32_t)ld16(inst + 0xE8) * 0x40);
        if (f1690 != L1690_NONE) {
            uint32_t u;
            if (f1690 == L1690_D0) {
                u = ld16(mesh + 4);
                if (ld16(inst + 0xE8) != 0xFFFF) u -= ld16(mesh + 6);
                u = u * 4 + ld32(inst + 0xD0);
            } else u = (uint32_t)ld16(mesh + 6) * 4 + ld32(inst + 0xD8);
            s.st.reg[0x1690] = (u & 0x80000000u) | ((u - r1738) & 0x1FFFFFFFu);
        }
        s2_draw(s, mesh, lod, inst);
        first = false;
    }
}

void s2_c16_c17(S2& s, uint32_t mesh, uint32_t inst)
{
    s2_c(s, 16, ld32(mesh + 0x30), ld32(mesh + 0x34), ld32(mesh + 0x38), 0);
    s2_c_ea(s, 17, inst + 0xC0);
}

/* c4 of 00670A78 / 00ADE858: (2f, -f, f, [inst+0xF8]), f = [inst+0xF0 + 4*([mesh+0xE]&1)] */
void s2_c4(S2& s, uint32_t mesh, uint32_t inst)
{
    const uint32_t f = ld32(inst + 0xF0 + 4 * (ld8(mesh + 0xE) & 1u));
    s2_c(s, 4, f32_dbl(f), f ^ 0x80000000u, f, ld32(inst + 0xF8));
}

/* 00ADE73C: c32..35 = inst[0..0x3F], c36..39 = inst[0x40..0x7F] (00AD74F4 x2), c40..42 = inst[0x80..0xAF] */
void s2_inst_rows(S2& s, uint32_t inst, uint32_t rows)
{
    for (uint32_t j = 0; j < rows; j++) s2_c_ea(s, 32 + j, inst + 16 * j);
}

void s2_formats(S2& s, uint32_t tab_off, uint32_t n_off, uint32_t mask)
{
    ncs_va_formats(s.st, ld32(s.va_cfg + tab_off), ld32(s.va_cfg + n_off), mask, s.va_mask);
}

/* 0066B9D4 (00670A78's flags&8 handoff): phase 1 until a record with flags&4, then phase 2 */
/* a34: 00671000 (00671B88's handoff, NCS_MAP_0x13.md section I, dec20.c): the same with FP tables +0x80, tex 8/10 from
   the SECOND material (no 0066B9D4 quirk), and a phase 2 keyed on flags&0xE with FP +0x45C / +0x25C, no mat2 / lightmap */
void s2_b9d4(S2& s, uint32_t recs, uint32_t n, uint32_t pool, uint32_t rep_base, uint32_t rep_n, bool a34)
{
    const uint32_t fa = a34 ? 0x80u : 0u;
    uint32_t prevf = 0xFFFFFFFFu, last1834 = 0xFFFFFFFFu, m1p = 0, m2p = 0, fp = 0, i = 0;
    for (; i < n; i++) {
        const uint32_t rec = recs + i * 0x10, f = ld16(rec + 2) >> 12;
        const uint32_t mw = ld32(rec + 4), mesh = mw & ~0xFu, lod = mw & 0xF, inst = pool + (uint32_t)ld16(rec + 8) * 0x100;
        if (f != prevf) {
            if (f & 4) break;
            if (!(f & 2)) { s2_formats(s, 0x4C, 0x48, 0x17); s2_vp(s, ld32(s.vp_tab + 0xC0)); fp = ld32(s.fp_tab + 0x3EC + fa); }
            else { s2_formats(s, 0x44, 0x40, 0x17); s2_vp(s, ld32(s.vp_tab + 0xA0)); fp = ld32(s.fp_tab + ((f & 1) ? 0x2EC : 0x1EC) + fa); }
            m1p = m2p = 0;
            s2_fp(s, fp);
        }
        s2_inst_rows(s, inst, 11);
        s2_c16_c17(s, mesh, inst);
        const uint32_t d = 0x901u - ld16(inst + 0xEA);
        if (d != last1834) s.st.reg[0x1834] = d;
        bool b = false;
        const uint32_t mat1 = s.mat_base + (uint32_t)ld16(mesh + 0x28) * 0x80;
        if (mat1 != m1p) {
            s2_patch(s, fp, 1, 3, 0x1C, mat1 + 0x30);
            s2_tex(s, 0, ld32(mat1)); s2_tex(s, 2, ld32(mat1 + 8));
            s.st.reg[0x183C] = ((ld8(mat1 + 0x13) ^ 2u) >> 1) & 1;
            b = true;
        }
        if (f & 1) {
            const uint32_t mat2 = s.mat_base + (uint32_t)ld16(mesh + 0x2A) * 0x80;
            if (mat2 != m2p) {
                s2_patch(s, fp, 0xB, 3, 0x44, mat2 + 0x30);
                if (a34) { s2_tex(s, 8, ld32(mat2)); s2_tex(s, 10, ld32(mat2 + 8)); }
                else { s2_tex(s, 8, ld32(mat1)); s2_tex(s, 10, ld32(mat1 + 8)); }   /* sic: the FIRST material's (0066B9D4 phase 1) */
                b = true;
                m2p = mat2;
            }
            s2_tex12(s, ld16(mesh + 0xA));
        }
        s2_1aec(s, ld32(inst + 0xE0), mat1);
        if (b) s2_fp_ring(s, fp);
        s.st.reg[0x1E98] = s2_1e98(rep_base, rep_n, ld16(rec + 0xA));
        s2_c4(s, mesh, inst);
        s2_meshes(s, mesh, inst, lod, ld32(rec + 0xC) >> 16, (f & 2) ? L1690_D8 : L1690_D0, (f & 2) != 0);
        m1p = mat1; last1834 = d; prevf = f;
    }
    s2_1aec_off(s);
    if (a34) prevf = 0xFFFFFFFFu;
    for (; i < n; i++) {
        const uint32_t rec = recs + i * 0x10, f = ld16(rec + 2) >> 12;
        const uint32_t mw = ld32(rec + 4), mesh = mw & ~0xFu, lod = mw & 0xF, inst = pool + (uint32_t)ld16(rec + 8) * 0x100;
        if ((a34 ? f & 0xE : f) != prevf) {
            if (!(f & 2)) { s2_formats(s, 0x4C, 0x48, 0x13); s2_vp(s, ld32(s.vp_tab + 0xBC)); fp = ld32(s.fp_tab + 0x3DC + fa); }
            else { s2_formats(s, 0x44, 0x40, 0x13); s2_vp(s, ld32(s.vp_tab + 0x9C)); fp = ld32(s.fp_tab + (a34 ? 0x25Cu : (f & 1) ? 0x2DCu : 0x1DCu)); }
            m1p = m2p = 0;
            s2_fp(s, fp);
        }
        s2_inst_rows(s, inst, 4);
        s2_c_ea(s, 17, inst + 0xC0);
        const uint32_t d = 0x901u - ld16(inst + 0xEA);
        if (d != last1834) s.st.reg[0x1834] = d;
        const uint32_t mat1 = s.mat_base + (uint32_t)ld16(mesh + 0x28) * 0x80;
        if (mat1 != m1p) {
            s2_tex(s, 0, ld32(mat1)); s2_tex(s, 2, ld32(mat1 + 8));
            s.st.reg[0x183C] = ((ld8(mat1 + 0x13) ^ 2u) >> 1) & 1;
        }
        if ((f & 1) && !a34) {
            const uint32_t mat2 = s.mat_base + (uint32_t)ld16(mesh + 0x2A) * 0x80;
            if (mat2 != m2p) { s2_tex(s, 8, ld32(mat2)); s2_tex(s, 10, ld32(mat2 + 8)); m2p = mat2; }
            s2_tex12(s, ld16(mesh + 0xA));
        }
        s.st.reg[0x1E98] = s2_1e98(rep_base, rep_n, ld16(rec + 0xA));
        s2_c4(s, mesh, inst);
        s2_meshes(s, mesh, inst, lod, ld32(rec + 0xC) >> 16, (f & 2) ? L1690_D8 : L1690_D0, (f & 2) != 0);
        m1p = mat1; last1834 = d; prevf = a34 ? f & 0xE : f;
    }
}

/* 0066F3A4 (00670A78, !(flags&2)) */
void s2_f3a4(S2& s, uint32_t mat1, uint32_t sel, uint32_t tex7, uint32_t fa)
{
    const uint32_t fp = ld32(s.fp_tab + sel * 4 + 0x3DC + fa), mat = s.mat_base + mat1 * 0x80;
    const bool matc = mat1 != s.m1, fpc = fp != s.fpc;
    if (matc || fpc) {
        s.fpc = fp;
        s2_patch(s, fp, 1, ld8(s.cnt_tab + sel), 0x1C, mat + 0x30);
        s2_fp(s, fp);
        if (matc) { s.m1 = mat1; s2_mat1_state(s, mat); }
    }
    s2_1aec_sel(s, sel, tex7, mat);
}

/* 006692E8 (00670A78, flags&2) and 0066C6CC (0066E324): mat1 + optional mat2 (0xB.. slots, tex 8-11), lightmap */
void s2_two_mat(S2& s, uint32_t fp, uint32_t mat1, uint32_t mat2, uint32_t sel, uint32_t lm, uint32_t tex7, bool c6cc)
{
    const uint32_t mat = s.mat_base + mat1 * 0x80;
    const bool matc = mat1 != s.m1, fpc = fp != s.fpc;
    bool any = matc || fpc;
    if (any) {
        s.fpc = fp;
        s2_patch(s, fp, 1, ld8(s.cnt_tab + sel), 0x1C, mat + 0x30);
        if (c6cc) s2_fp(s, fp);
        if (matc) { s.m1 = mat1; s2_mat1_state(s, mat); }
    }
    if (mat2 == 0xFFFF) s.m2 = 0xFFFF;
    else {
        if (mat2 != s.m2 || fpc) {
            const uint32_t mp2 = s.mat_base + mat2 * 0x80;
            s2_patch(s, fp, 0xB, ld8(s.cnt_tab + sel), 0x44, mp2 + 0x30);
            if (mat2 != s.m2) for (uint32_t u = 0; u < 4; u++) s2_tex(s, 8 + u, ld32(mp2 + 4 * u));
            any = true;
        }
        s.m2 = mat2;
        s2_tex12(s, lm);
    }
    if (any) s2_fp(s, fp);
    s2_1aec_sel(s, sel, tex7, mat);
}

void s2_run(ppu_context* ctx, uint32_t kind, uint32_t bucket, uint32_t opd, uint32_t seq, uint32_t frame, uint32_t seq_rec)
{
    const uint32_t emitter = ld32(opd), r2 = ld32(opd + 4);
    const uint32_t recs = (uint32_t)ctx->gpr[3], n = (uint32_t)ctx->gpr[4];
    static std::mutex mu;
    std::lock_guard<std::mutex> lk(mu);
    if (seq) ncs_open(frame);
    static std::vector<r2nv_ndraw> nd;
    nd.clear();
    S2 s;
    s.nd = g_r2nv_emit ? &nd : nullptr;
    s.toc = ld32(r2 - 0x6E88);   /* the 0066/0067 emitters' r30 (0xD70F00) */
    s.tocp = ld32(r2 - 0x6DC0);  /* 006B7E4C / 006B7EBC's r30 (0xD71D10) */
    const uint32_t toc = s.toc;
    s.gctx = ld32(ld32(toc - 0x8000));
    const bool ok = n && ea_ok(s.gctx) && ld32(ld32(s.tocp - 0x7FFC)) == s.gctx;
    if (ok) {
        const uint32_t cfg = ld32(toc - 0x7FF8), pool = ld32(cfg + 0x60);
        const uint32_t rep_base = ld32(cfg + 0x6C), rep_n = ld32(cfg + 0x68);
        s.mat_s = ld32(toc - 0x7F90); s.mat_base = ld32(s.mat_s);
        s.fp_tab = ld32(toc - 0x7F0C); s.vp_tab = ld32(toc - 0x7F10); s.va_cfg = ld32(toc - 0x7F08);
        s.cnt_tab = ld32(toc - 0x7EF0); s.lm_def = ld32(toc - 0x7EEC);
        for (uint32_t u = 0; u < 15; u++) s.tex[u] = ld32(s.gctx + 0x1C + 4 * u);
        s.vp_cur = ld32(s.gctx + 0x60); s.fp_cur = ld32(s.gctx + 0x5C); s.va_mask = ld16(s.gctx + 0x18);
        s.pcache = ld32(ld32(s.tocp - 0x7FF4));
        const uint32_t pl = ld32(toc - 0x7FFC);
        s.pl_cur = ld32(pl + 0x18); s.pl_end = ld32(pl + 0x1C);
        const uint32_t a70 = ld8(ld32(ld32(toc - 0x7EE0)) + 0xC80) == 0 ? 1u : 0u;

        /* 00671B88 / 0066D830 (alpha-test families 0x34 / 0x35): BLEND_ENABLE 1, ALPHA_TEST_ENABLE 1, 00A92DD0(1,0,0,0)
           BLEND_FUNC_SFACTOR/DFACTOR = (1, 0), ALPHA_FUNC GEQUAL / ALPHA_REF 0x80; no 0A70; c5 = 0 before c20 */
        const bool alpha = kind == 0x34 || kind == 0x35;
        const uint32_t fa = alpha ? 0x80u : 0u;   /* their FP table index carries 1 << 5 */
        if (alpha) {
            s.st.reg[0x0310] = 1; s.st.reg[0x0304] = 1; s.st.reg[0x0314] = 1; s.st.reg[0x0318] = 0;
            s.st.reg[0x0308] = 0x206; s.st.reg[0x030C] = 0x80;
        }
        if (kind == 0x35) s2_formats(s, 0x3C, 0x38, 0xFFFFFFFFu);
        if (kind == 0x14 || kind == 0x35) s2_call(s, 2);
        /* 00ADE680, 0A70, 0064D8F0(1,1) (tex 6 / 5, not tracked), c20 */
        s.st.reg[0x1680] = 0x80000000u; s.st.reg[0x1684] = 0x80000008u; s.st.reg[0x1688] = 0x8000000Cu; s.st.reg[0x168C] = 0x80000010u;
        if (!alpha) s.st.reg[0x0A70] = a70;
        s.unp = true;
        if (alpha) s2_c(s, 5, 0, 0, 0, 0);
        s2_c(s, 20, 0x40000000u, 0x40000000u, 0x40000000u, 0x3F800000u);

        if (kind == 0x13 || kind == 0x34) {
            uint32_t prev = 0xFFFFFFFFu;
            for (uint32_t i = 0; i < n; i++) {
                const uint32_t rec = recs + i * 0x10, f = ld16(rec + 2) >> 12;
                const uint32_t mw = ld32(rec + 4), mesh = mw & ~0xFu, lod = mw & 0xF, inst = pool + (uint32_t)ld16(rec + 8) * 0x100;
                const uint32_t sel = ld32(rec + 0xC) & 0x1F, mask = ld32(rec + 0xC) >> 16;
                if ((f & 0xE) != prev) {
                    if (f & 8) { s2_b9d4(s, rec, n - i, pool, rep_base, rep_n, kind == 0x34); break; }
                    if (!(f & 2)) s2_formats(s, 0x4C, 0x48, 0xFFFFFFFFu); else s2_formats(s, 0x44, 0x40, 0xFFFFFFFFu);
                    s2_call(s, (f & 2) ? 0 : 1);
                }
                prev = f & 0xE;
                s.st.reg[0x1834] = 0x901u - ld16(inst + 0xEA);
                s2_inst_rows(s, inst, 11);
                s2_packet(s, sel >> 2);
                s2_c4(s, mesh, inst);
                s.st.reg[0x1E98] = s2_1e98(rep_base, rep_n, ld16(rec + 0xA));
                const uint32_t tex7 = ld32(inst + 0xE0);
                if (!(f & 2)) {
                    s2_f3a4(s, ld16(mesh + 0x28), sel, tex7, fa);
                    s2_c16_c17(s, mesh, inst);
                    s2_meshes(s, mesh, inst, lod, mask, L1690_D0, false);
                } else {
                    /* 00671B88 passes mat2 = -1 to 006692E8 (no second material, no lightmap) */
                    const uint32_t mat2 = kind == 0x34 ? 0xFFFFu : ld16(mesh + 0x2A);
                    const uint32_t fp = ld32(s.fp_tab + (((mat2 != 0xFFFF) ? 0x40u : 0u) | sel) * 4 + 0x1DC + fa);
                    s2_two_mat(s, fp, ld16(mesh + 0x28), mat2, sel, ld16(mesh + 0xA), tex7, false);
                    s2_tex(s, 4, ld32(s.mat_s + 0x48) + (uint32_t)ld16(inst + 0xE8) * 0x40);
                    s2_tex(s, 14, ld32(s.mat_s + 0x48) + (uint32_t)ld16(inst + 0xE8) * 0x40 + 0x20);
                    s2_c16_c17(s, mesh, inst);
                    s2_meshes(s, mesh, inst, lod, mask, L1690_D8, false);
                }
            }
        } else {
            /* 00668010: c24..25 = the 8 words at [TOC-0x7F14]; rows 6-10 of every FP in [TOC-0x7F18] from [TOC-0x7F1C] */
            const uint32_t k = ld32(toc - 0x7F14);
            s2_c_ea(s, 24, k); s2_c_ea(s, 25, k + 16);
            const uint32_t fps = ld32(toc - 0x7F18), src = ld32(toc - 0x7F1C);
            for (uint32_t e = 0; e < 128; e++) if (const uint32_t fp = ld32(fps + 4 * e)) s2_patch(s, fp, 6, 5, 0x30, src);
            for (uint32_t i = 0; i < n; i++) {
                const uint32_t rec = recs + i * 0x10;
                const uint32_t mw = ld32(rec + 4), mesh = mw & ~0xFu, lod = mw & 0xF, inst = pool + (uint32_t)ld16(rec + 8) * 0x100;
                const uint32_t w = ld32(rec + 0xC), mask = w >> 16;
                s.st.reg[0x1834] = 0x901u - ld16(inst + 0xEA);
                s2_inst_rows(s, inst, 11);
                s.st.reg[0x1E98] = s2_1e98(rep_base, rep_n, ld16(rec + 0xA));
                const uint32_t mat2 = ld16(mesh + 0x2A);
                uint32_t sel;
                if (kind == 0x35) { sel = w & 0x1F; s2_packet(s, sel >> 2); }   /* 0066D830: formats set once, no mat2 branch */
                else if (mat2 == 0xFFFF) { sel = w & 0x1F; s2_packet(s, sel >> 2); s2_formats(s, 0x3C, 0x38, 0xFFFFFFFFu); }
                else { sel = w & 0xF; s2_packet(s, (sel >> 2) + 8); s2_formats(s, 0x44, 0x40, 0xFFFFFFFFu); }
                /* 0066C6CC: FP [tab + ((mat2 != -1) << 6 | alpha << 5 | sel) * 4 + 0x6DC], 0 -> sel & ~0x10 */
                const uint32_t hi = mat2 != 0xFFFF ? 0x40u : 0u;
                uint32_t fp = ld32(s.fp_tab + (hi | sel) * 4 + 0x6DC + fa);
                if (!fp) { sel &= ~0x10u; fp = ld32(s.fp_tab + (hi | sel) * 4 + 0x6DC + fa); }
                s2_two_mat(s, fp, ld16(mesh + 0x28), mat2, sel, ld16(mesh + 0xA), ld32(inst + 0xE0), true);
                /* 006686E0 / 00668474: c4 = (0, -0, 0, [inst+0xF8]), c16, c17, 1738 (+ 1690 d8); 0x35 always 006686E0 */
                s2_c(s, 4, 0, 0x80000000u, 0, ld32(inst + 0xF8));
                s2_c16_c17(s, mesh, inst);
                s2_meshes(s, mesh, inst, lod, mask, (kind == 0x35 || mat2 == 0xFFFF) ? L1690_NONE : L1690_D8, false);
            }
        }
    }
    if (g_r2nv_emit && seq_rec) r2nv_push_run(seq_rec, nd.data(), (uint32_t)nd.size());
    if (g_r2nv_vfy) r2nv_vfy_pred(ok, s.draws, s.body.data(), s.body.size());
    if (!seq || !g_ncs.f) return;
    fprintf(g_ncs.f, "run seq %u bucket 0x%02X emitter 0x%08X draws %u%s\n%s", seq, bucket & 0xFF, emitter, s.draws,
            ok ? "" : " unsupported", s.body.c_str());
    fflush(g_ncs.f);
}

#include "r2_native_moby.cpp"
#include "r2_native_shadow.inc"   /* slice 3: tie shadow buckets 0x45 / 0x46 / 0x47 (s3_run) */
#include "r2_native_ties.inc"     /* remaining ties 0x22 / 0x23 / 0x27 (t_run) */
#include "r2_native_shrub.cpp"

} // namespace

#include "r2_native_sky.cpp"     /* NATIVE_RE §13: sky 0x1A-0x1F (shadow token model) */
#include "r2_native_fixed.cpp"   /* NATIVE_RE §13: bucket 9, instanced fixed geometry */
#include "r2_native_decal.cpp"   /* NATIVE_RE §13: decals 0x38 (0061C7B8) */
#include "r2_native_overlay.cpp" /* NATIVE_RE §18: screen-texture overlay 0x57 / 0x58 (006A028C) */
#include "r2_native_list8.cpp"   /* NATIVE_RE §19: bucket 8 depth pre-pass (00628A68) */

/* 005A6458, before / after a record-run callback cb(records, n) (kind 2; R_24 bucket, R_7 the callback's OPD). The
   begin hook runs after r2fd_cb, so the FIFO-diff callback seq is known. */
extern "C" void r2nv_run(ppu_context* ctx, uint32_t begin, uint32_t bucket, uint32_t opd, uint32_t r30)
{
    const uint32_t b = bucket & 0xFF;
    if (begin) {
        g_open_bucket = ~0u;
        if (bucket > 0x3FFF || !g_buckets[b]) return;
        const uint32_t run = g_run++ & 0xFFFF;
        const uint32_t emitter = (opd >= 0x10000 && !(opd & 3)) ? ld32(opd) : 0;
        uint32_t fd_frame = 0;
        const uint32_t fseq = g_r2fd_on ? r2fd_cur_seq(&fd_frame) : 0;
        const uint32_t seq = g_r2nv_record ? 0x80000000u | (g_rec_seq++ & 0x7FFFFFFFu) : fseq;
        if (g_r2nv_vfy) r2nv_vfy_begin(bucket, emitter);
        if ((g_r2nv_shadow && seq) || g_r2nv_vfy) {
            /* fseq 0 (no capture frame): no ncs_f record; seq 0: nothing handed to the RSX side */
            const uint32_t ps = g_r2nv_shadow ? fseq : 0, pr = g_r2nv_shadow ? seq : 0;
            if (emitter == 0x0066B024u && (b == 2 || b == 4)) ncs_bucket2(ctx, bucket, opd, ps, fd_frame, pr);
            else if (emitter == 0x00670A78u) s2_run(ctx, 0x13, bucket, opd, ps, fd_frame, pr);
            else if (emitter == 0x0066E324u) s2_run(ctx, 0x14, bucket, opd, ps, fd_frame, pr);
            else if (emitter == 0x00671B88u) s2_run(ctx, 0x34, bucket, opd, ps, fd_frame, pr);
            else if (emitter == 0x0066D830u) s2_run(ctx, 0x35, bucket, opd, ps, fd_frame, pr);
            else if (mob_dispatch(ctx, emitter, b, bucket, opd, ps, fd_frame, pr)) {}
            else if (emitter == 0x00675F70u || emitter == 0x00679760u || emitter == 0x0067BB94u || emitter == 0x00677A6Cu ||
                     emitter == 0x0067B5C4u || emitter == 0x00674D98u || emitter == 0x00675228u || emitter == 0x006773B4u ||
                     emitter == 0x0067AFC0u || emitter == 0x0067472Cu || emitter == 0x00678F18u || emitter == 0x0067AA3Cu)
                sh_run(ctx, emitter, bucket, opd, ps, fd_frame, pr);   /* shrubs (§12, r2_native_shrub.cpp) */
            else if (emitter == 0x00668E18u) s3_run(ctx, 0x45, bucket, opd, ps, fd_frame, pr);
            else if (emitter == 0x0066F764u) s3_run(ctx, 0x46, bucket, opd, ps, fd_frame, pr);
            else if (emitter == 0x0066CD88u) s3_run(ctx, 0x47, bucket, opd, ps, fd_frame, pr);
            else if (emitter == 0x006703D0u) t_run(ctx, 0x22, bucket, opd, ps, fd_frame, pr);
            else if (emitter == 0x0066DD88u) t_run(ctx, 0x23, bucket, opd, ps, fd_frame, pr);
            else if (emitter == 0x006688ACu) t_run(ctx, 0x27, bucket, opd, ps, fd_frame, pr);
            else if (emitter == 0x0065A480u || emitter == 0x0065AD24u || emitter == 0x0065A858u || emitter == 0x0065B15Cu) sky_run(ctx, bucket, opd, ps, fd_frame, pr);
            else if (emitter == 0x00658E08u) fixed_run(ctx, bucket, opd, ps, fd_frame, pr);
            else if (emitter == 0x0061C7B8u) decal_run(ctx, bucket, opd, ps, fd_frame, pr);
            else if (emitter == 0x006A028Cu) ovl_run(ctx, bucket, opd, ps, fd_frame, pr);   /* 0x57 / 0x58 (§18) */
            else if (emitter == 0x00628A68u) list8_run(ctx, bucket, opd, ps, fd_frame, pr);   /* bucket 8 (§19) */
        }
        const uint32_t w[6] = { 0x40000000u | 5u << 18 | 0x0100u, 0x4E415456u, 1u << 31 | (seq ? 1u << 30 : 0u) | bucket << 16 | run,
                                emitter, seq, fd_frame };
        if (g_r2nv_mark && emit(r30, w, 6)) { g_open_bucket = bucket; g_open_run = run; }
        if (g_r2nv_vfy) { const uint32_t c = ctx_ea(r30); r2nv_vfy_put0(c, c ? ld32(c + 8) : 0); }
    } else {
        if (g_r2nv_vfy) { const uint32_t c = ctx_ea(r30); r2nv_vfy_end(bucket, c, c ? ld32(c + 8) : 0); }
        if (g_open_bucket != bucket) return;
        g_open_bucket = ~0u;
        const uint32_t w[3] = { 0x40000000u | 2u << 18 | 0x0100u, 0x4E415456u, bucket << 16 | g_open_run };
        emit(r30, w, 3);
    }
}
