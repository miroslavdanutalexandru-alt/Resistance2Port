// R2 native renderer, live slice C2 (NATIVE_RE.md §21): the net register delta of one NATV run.
// Pure (no RPCS3 / harness dependency): shared by VKR2Native.cpp (R2_NATIVE_LIVE check mode) and the NCS harness.
// scan() walks the guest words of a run from its first header to its end marker (JUMP / CALL / RETURN followed) and
// keeps, with RPCS3's own decode semantics (RSXFIFO.cpp per-method body, nv4097.cpp transform constant / program
// handlers): the last value of every register, the transform constant words and the transform program words.
// apply() over a pre-run state gives the post-run state a full decode would leave.
#pragma once
#include <cstdint>
#include <vector>

namespace r2c2
{
enum : uint32_t { C_STATE, C_CONST, C_PROG, C_DRAW, C_NOP, C_REFUSE };

constexpr uint32_t max_consts = 468;               // nv4097.h set_transform_constant::max_transform_constants
constexpr uint32_t max_prog_words = 544 * 4;       // program_util.h max_vertex_program_instructions * 4
constexpr uint32_t tag_natv = 0x4E415456u;         // 'NATV'

// byte offset of a method register (0..0xFFFC) -> class
inline uint32_t method_class(uint32_t m)
{
    if (m >= 0x2000) return C_REFUSE;                                  // 2D objects, flip, user command
    if (m >= 0x1F00 && m < 0x1F80) return C_CONST;
    if (m >= 0x0B80 && m < 0x0C00) return C_PROG;
    if (m == 0x1808 || m == 0x1814 || m == 0x1824) return C_DRAW;
    if (m == 0x0100) return C_NOP;
    if (m >= 0x0050 && m <= 0x006C) return C_REFUSE;                   // NV406E reference / semaphores
    switch (m) {
    case 0x0104: case 0x0110: case 0x0140:                             // notify, wait for idle, PM trigger
    case 0x1800: case 0x17C8: case 0x17CC: case 0x1804:                // reports, zpass / zcull stats
    case 0x1D70: case 0x1D74:                                          // back-end / texture semaphores
    case 0x1D84: case 0x1E98: case 0x1D94: case 0x1438:                // zcull enable, conditional render, clears
    case 0x180C: case 0x1810: case 0x1818:                             // array elements, inline array
    case 0x171C: case 0x1FD8:                                          // trace method, invalidate L2
        return C_REFUSE;
    default: break;
    }
    // immediate vertex data: the attribute's type / size depend on the write order across families
    if ((m >= 0x0A80 && m < 0x0B00) || (m >= 0x1500 && m < 0x1600) || (m >= 0x1880 && m < 0x1A00) ||
        (m >= 0x1C00 && m < 0x1D00) || (m >= 0x1E40 && m < 0x1E80))
        return C_REFUSE;
    return C_STATE;
}

struct delta
{
    std::vector<std::pair<uint32_t, uint32_t>> regs;   // (register index, last value), first-write order
    std::vector<std::pair<uint32_t, uint32_t>> cw;     // (constant word index, value), last write wins on apply
    std::vector<std::pair<uint32_t, uint32_t>> pw;     // (program word index, value)
    uint32_t ends = 0, begins = 0, words = 0;
    uint32_t end_hdr = 0;                              // io address of the end marker's header
    const char* refuse = nullptr;                      // non-null: the run cannot be skipped
    uint32_t refuse_m = 0;
};

// rd(io) -> the word at io address io (host order); ok(io) false = unmapped. load0 / pload0: the pre-run 1EFC / 1E9C.
// put: the FIFO PUT (scan stops there and refuses). bucket / run: the end marker's payload to find.
template <class Rd, class Ok>
inline bool scan(Rd rd, Ok ok, uint32_t start, uint32_t put, uint32_t bucket, uint32_t run, uint32_t load0, uint32_t pload0,
                 delta& d, uint32_t max_words = 1u << 16)
{
    d = delta{};
    std::vector<uint32_t> slot(0x4000, ~0u);    // register -> index in d.regs
    auto set = [&](uint32_t r, uint32_t v) {
        r &= 0x3FFF;
        if (slot[r] == ~0u) { slot[r] = static_cast<uint32_t>(d.regs.size()); d.regs.emplace_back(r, v); }
        else d.regs[slot[r]].second = v;
    };
    auto get = [&](uint32_t r, uint32_t dflt) { return slot[r] == ~0u ? dflt : d.regs[slot[r]].second; };
    auto refuse = [&](const char* why, uint32_t m) { d.refuse = why; d.refuse_m = m; return false; };
    std::vector<uint32_t> stack;
    bool open = false;
    uint32_t a = start;
    for (;;) {
        if (a == put) return refuse("PUT", 0);
        if (d.words > max_words) return refuse("too long", 0);
        if (!ok(a)) return refuse("unmapped", a);
        const uint32_t w = rd(a);
        d.words++;
        if ((w & 0xE0000003u) == 0x20000000u) { a = w & 0x1FFFFFFCu; continue; }
        if ((w & 3) == 1) { a = w & ~3u; continue; }
        if ((w & 3) == 2) { if (!stack.empty()) return refuse("nested CALL", 0); stack.push_back(a + 4); a = w & ~3u; continue; }
        if ((w & 0xFFFF0003u) == 0x00020000u) {
            if (stack.empty()) return refuse("RETURN without CALL", 0);
            a = stack.back(); stack.pop_back(); continue;
        }
        if (w & 0xA0000003u) return refuse("bad header", w);
        const uint32_t n = (w >> 18) & 0x7FF, m = w & 0xFFFC;
        const bool ni = (w & 0x40000000u) != 0;
        auto arg = [&](uint32_t j) { return rd(a + 4 + 4 * j); };
        for (uint32_t j = 0; j < n; j++)
            if (!ok(a + 4 + 4 * j)) return refuse("unmapped", a + 4 + 4 * j);
        d.words += n;
        if (m == 0x0100 && n >= 1 && arg(0) == tag_natv) {
            // a NATV marker: the end marker of this run ends the scan; any other one refuses
            if (n >= 2 && !(arg(1) >> 31) && ((arg(1) >> 16) & 0x3FFF) == bucket && (arg(1) & 0xFFFF) == run) {
                if (open) return refuse("open begin/end", 0);
                d.end_hdr = a;
                return true;
            }
            return refuse("nested marker", 0);
        }
        for (uint32_t j = 0; j < n;) {
            const uint32_t mm = ni ? m : (m + 4 * j) & 0xFFFC, v = arg(j);
            const uint32_t cls = method_class(mm);
            if (cls == C_REFUSE) return refuse("method", mm);
            if (cls == C_CONST) {
                // set_transform_constant::impl: an incrementing burst owns the rest of its 32-register window, a
                // non-incrementing one all remaining args (only the last sticks); the register keeps the first arg
                const uint32_t idx = (mm - 0x1F00) / 4, cnt = ni ? n - j : (n - j < 32 - idx ? n - j : 32 - idx);
                const uint32_t load = get(0x1EFC / 4, load0);
                set(mm / 4, v);
                const uint32_t src = ni ? cnt - 1 : 0;
                if (load < max_consts)
                    for (uint32_t k = src; k < cnt; k++) {
                        const uint32_t wd = load * 4 + idx + (k - src);
                        if (wd >= max_consts * 4) break;
                        d.cw.emplace_back(wd, arg(j + k));
                    }
                j += cnt;
                continue;
            }
            if (cls == C_PROG) {
                // set_transform_program::impl: min(rest, 32 - idx) args written from 1E9C * 4 + idx % 4; 1E9C advances
                const uint32_t idx = (mm - 0x0B80) / 4, cnt = n - j < 32 - idx ? n - j : 32 - idx;
                const uint32_t pl = get(0x1E9C / 4, pload0);
                set(mm / 4, v);
                const uint32_t first = pl < 544 ? pl * 4 + idx % 4 : max_prog_words;
                const uint32_t wc = cnt < max_prog_words - first ? cnt : max_prog_words - first;
                if (wc) {
                    for (uint32_t k = 0; k < wc; k++) d.pw.emplace_back(first + k, arg(j + k));
                    set(0x1E9C / 4, pl + (wc + idx % 4) / 4);
                }
                j += cnt;
                continue;
            }
            if (cls == C_DRAW && mm == 0x1808) {
                if (v) { if (open) return refuse("nested begin", 0); open = true; d.begins++; }
                else { if (!open) return refuse("END without begin", 0); open = false; d.ends++; }
            }
            set(mm / 4, v);
            j++;
        }
        a += 4 + 4 * n;
    }
}

// the post-run state from the pre-run one (registers 0x4000 words, constants 512 * 4, program 544 * 4)
inline void apply(const delta& d, uint32_t* regs, uint32_t* consts, uint32_t* prog)
{
    for (const auto& [r, v] : d.regs) regs[r] = v;
    for (const auto& [w, v] : d.cw) consts[w] = v;
    for (const auto& [w, v] : d.pw) prog[w] = v;
}

// registers not compared: the NOP slot (markers) and the burst register slots (CONST / PROG keep only the first arg,
// and a non-contiguous FIFO span re-dispatches the rest in RPCS3)
inline bool compared(uint32_t r)
{
    const uint32_t m = r * 4;
    return m != 0x0100 && !(m >= 0x1F00 && m < 0x1F80) && !(m >= 0x0B80 && m < 0x0C00);
}
} // namespace r2c2
