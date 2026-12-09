/* NATIVE_RE §21 C2 proof (run_harness.ps1 -Pixels): for every NATV run in a harness frame (the whole frame when it has
 * none), project\r2_native_c2.h's net delta applied once over the run's pre-run state must equal an independent
 * method-by-method decode with RPCS3's semantics (RSXFIFO.cpp per-method body: registers[reg] = value; nv4097.cpp
 * set_transform_constant::impl / set_transform_program::impl for the bursts, which skip the rest of their args).
 * Compared: every register but the NOP / burst slots (r2c2::compared), the 512 x 4 constant words, the 544 x 4
 * program words. Runs the scan refuses are counted by reason (they would decode normally when live). */
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>
#include "r2_native_c2.h"

extern "C" uint32_t vm_read32(uint64_t a);

namespace {
struct St { std::vector<uint32_t> reg = std::vector<uint32_t>(0x4000, 0), c = std::vector<uint32_t>(512 * 4, 0), p = std::vector<uint32_t>(544 * 4, 0); };
uint32_t g_runs = 0, g_exact = 0, g_mis = 0, g_whole = 0, g_cw = 0, g_pw = 0, g_regs = 0, g_calls = 0, g_ni = 0;
std::map<std::string, uint32_t> g_ref;
std::string g_c2_lines;
}

/* reg_init: the frame's inherited registers (pixel_replay inherited()); words: [put0, put1) late copy, else guest memory */
void c2_frame(uint32_t k, uint32_t put0, uint32_t put1, const std::string& late, const std::vector<uint32_t>& reg_init)
{
    const auto rd = [&](uint32_t a) -> uint32_t {
        if (a >= put0 && a + 4 <= put1) { uint32_t v; memcpy(&v, &late[a - put0], 4); return _byteswap_ulong(v); }
        return vm_read32(a);
    };
    const auto ok = [](uint32_t) { return true; };
    St s;
    for (size_t i = 0; i < reg_init.size() && i < s.reg.size(); i++) s.reg[i] = reg_init[i];
    char t[512];
    struct Open { bool on = false; St snap; r2c2::delta d; bool scanned = false; uint32_t bucket = 0, run = 0; } o;
    bool any_marker = false;
    St s0 = s;

    const auto check = [&](const St& pre, const r2c2::delta& d, const St& post, const char* what) {
        St x = pre;
        r2c2::apply(d, x.reg.data(), x.c.data(), x.p.data());
        uint32_t bad = ~0u; const char* where = "";
        for (uint32_t r = 0; r < 0x4000 && bad == ~0u; r++) if (r2c2::compared(r) && x.reg[r] != post.reg[r]) { bad = r * 4; where = "reg"; }
        for (uint32_t i = 0; i < 512 * 4 && bad == ~0u; i++) if (x.c[i] != post.c[i]) { bad = i; where = "const word"; }
        for (uint32_t i = 0; i < 544 * 4 && bad == ~0u; i++) if (x.p[i] != post.p[i]) { bad = i; where = "program word"; }
        g_runs++;
        g_cw += (uint32_t)d.cw.size(); g_pw += (uint32_t)d.pw.size(); g_regs += (uint32_t)d.regs.size();
        if (bad == ~0u) g_exact++;
        else {
            g_mis++;
            snprintf(t, sizeof t, "  c2 frame %u %s: MISMATCH at %s %X\n", k, what, where, bad);
            g_c2_lines += t;
        }
    };

    std::vector<uint32_t> stack;
    uint32_t a = put0;
    for (uint32_t steps = 0; a != put1 && steps < 4000000; steps++) {
        const uint32_t w = rd(a);
        if ((w & 0xE0000003u) == 0x20000000u) { a = w & 0x1FFFFFFCu; continue; }
        if ((w & 3) == 1) { a = w & ~3u; continue; }
        if ((w & 3) == 2) { g_calls++; stack.push_back(a + 4); a = w & ~3u; continue; }
        if ((w & 0xFFFF0003u) == 0x00020000u) { if (stack.empty()) break; a = stack.back(); stack.pop_back(); continue; }
        if (w & 0xA0000003u) { a += 4; continue; }
        const uint32_t n = (w >> 18) & 0x7FF, m = w & 0xFFFC;
        const bool ni = (w & 0x40000000u) != 0;
        const auto arg = [&](uint32_t j) { return rd(a + 4 + 4 * j); };
        if (m == 0x0100 && n >= 2 && arg(0) == r2c2::tag_natv) {
            any_marker = true;
            const uint32_t pl = arg(1);
            if ((pl >> 31) && n >= 5) {
                o = Open{};
                o.on = true; o.snap = s; o.bucket = (pl >> 16) & 0x3FFF; o.run = pl & 0xFFFF;
                /* as VKR2Native.cpp at the begin marker: scan to the end marker before the run is decoded */
                if (r2c2::scan(rd, ok, a + 4 + 4 * n, put1, o.bucket, o.run, s.reg[0x1EFC / 4], s.reg[0x1E9C / 4], o.d)) o.scanned = true;
                else { g_ref[o.d.refuse]++; if (!strcmp(o.d.refuse, "method")) { char b[24]; snprintf(b, sizeof b, "method %04X", o.d.refuse_m); g_ref[b]++; } }
            } else if (o.on && ((pl >> 16) & 0x3FFF) == o.bucket && (pl & 0xFFFF) == o.run) {
                if (o.scanned) {
                    if (o.d.end_hdr != a) { g_mis++; snprintf(t, sizeof t, "  c2 frame %u: end marker at %X, scan said %X\n", k, a, o.d.end_hdr); g_c2_lines += t; }
                    else check(o.snap, o.d, s, "run");
                }
                o.on = false;
            }
        }
        if (ni && n > 1) g_ni++;
        for (uint32_t j = 0; j < n;) {
            const uint32_t reg = ni ? m : (m + 4 * j) & 0xFFFC, v = arg(j);
            s.reg[reg / 4] = v;   /* decode */
            if (reg >= 0x1F00 && reg < 0x1F80) {
                const uint32_t idx = (reg - 0x1F00) / 4, rem = n - j, range = ni ? rem : 32 - idx;
                const uint32_t count = rem < range ? rem : range, src = ni ? count - 1 : 0, load = s.reg[0x1EFC / 4];
                if (load < 468)
                    for (uint32_t i = 0; i < count - src && load * 4 + idx + i < 468 * 4; i++) s.c[load * 4 + idx + i] = arg(j + src + i);
                j += count;
            } else if (reg >= 0x0B80 && reg < 0x0C00) {
                const uint32_t idx = (reg - 0x0B80) / 4, rem = n - j, count = rem < 32 - idx ? rem : 32 - idx, pl = s.reg[0x1E9C / 4];
                const uint32_t first = pl < 544 ? pl * 4 + idx % 4 : 544 * 4, wc = count < 544 * 4 - first ? count : 544 * 4 - first;
                if (wc) {
                    for (uint32_t i = 0; i < wc; i++) s.p[first + i] = arg(j + i);
                    s.reg[0x1E9C / 4] = pl + (wc + idx % 4) / 4;
                }
                j += count;
            } else j++;
        }
        a += 4 + 4 * n;
    }
    if (!any_marker) {
        /* no markers (bucket runs the harness drives directly): the whole frame as one run, ended by PUT */
        r2c2::delta d;
        if (r2c2::scan(rd, ok, put0, put1, 0x3FFF, 0xFFFF, s0.reg[0x1EFC / 4], s0.reg[0x1E9C / 4], d, 1u << 22) || (d.refuse && !strcmp(d.refuse, "PUT")))
            { g_whole++; check(s0, d, s, "whole frame"); }
        else { g_ref[d.refuse]++; if (!strcmp(d.refuse, "method")) { char b[24]; snprintf(b, sizeof b, "method %04X", d.refuse_m); g_ref[b]++; } }
    }
}

/* hand-built frames for packet shapes the captures lack: non-incrementing state / constant / program bursts, a CALL,
 * a constant burst crossing 0x1F80; each must decode exactly (kills the c2 "ni ignored" / "ni const keeps first" mutants) */
static void c2_synthetic(uint32_t& runs, uint32_t& exact)
{
    const uint32_t base = 0x0F000000u;
    std::vector<uint32_t> w;
    const auto hdr = [](uint32_t m, uint32_t n, bool ni) { return (ni ? 0x40000000u : 0) | (n << 18) | m; };
    w = { hdr(0x1EFC, 1, false), 5, hdr(0x1F00, 3, true), 7, 8, 9,          /* ni constant: only 9 sticks, word 20 */
          hdr(0x0A00, 3, true), 1, 2, 3,                                    /* ni state: 0A00 = 3, 0A04 / 0A08 untouched */
          hdr(0x1E9C, 1, false), 2, hdr(0x0B80, 4, true), 11, 12, 13, 14,  /* ni program: 4 words from 2 * 4 */
          hdr(0x1F7C, 3, false), 21, 22, 23,                                /* constant word 31 = 21; 1F80 / 1F84 are state */
          0, 0 };
    const uint32_t call_at = (uint32_t)w.size() - 2, sub = (uint32_t)w.size() + 1;
    w[call_at] = (base + 4 * sub) | 2;                                      /* CALL sub */
    w[call_at + 1] = 0x20000000u | (base + 4 * (sub + 3));                  /* JUMP past sub (= PUT) */
    w.insert(w.end(), { 0, hdr(0x0A10, 1, false), 0x55, 0x00020000u });    /* (pad), sub: 0A10 = 0x55, RETURN */
    std::string late(w.size() * 4, '\0');
    for (size_t i = 0; i < w.size(); i++) { const uint32_t v = _byteswap_ulong(w[i]); memcpy(&late[i * 4], &v, 4); }
    const uint32_t r0 = g_runs, e0 = g_exact, wh0 = g_whole;
    c2_frame(9999, base, base + (uint32_t)late.size(), late, std::vector<uint32_t>(0x4000, 0xCAFE0000u));
    runs = g_runs - r0; exact = g_exact - e0;
    if (g_whole - wh0 != 1 || exact != 1) { g_mis++; g_c2_lines += "  c2 synthetic frame: not checked or MISMATCH\n"; }
}

void c2_summary(std::string& lines)
{
    char t[512];
    uint32_t sr = 0, se = 0;
    c2_synthetic(sr, se);
    snprintf(t, sizeof t, "c2 synthetic: %u/%u exact\n", se, sr);
    lines += t; fputs(t, stdout);
    std::string r;
    for (const auto& [why, n] : g_ref) { char b[96]; snprintf(b, sizeof b, " %s %u;", why.c_str(), n); r += b; }
    snprintf(t, sizeof t, "c2 delta: %u runs checked (%u whole frames), %u exact, %u mismatches; %u registers, %u constant words, %u program words; "
             "%u CALLs, %u non-incrementing packets walked; refused:%s\n", g_runs, g_whole, g_exact, g_mis, g_regs, g_cw, g_pw, g_calls, g_ni, r.empty() ? " none" : r.c_str());
    lines += g_c2_lines;
    lines += t;
    fputs(t, stdout);
}

bool c2_ok() { return g_mis == 0; }
