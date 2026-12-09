/*
 * R2_NATIVE_VERIFY=1: live word check of the native-renderer predictors on real game data (NATIVE_RE.md §9.16).
 *
 * The second verifier next to tools\diag\ncs_harness (synthetic cases) and tools\diag\word_oracle.py (offline, capture
 * frames only). For every record-run callback of the bucket dispatcher 005A6458 whose emitter has a predictor
 * (r2_native.cpp ncs_bucket2 / s2_run / s3_run), on every frame:
 *   begin hook   the predictor builds its per-draw token text (the ncs_f<frame>.txt body, NATIVE_RE §9.8 2a) and hands
 *                it here (r2nv_vfy_pred); the gcm context's current pointer is saved
 *   end hook     the NV4097 words the callback wrote (saved current .. current now, JUMP/CALL targets spliced one level
 *                deep as RPCS3 executes them; a segment wrap JUMP is followed into the next segment) are walked into
 *                per-draw register files and compared with the tokens by word_oracle.py's rules: count, draw, state,
 *                vp, events, cover; fewer guest draws, all matching = TRUNC (the callback stopped on a low FIFO room)
 * The early copy is judged (word_oracle --early): deferred draws (draw=PP:I:?, SPU index patches land later) are
 * judged on their primitive only.
 *
 * Output: when the game closes (and every 30 s while it runs, so a crash still leaves it) one line per bucket /
 * emitter in logs\r2native_verify.txt, and at exit the same lines as [r2nv-verify] on stderr (logs\run.log).
 * Off (default): r2_native.cpp never calls in here; nothing is computed, written or logged.
 */
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <map>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>
#include "ppu_recomp.h"

extern "C" uint32_t gcm_io_offset_to_ea(uint32_t io);
extern "C" uint32_t cellGcm_flip_request_count(void);
extern "C" int g_r2nv_vfy;

namespace {

constexpr uint32_t RANGE_MAX = 0x800000;     /* as r2_fifodiff.cpp: a callback writing more is treated as lost */
constexpr uint32_t FOLLOW_MAX = 0x10000;     /* bytes per JUMP/CALL target */
constexpr uint32_t NOP = 0x0100, CLEAR_REPORT = 0x17C8, GET_REPORT = 0x1800, BEGIN_END = 0x1808;
constexpr uint32_t DRAW_ARRAYS = 0x1814, INLINE_ARRAY = 0x1818, INDEX_ADDR = 0x181C, INDEX_DMA = 0x1820, DRAW_INDEX = 0x1824;
constexpr uint32_t TC_LOAD = 0x1EFC, TC_BASE = 0x1F00, TC_END = 0x1F80, VP_LOAD = 0x1E9C, VP_BASE = 0x0B80, VP_END = 0x0C00;

bool readable(uint32_t ea, uint32_t n)
{
    if (!n || (uint64_t)ea + n > 0x100000000ull || ea < 0x10000) return false;
    const uint8_t* p = vm_base + ea;
    const uint8_t* e = p + n;
    while (p < e) {
        MEMORY_BASIC_INFORMATION mi;
        if (!VirtualQuery(p, &mi, sizeof mi) || mi.State != MEM_COMMIT) return false;
        const DWORD pr = mi.Protect & 0xFF;
        if ((mi.Protect & PAGE_GUARD) || pr == PAGE_NOACCESS || pr == 0) return false;
        p = (const uint8_t*)mi.BaseAddress + mi.RegionSize;
    }
    return true;
}
int copy_seh(void* dst, const void* src, size_t n)
{
    __try { memcpy(dst, src, n); return 1; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}
bool rd(uint32_t ea, std::vector<uint8_t>& b, uint32_t n)
{
    b.resize(n);
    return readable(ea, n) && copy_seh(b.data(), vm_base + ea, n);
}
inline uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
inline bool is_jump(uint32_t v) { return (v & 0xE0000003u) == 0x20000000u || (v & 3) == 1; }
inline bool is_call(uint32_t v) { return (v & 3) == 2; }
inline bool is_ret(uint32_t v) { return (v & 0xFFFF0003u) == 0x00020000u; }
inline uint32_t jump_off(uint32_t v) { return (v & 3) == 0 ? (v & 0x1FFFFFFCu) : (v & 0xFFFFFFFCu); }

/* ---- guest side: word_oracle.py fifo_draws ---- */
struct Val { uint32_t v, ea; };
struct Const4 { Val c[4]; uint8_t set = 0; };
struct FifoDraw {
    std::unordered_map<uint32_t, Val> regs;
    std::map<uint32_t, Const4> consts;
    uint32_t prim = 0, ea = 0;
    char kind = '-';
    std::vector<std::pair<uint32_t, uint32_t>> ranges;
    std::vector<uint32_t> clr, rep;
    bool has_vp = false;
    std::vector<Val> vp;
};

struct Walker {
    std::unordered_map<uint32_t, Val> regs;
    std::map<uint32_t, Const4> consts;
    uint32_t load = 0;
    bool has_vp = false;
    std::vector<Val> vp;
    std::vector<FifoDraw> draws;
    FifoDraw* cur = nullptr;
    std::vector<uint32_t> clr;

    void word(uint32_t ea, uint32_t m, uint32_t v)
    {
        if (m >= 0x2000) return;
        if (m == TC_LOAD) { load = v; regs[m] = { v, ea }; return; }
        if (m >= TC_BASE && m < TC_END) {
            const uint32_t w = load * 4 + (m - TC_BASE) / 4;
            if (w < 468 * 4) { Const4& c = consts[w / 4]; c.c[w % 4] = { v, ea }; c.set |= 1u << (w % 4); }
            return;
        }
        if (m == VP_LOAD) { has_vp = true; vp.clear(); }
        else if (m >= VP_BASE && m < VP_END && has_vp) vp.push_back({ v, ea });
        if (m == BEGIN_END) {
            if (v) {
                draws.emplace_back();
                FifoDraw& d = draws.back();
                d.regs = regs; d.consts = consts; d.prim = v; d.ea = ea; d.has_vp = has_vp; d.vp = vp;
                d.clr.swap(clr); clr.clear();
                cur = &d;
            }
            return;
        }
        if (m == CLEAR_REPORT) { clr.push_back(v); return; }
        if (m == GET_REPORT) { if (!draws.empty()) draws.back().rep.push_back(v); return; }
        if (m == DRAW_INDEX || m == DRAW_ARRAYS) {
            if (cur && !draws.empty() && &draws.back() == cur) {
                cur->kind = m == DRAW_INDEX ? 'I' : 'A';
                cur->ranges.push_back({ v & 0xFFFFFFu, (v >> 24) + 1 });
            }
            return;
        }
        if (m == INLINE_ARRAY) { if (!draws.empty()) draws.back().kind = 'L'; return; }
        regs[m] = { v, ea };
    }
};

struct WalkRes { bool lost = false; uint32_t unfollowed = 0, wrapped = 0; };

/* one packet stream; depth 1 = a JUMP/CALL target (ends at its RETURN or a JUMP, a nested CALL is not followed) */
void packets(Walker& w, const uint8_t* p, uint32_t n, uint32_t base, int depth, WalkRes& r, uint32_t* stop_jump)
{
    uint32_t i = 0;
    while (i < n) {
        const uint32_t v = be32(p + 4 * i);
        if (is_jump(v) || is_call(v) || is_ret(v)) {
            if (depth) { if (!is_call(v)) return; }
            else if (!is_ret(v)) {
                if (stop_jump && is_jump(v)) { *stop_jump = 0x80000000u | i; return; }
                const uint32_t ea = gcm_io_offset_to_ea(jump_off(v));
                std::vector<uint8_t> t;
                /* the readable prefix up to FOLLOW_MAX, page by page: a segment that ends at the top of its mapping
                   (the moby segment ring under SEGTOP) must still be read whole */
                uint32_t k = ea ? 0x1000 - (ea & 0xFFF) : 0;
                if (k > FOLLOW_MAX) k = FOLLOW_MAX;
                bool ok = k && readable(ea, k);
                while (ok && k < FOLLOW_MAX) {
                    const uint32_t s = FOLLOW_MAX - k < 0x1000 ? FOLLOW_MAX - k : 0x1000;
                    if (!readable(ea + k, s)) break;
                    k += s;
                }
                ok = ok && rd(ea, t, k);
                if (ok) packets(w, t.data(), k / 4, 0x80000000u | (base + 4 * i), 1, r, nullptr);
                else r.unfollowed++;
            }
            i++;
            continue;
        }
        const uint32_t cnt = (v >> 18) & 0x7FF, m = v & 0xFFFC, ni = v & 0x40000000u;
        for (uint32_t j = 0; j < cnt && i + 1 + j < n; j++)
            w.word(depth == 0 ? base + 4 * (i + 1 + j) : base, ni ? m : m + 4 * j, be32(p + 4 * (i + 1 + j)));
        i += 1 + cnt;
    }
}

/* the callback's words: [cur0, cur1) in one segment, or up to the segment's wrap JUMP and on from its target */
WalkRes walk(Walker& w, uint32_t cur0, uint32_t cur1)
{
    WalkRes r;
    std::vector<uint8_t> b;
    if (cur1 >= cur0 && cur1 - cur0 <= RANGE_MAX) {
        if (cur1 > cur0 && !rd(cur0, b, cur1 - cur0)) { r.lost = true; return r; }
        packets(w, b.data(), (cur1 - cur0) / 4, cur0, 0, r, nullptr);
        return r;
    }
    /* wrapped: the old segment up to its JUMP, then the new segment from the target up to cur1 */
    uint32_t n = 0x1000;
    uint32_t stop = 0;
    for (;;) {
        if (!rd(cur0, b, n)) { r.lost = true; return r; }
        stop = 0;
        Walker probe;
        WalkRes pr;
        packets(probe, b.data(), n / 4, cur0, 0, pr, &stop);
        if (stop || n >= RANGE_MAX) break;
        n *= 2;
    }
    if (!stop) { r.lost = true; return r; }
    const uint32_t ji = stop & 0x7FFFFFFFu, jv = be32(b.data() + 4 * ji);
    packets(w, b.data(), ji, cur0, 0, r, nullptr);
    const uint32_t t = gcm_io_offset_to_ea(jump_off(jv));
    if (!t || t > cur1 || cur1 - t > RANGE_MAX) { r.lost = true; return r; }
    std::vector<uint8_t> b2;
    if (cur1 > t && !rd(t, b2, cur1 - t)) { r.lost = true; return r; }
    packets(w, b2.data(), (cur1 - t) / 4, t, 0, r, nullptr);
    r.wrapped = 1;
    return r;
}

/* ---- predicted side: word_oracle.py parse_tokens ---- */
struct NDraw {
    bool present = false, unp = false, unk = false, has_draw = false, deferred = false, empty = false, has_vpw = false;
    std::map<uint32_t, uint32_t> regs;
    std::map<uint32_t, std::pair<uint8_t, std::array<uint32_t, 4>>> consts;   /* mask of checked components */
    uint32_t prim = 0;
    char kind = '-';
    std::vector<std::pair<uint32_t, uint32_t>> ranges;
    std::vector<uint32_t> clr, rep;
    uint32_t vpw_n = 0, vpw_h = 0;
};

bool parse_tok(NDraw& d, const char* s, size_t len)
{
    std::string t(s, len);
    const char* c = t.c_str();
    char* e = nullptr;
    if (!strncmp(c, "unk=", 4)) { d.unk = true; return true; }   /* moby unk=seg (NATIVE_RE 9.15): consts + 1738/181C/1820 unknown */
    if (!strncmp(c, "unp=", 4)) { d.unp = true; return true; }
    if (!strncmp(c, "vpw=", 4)) { d.vpw_n = strtoul(c + 4, &e, 16); if (*e != ':') return false; d.vpw_h = strtoul(e + 1, &e, 16); d.has_vpw = true; return !*e; }
    if (!strncmp(c, "clr=", 4)) { d.clr.push_back(strtoul(c + 4, &e, 16)); return !*e; }
    if (!strncmp(c, "rep=", 4)) { d.rep.push_back(strtoul(c + 4, &e, 16)); return !*e; }
    if (!strncmp(c, "draw=", 5)) {
        d.has_draw = true;
        d.prim = strtoul(c + 5, &e, 16);
        if (*e != ':' || !e[1]) return false;
        d.kind = e[1];
        const char* q = e + 2;
        if (*q == ':') q++;
        if (!strcmp(q, "?")) { d.deferred = true; return true; }
        if (!strcmp(q, "-")) { d.empty = true; return true; }
        while (*q) {
            const uint32_t f = strtoul(q, &e, 16);
            if (*e != '+') return false;
            const uint32_t n = strtoul(e + 1, &e, 16);
            d.ranges.push_back({ f, n });
            if (*e == ',') e++;
            else if (*e) return false;
            q = e;
        }
        return true;
    }
    if (c[0] == 'c' && c[1] >= '0' && c[1] <= '9') {
        const uint32_t id = strtoul(c + 1, &e, 10);
        if (*e != '=') return false;
        auto& v = d.consts[id];
        v.first = 0;
        const char* q = e + 1;
        for (int i = 0; i < 4; i++) {
            if (*q == '*') { e = (char*)q + 1; }
            else { v.second[i] = strtoul(q, &e, 16); if (e == q) return false; v.first |= 1u << i; }
            if (i < 3) { if (*e != ',') return false; q = e + 1; }
        }
        return !*e;
    }
    const uint32_t m = strtoul(c, &e, 16);
    if (e == c || *e != '=') return false;
    d.regs[m] = strtoul(e + 1, &e, 16);
    return !*e;
}

bool parse_body(const std::string& body, std::vector<NDraw>& out, std::string& bad)
{
    size_t p = 0;
    while (p < body.size()) {
        size_t nl = body.find('\n', p);
        if (nl == std::string::npos) nl = body.size();
        size_t a = p;
        auto next = [&](size_t& s, size_t& l) {
            while (a < nl && (body[a] == ' ' || body[a] == '\r')) a++;
            s = a;
            while (a < nl && body[a] != ' ' && body[a] != '\r') a++;
            l = a - s;
            return l != 0;
        };
        size_t s, l;
        if (next(s, l) && body.compare(s, l, "d") == 0) {
            if (!next(s, l)) return false;
            const uint32_t k = strtoul(body.c_str() + s, nullptr, 10);
            if (k > 1000000) return false;
            if (out.size() <= k) out.resize(k + 1);
            NDraw& d = out[k];
            d = NDraw();
            d.present = true;
            while (next(s, l)) if (!parse_tok(d, body.c_str() + s, l)) { bad = body.substr(s, l < 48 ? l : 48); return false; }
        }
        p = nl + 1;
    }
    return true;
}

uint32_t fnv_words(const std::vector<Val>& w)
{
    uint32_t h = 2166136261u;
    for (const Val& x : w) for (int b = 3; b >= 0; b--) { h ^= (x.v >> (8 * b)) & 0xFF; h *= 16777619u; }
    return h;
}
bool unpredicted_reg(uint32_t m) { return m == 0x08E4 || m == 0x1D60 || (m >= 0x1A00 && m < 0x1C00) || (m >= 0x1840 && m < 0x1880); }
bool skip_cover(uint32_t m) { return m == NOP || m == BEGIN_END || m == DRAW_ARRAYS || m == INLINE_ARRAY || m == DRAW_INDEX || m == CLEAR_REPORT || m == GET_REPORT || m == TC_LOAD; }

/* word_oracle.py check_draw with late = False (the early copy): "" = match */
std::string check_draw(const NDraw& nd, const FifoDraw& fd, const FifoDraw* f0, bool unp, uint32_t& inh, uint32_t& unpred)
{
    char b[256];
    if (!nd.present) return "draw: no descriptor record for this draw";
    if (nd.has_draw) {
        if (nd.prim != fd.prim) { snprintf(b, sizeof b, "draw: SET_BEGIN_END ncs %X, fifo %X (EA 0x%08X)", nd.prim, fd.prim, fd.ea); return b; }
        if (nd.deferred) {}
        else if (nd.empty && fd.ranges.empty() && fd.kind == '-') {}
        else if (nd.kind != fd.kind || nd.ranges != fd.ranges) {
            snprintf(b, sizeof b, "draw: ranges ncs %c:%zu ranges (first %X+%X), fifo %c:%zu ranges (first %X+%X)", nd.kind, nd.ranges.size(),
                     nd.ranges.empty() ? 0 : nd.ranges[0].first, nd.ranges.empty() ? 0 : nd.ranges[0].second, fd.kind, fd.ranges.size(),
                     fd.ranges.empty() ? 0 : fd.ranges[0].first, fd.ranges.empty() ? 0 : fd.ranges[0].second);
            return b;
        }
    }
    for (const auto& [m, v] : nd.regs) {
        auto it = fd.regs.find(m);
        if (it == fd.regs.end()) inh++;
        else if (it->second.v != v) { snprintf(b, sizeof b, "state: 0x%04X: ncs %08X, fifo %08X (EA 0x%08X)", m, v, it->second.v, it->second.ea); return b; }
    }
    for (const auto& [c, mv] : nd.consts) {
        auto it = fd.consts.find(c);
        for (int i = 0; i < 4; i++) {
            if (!(mv.first >> i & 1)) continue;
            if (it == fd.consts.end() || !(it->second.set >> i & 1)) inh++;
            else if (it->second.c[i].v != mv.second[i]) {
                snprintf(b, sizeof b, "state: c[%u].%c: ncs %08X, fifo %08X (EA 0x%08X)", c, "xyzw"[i], mv.second[i], it->second.c[i].v, it->second.c[i].ea);
                return b;
            }
        }
    }
    if (nd.has_vpw) {
        if (!fd.has_vp) inh++;
        else if (fd.vp.size() != 4ull * nd.vpw_n) { snprintf(b, sizeof b, "vp: ncs %X instructions, fifo %zu words", nd.vpw_n, fd.vp.size()); return b; }
        else if (fnv_words(fd.vp) != nd.vpw_h) { snprintf(b, sizeof b, "vp: FNV-1a ncs %08X, fifo %08X over %X instructions", nd.vpw_h, fnv_words(fd.vp), nd.vpw_n); return b; }
    }
    if (nd.clr != fd.clr) { snprintf(b, sizeof b, "events: CLEAR_REPORT_VALUE ncs %zu, fifo %zu", nd.clr.size(), fd.clr.size()); return b; }
    if (nd.rep != fd.rep) {
        snprintf(b, sizeof b, "events: GET_REPORT ncs %zu (first %08X), fifo %zu (first %08X)", nd.rep.size(), nd.rep.empty() ? 0 : nd.rep[0],
                 fd.rep.size(), fd.rep.empty() ? 0 : fd.rep[0]);
        return b;
    }
    if (f0 && f0 != &fd) {
        auto cover = [&](uint32_t m) -> bool {   /* false = fail written to b */
            if (skip_cover(m) || nd.regs.count(m)) return true;
            if (nd.deferred && (m == INDEX_ADDR || m == INDEX_DMA)) return true;
            if (nd.unk && (m == 0x1738 || m == 0x181C || m == 0x1820)) return true;
            if (nd.has_vpw && m >= VP_BASE && m < VP_END) return true;
            auto a = f0->regs.find(m), c = fd.regs.find(m);
            const bool ha = a != f0->regs.end(), hc = c != fd.regs.end();
            if (ha == hc && (!ha || a->second.v == c->second.v)) return true;
            if (unp && unpredicted_reg(m)) { unpred++; return true; }
            if (ha && hc) snprintf(b, sizeof b, "cover: 0x%04X changes inside the run (draw 0 %08X, here %08X, EA 0x%08X) but the descriptor has no token for it", m, a->second.v, c->second.v, c->second.ea);
            else snprintf(b, sizeof b, "cover: 0x%04X changes inside the run (draw 0 %s, here %s) but the descriptor has no token for it", m, ha ? "set" : "unset", hc ? "set" : "unset");
            return false;
        };
        for (const auto& [m, v] : fd.regs) if (!cover(m)) return b;
        for (const auto& [m, v] : f0->regs) if (!fd.regs.count(m) && !cover(m)) return b;
        auto ccover = [&](uint32_t c) -> bool {
            auto a = f0->consts.find(c), d = fd.consts.find(c);
            auto n = nd.consts.find(c);
            for (int i = 0; i < 4; i++) {
                const bool ha = a != f0->consts.end() && (a->second.set >> i & 1), hd = d != fd.consts.end() && (d->second.set >> i & 1);
                if (ha == hd && (!ha || a->second.c[i].v == d->second.c[i].v)) continue;
                if (nd.unk || (n != nd.consts.end() && (n->second.first >> i & 1))) continue;
                snprintf(b, sizeof b, "cover: c[%u].%c changes inside the run but the descriptor has no token for it", c, "xyzw"[i]);
                return false;
            }
            return true;
        };
        for (const auto& [c, v] : fd.consts) if (!ccover(c)) return b;
        for (const auto& [c, v] : f0->consts) if (!fd.consts.count(c) && !ccover(c)) return b;
    }
    return std::string();
}

/* ---- per bucket / emitter totals ---- */
struct Stat {
    uint64_t runs = 0, nopred = 0, unsup = 0, ok = 0, gate = 0, trunc = 0, fail = 0, lost = 0, wrapped = 0;
    uint64_t draws = 0, deferred = 0, inh = 0, unpred = 0, unfollowed = 0, badtok = 0;
    std::string first, firstbad;
};
std::mutex g_mu;
std::map<uint64_t, Stat> g_stat;   /* bucket << 32 | emitter */

struct Pending {
    bool open = false, pred = false, ok = false;
    uint32_t bucket = 0, emitter = 0, ctx = 0, cur0 = 0, ndraws = 0;
    std::string body;
} g_p;
uint64_t g_last_write = 0;
volatile LONG g_exit_done = 0;

std::string log_path()
{
    char exe[MAX_PATH];
    GetModuleFileNameA(nullptr, exe, sizeof exe);
    std::string d = exe;
    size_t s = d.find_last_of('\\');
    d = s == std::string::npos ? std::string(".") : d.substr(0, s);
    s = d.find_last_of('\\');
    const std::string up = s == std::string::npos ? d : d.substr(0, s);
    const DWORD a = GetFileAttributesA((up + "\\logs").c_str());
    return ((a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY)) ? up + "\\logs" : d) + "\\r2native_verify.txt";
}

std::string summary_locked(const char* why)
{
    std::string out;
    char b[1024];
    Stat t;
    for (const auto& [k, s] : g_stat) {
        snprintf(b, sizeof b,
                 "[r2nv-verify] bucket 0x%02X emitter %08X: runs %llu, judged %llu: ok %llu (gate closed %llu), TRUNC %llu, FAIL %llu; "
                 "no predictor %llu, unsupported %llu, lost %llu, wrapped %llu; draws %llu (+%llu deferred), inherited %llu, UNPREDICTED cover %llu, "
                 "unfollowed JUMP/CALL %llu, bad tokens %llu%s%s%s%s\n",
                 (unsigned)(k >> 32), (unsigned)k, (unsigned long long)s.runs, (unsigned long long)(s.ok + s.trunc + s.fail),
                 (unsigned long long)s.ok, (unsigned long long)s.gate, (unsigned long long)s.trunc, (unsigned long long)s.fail,
                 (unsigned long long)s.nopred, (unsigned long long)s.unsup, (unsigned long long)s.lost, (unsigned long long)s.wrapped,
                 (unsigned long long)s.draws, (unsigned long long)s.deferred, (unsigned long long)s.inh, (unsigned long long)s.unpred, (unsigned long long)s.unfollowed,
                 (unsigned long long)s.badtok, s.firstbad.empty() ? "" : " (first: ", s.firstbad.empty() ? "" : (s.firstbad + ")").c_str(),
                 s.first.empty() ? "" : "; first FAIL: ", s.first.c_str());
        out += b;
        t.runs += s.runs; t.ok += s.ok; t.trunc += s.trunc; t.fail += s.fail; t.draws += s.draws; t.nopred += s.nopred;
    }
    snprintf(b, sizeof b, "[r2nv-verify] total (%s): runs %llu, ok %llu, TRUNC %llu, FAIL %llu, no predictor %llu, draws judged %llu -> %s\n",
             why, (unsigned long long)t.runs, (unsigned long long)t.ok, (unsigned long long)t.trunc, (unsigned long long)t.fail,
             (unsigned long long)t.nopred, (unsigned long long)t.draws,
             t.fail ? "MISMATCH" : (t.ok + t.trunc) ? "all judged runs match" : "nothing judged");
    out += b;
    return out;
}

void write_file(const std::string& text)
{
    const std::string p = log_path();
    if (FILE* f = fopen(p.c_str(), "w")) {
        fputs("# R2_NATIVE_VERIFY: native predictors vs the game's NV4097 words, live (NATIVE_RE.md 9.16)\n", f);
        fputs(text.c_str(), f);
        fclose(f);
    }
}

void on_exit_once(int tries)
{
    if (!g_r2nv_vfy || InterlockedExchange(&g_exit_done, 1)) return;
    std::string s;
    /* never block here: at DLL_PROCESS_DETACH the render thread may have been killed inside judge() holding g_mu.
       Lock-free fallback: the last periodic snapshot already on disk stays as the summary. */
    {
        std::unique_lock<std::mutex> lk(g_mu, std::try_to_lock);
        while (!lk.owns_lock() && --tries > 0) { Sleep(1); lk.try_lock(); }
        if (!lk.owns_lock()) { InterlockedExchange(&g_exit_done, 0); return; }   /* the TLS callback may try once more */
        s = summary_locked("exit");
    }
    write_file(s);
    HANDLE e = GetStdHandle(STD_ERROR_HANDLE);
    if (e && e != INVALID_HANDLE_VALUE) { DWORD wr; WriteFile(e, s.data(), (DWORD)s.size(), &wr, nullptr); }
}
void __cdecl atexit_cb() { on_exit_once(500); }   /* other threads still run: wait up to ~0.5 s for a judge() in progress */
void NTAPI tls_cb(PVOID, DWORD reason, PVOID) { if (reason == DLL_PROCESS_DETACH) on_exit_once(1); }

void judge(Stat& st, uint32_t cur1)
{
    std::vector<NDraw> nd;
    std::string bad;
    if (!parse_body(g_p.body, nd, bad)) { st.badtok++; if (st.firstbad.empty()) st.firstbad = bad.empty() ? "(draw index)" : bad; return; }
    Walker w;
    const WalkRes r = walk(w, g_p.cur0, cur1);
    st.unfollowed += r.unfollowed;
    st.wrapped += r.wrapped;
    if (r.lost) { st.lost++; return; }
    if (!g_p.ok && !w.draws.empty()) { st.unsup++; return; }
    const uint32_t n = g_p.ndraws;
    const size_t nf = w.draws.size();
    /* a deferred draw (draw=PP:I:?) is 13 zero words in the guest FIFO until the SPU index-trim job patches them in
       (after the callback, NATIVE_RE 9.8 2b): it is not in the words seen here, so the guest draws pair with the
       predicted non-deferred draws in order; the deferred ones are counted, not judged */
    static const NDraw none;
    std::vector<uint32_t> pk;
    std::vector<uint8_t> punp;
    std::vector<NDraw> pd;
    {
        bool u = false;
        std::vector<uint32_t> carry_clr;
        for (uint32_t k = 0; k < n; k++) {
            const NDraw& d = k < nd.size() ? nd[k] : none;
            u = u || d.unp;
            if (d.present && d.has_draw && d.deferred) {
                /* its CLEAR_REPORT_VALUE goes to the next guest draw, its GET_REPORT to the previous one (as fifo_draws) */
                st.deferred++;
                carry_clr.insert(carry_clr.end(), d.clr.begin(), d.clr.end());
                if (!pd.empty()) pd.back().rep.insert(pd.back().rep.end(), d.rep.begin(), d.rep.end());
                continue;
            }
            pk.push_back(k);
            punp.push_back(u);
            pd.push_back(d);
            if (!carry_clr.empty()) { pd.back().clr.insert(pd.back().clr.begin(), carry_clr.begin(), carry_clr.end()); carry_clr.clear(); }
        }
    }
    const size_t np = pk.size();
    std::string res;
    uint32_t kfail = 0;
    for (size_t j = 0; j < np && j < nf; j++) {
        const NDraw& d = pd[j];
        uint32_t inh = 0, up = 0;
        res = check_draw(d, w.draws[j], &w.draws[0], punp[j] != 0, inh, up);
        st.inh += inh;
        st.unpred += up;
        st.draws++;
        if (!res.empty()) { kfail = pk[j]; break; }
    }
    if (res.empty() && np < nf) { char b[128]; snprintf(b, sizeof b, "count: descriptor run has %zu draws (+%zu deferred), FIFO range %zu", np, n - np, nf); res = b; kfail = n; }
    if (!res.empty()) {
        st.fail++;
        if (st.first.empty()) {
            char b[200];
            snprintf(b, sizeof b, "flip %u, run %llu, draw %u of %u (%zu deferred) / %zu guest, words 0x%08X..0x%08X: ", cellGcm_flip_request_count(),
                     (unsigned long long)st.runs, kfail, n, n - np, nf, g_p.cur0, cur1);
            st.first = b + res;
        }
    } else if (nf < np) st.trunc++;
    else { st.ok++; if (!n) st.gate++; }
}

} // namespace

/* r2_native.cpp r2nv_run begin, before the predictors: a new run (bucket, emitter) */
extern "C" void r2nv_vfy_begin(uint32_t bucket, uint32_t emitter)
{
    static bool once = [] { atexit(atexit_cb); return true; }();
    (void)once;
    g_p.open = false; g_p.pred = false; g_p.ok = false;
    g_p.bucket = bucket; g_p.emitter = emitter; g_p.ndraws = 0;
    g_p.body.clear();
}

/* a predictor's result for the open run (its ncs_f<frame>.txt record) */
extern "C" void r2nv_vfy_pred(int ok, uint32_t draws, const char* body, size_t len)
{
    g_p.pred = true; g_p.ok = ok != 0; g_p.ndraws = draws;
    g_p.body.assign(body, len);
}

/* r2nv_run begin, after the begin marker: the gcm context and its current pointer (the callback writes from here) */
extern "C" void r2nv_vfy_put0(uint32_t ctx, uint32_t cur0)
{
    g_p.ctx = ctx; g_p.cur0 = cur0;
    g_p.open = ctx != 0;
}

/* r2nv_run end, before the end marker */
extern "C" void r2nv_vfy_end(uint32_t bucket, uint32_t ctx, uint32_t cur1)
{
    if (!g_p.open || g_p.bucket != bucket) return;
    g_p.open = false;
    std::string snap;
    {
        std::lock_guard<std::mutex> lk(g_mu);
        Stat& st = g_stat[(uint64_t)(bucket & 0xFF) << 32 | g_p.emitter];
        st.runs++;
        if (!g_p.pred) st.nopred++;
        else if (ctx != g_p.ctx) st.lost++;
        else judge(st, cur1);
        const uint64_t now = GetTickCount64();
        if (!g_last_write) g_last_write = now;
        if (now - g_last_write >= 30000) { g_last_write = now; snap = summary_locked("running"); }
    }
    if (!snap.empty()) write_file(snap);
}

/* ExitProcess skips atexit: the TLS callback still runs at DLL_PROCESS_DETACH (as port_frametime.h) */
#pragma comment(linker, "/INCLUDE:_tls_used")
#pragma comment(linker, "/INCLUDE:r2nv_vfy_tls")
#pragma const_seg(".CRT$XLG")
extern "C" const PIMAGE_TLS_CALLBACK r2nv_vfy_tls = tls_cb;
#pragma const_seg()
