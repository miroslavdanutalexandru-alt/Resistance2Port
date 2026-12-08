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
 *                         (NATIVE_RE §9.8 2a/2b; checked by tools\diag\word_oracle.py)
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
#include <mutex>
#include <atomic>
#include <string>
#include <vector>
#include <map>
#include <array>
#include "ppu_recomp.h"
#include "r2_native_rec.h"

extern "C" int g_r2nv_on;
int g_r2nv_on = 0;
static int g_r2nv_shadow = 0;   /* R2_NATIVE=shadow: also write the S2a ncs_f<frame>.txt word-oracle records */
static int g_r2nv_emit = 0;     /* + R2_NATIVE_EMIT=1: also hand the records to the RSX side (r2nv_push_run, r2_native_rec.h) */
static int g_r2nv_record = 0;   /* + R2_NATIVE_RECORD=<dir>: records for every run, own seq (the RSX keeps the capture frame's) */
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
        if (!e || !*e || *e == '0' || !_stricmp(e, "off")) return;
        memset(g_buckets, 1, sizeof g_buckets);
        if (const char* b = getenv("R2_NATIVE_BUCKETS")) if (*b) parse_buckets(b);
        g_r2nv_on = 1;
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
    void setc(uint32_t id, const uint32_t* v) { auto& a = c[id]; memcpy(a.data(), v, 16); }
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
                    r.flags = (deferred ? R2NV_D_DEFERRED : 0u) | (st.has_1690 ? R2NV_D_HAS1690 : 0u) | (st.has_181c ? R2NV_D_HAS181C : 0u) |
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
    if (g_r2nv_emit) r2nv_push_run(seq_rec, nd.data(), (uint32_t)nd.size());
    if (!seq || !g_ncs.f) return;
    fprintf(g_ncs.f, "run seq %u bucket 0x%02X emitter 0x%08X draws %u\n%s", seq, bucket & 0xFF, emitter, draws, body.c_str());
    fflush(g_ncs.f);
}

} // namespace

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
        if (g_r2nv_shadow && seq && emitter == 0x0066B024u && (b == 2 || b == 4)) ncs_bucket2(ctx, bucket, opd, fseq, fd_frame, seq);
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
