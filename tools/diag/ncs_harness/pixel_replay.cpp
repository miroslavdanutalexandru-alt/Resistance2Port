/* Offline pixel replay for the NCS harness (NATIVE_RE §9.13d; run_harness.ps1 -Pixels): every harness frame is drawn
 * twice by one small deterministic reference rasteriser into offscreen colour + depth buffers and the two are diffed.
 *   guest   the lifted emitters' FIFO words (the late copy: deferred SPU index patches applied), walked like the RSX
 *           (JUMP / CALL / RETURN, incrementing / non-incrementing packets, TRANSFORM_CONSTANT_LOAD advance) into a
 *           register file and the 468 transform constants; a draw is SET_BEGIN_END(prim) .. SET_BEGIN_END(0)
 *   native  the r2nv_ndraw records r2_native.cpp hands to r2nv_push_run (what VKR2Native.cpp consumes): v2 records'
 *           register words over the run's inherited state, their fixed fields (1738 / 1690 / 181C / 1820 / 1834 /
 *           183C), the run's inherited constants with the record's over them, index range first / count. Records
 *           VKR2Native.cpp would not draw natively (DEFERRED, no 181C, COVF, WOVF, CINC, a guest draw beyond the records)
 *           fall back to the guest draw, as its fallback does; the guest draws past the records' end are TRUNC-safe
 *           (only min(guest, records) are compared, as the VK side consumes records by guest draw index).
 * Not modelled (as on the VK side, which takes them from RPCS3): texture units (1A00-1BFF, 1840-187F), the VP ucode,
 * the primitive type. The FP is compared as on the VK side: the record's fp_hash against the ucode at SHADER_PROGRAM.
 * Viewport / clip / scissor are applied (rev-r2-native-s4): window = ndc * VIEWPORT_SCALE (0A30..0A38) +
 * VIEWPORT_OFFSET (0A20..0A28), rasterised only inside VIEWPORT_HORIZONTAL / VERTICAL (0A00 / 0A04) intersected with
 * SCISSOR (08C0 / 08C4), fragments with window z outside CLIP_MIN / CLIP_MAX (0394 / 0398) are clipped. The buffer
 * samples window space [0, 2048)^2 at 16 x 16 window pixels per sample; the inherited state is a 2048 viewport over it.
 * Each of these registers is also a per-draw mutation (the record's word, or the inherited state if the record does
 * not carry it). Not applied: surface clip / window offset (0200-0204 / 02B8), the window origin, w (no perspective).
 * A draw its own depth state hides when drawn alone (NEVER, EQUAL / GREATER against the cleared depth: the shrub cases)
 * is mutation-tested with the depth test off on both sides; the negative control corrupts the first native draw that
 * covers pixels alone. Both counts are in the summary line.
 * The reference rasteriser is not the RSX: vertex positions and index contents are synthetic hashes of the exact
 * addresses / registers that select them, so a pixel match means every input the draw consumes is identical, not that
 * the RSX would shade these pixels. Real-RSX pixel parity stays with native_replay.ps1 on a capture. */
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include "r2_native_rec.h"

extern "C" uint32_t vm_read32(uint64_t a);
extern "C" uint16_t vm_read16(uint64_t a);
void c2_frame(uint32_t k, uint32_t put0, uint32_t put1, const std::string& late, const std::vector<uint32_t>& reg_init);   /* c2_check.cpp, NATIVE_RE 21 */
void c2_summary(std::string& lines);
bool c2_ok();

namespace {

/* the buffer samples window space [0, 2048)^2 at one sample per S x S window pixels */
constexpr int W = 128, H = 128, NREG = 0x10000 / 4, NC = 468;
constexpr float S = 2048.0f / W;

struct Draw {
    std::vector<uint32_t> reg;                 /* NREG */
    std::vector<uint32_t> c;                   /* NC * 4 */
    std::vector<std::pair<uint32_t, uint32_t>> ranges;
    bool indexed = true;
    uint32_t prim = 0;
    bool fph = false; uint32_t fp_hash = 0, fp_len = 0;   /* native: the record's FP identity */
};

struct Img { std::vector<uint32_t> col; std::vector<float> z; Img() : col(W * H, 0), z(W * H, 1.0f) {} };

std::vector<r2nv_ndraw> g_recs;
uint32_t g_ovr_m = 0, g_ovr_v = 0, g_kt[18] = {}, g_kc[18] = {};   /* a mutation of inherited (RPCS3-side) state for the native draw */
bool g_zoff = false;   /* both sides: depth test off (a draw its own depth state hides when drawn alone, see px_frame) */
const bool g_defer = [] { const char* e = getenv("R2_NATIVE_DEFER"); return e && *e && *e != '0'; }();   /* VKR2Native.cpp's switch */
uint32_t g_frames = 0, g_fail = 0, g_draws = 0, g_native = 0, g_fallback = 0, g_mut = 0, g_mut_caught = 0, g_empty = 0, g_neg = 0, g_neg_caught = 0,
         g_zoff_draws = 0, g_hidden = 0, g_defn = 0;
std::string g_lines;

uint32_t fnv(uint32_t h, uint32_t v) { for (int i = 0; i < 4; i++) { h ^= (v >> (8 * i)) & 0xFF; h *= 16777619u; } return h; }
uint32_t mix(uint32_t x) { x ^= x >> 16; x *= 0x7FEB352Du; x ^= x >> 15; x *= 0x846CA68Bu; x ^= x >> 16; return x; }
float f32(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }
float unit(uint32_t h) { return (float)(h & 0xFFFFFF) / 16777216.0f; }    /* [0, 1) */

bool unp_reg(uint32_t m) { return (m >= 0x1A00 && m < 0x1C00) || (m >= 0x1840 && m < 0x1880) || m == 0x08E4; }
/* the state the reference rasteriser consumes besides the index stream / constants / FP: vertex arrays, VP start and
   in / out masks, shader control, the raster and output-merger registers */
bool px_reg(uint32_t m)
{
    return (m >= 0x1680 && m < 0x16C0) || (m >= 0x1740 && m < 0x1780) || m == 0x1738 || m == 0x173C || m == 0x1690 ||
           m == 0x1EA0 || m == 0x1FF0 || m == 0x1FF4 || m == 0x1D60 || (m >= 0x0300 && m < 0x0380) ||
           (m >= 0x0A60 && m < 0x0A80) || (m >= 0x1830 && m < 0x1840) || m == 0x181C || m == 0x1820;
}

uint32_t fp_key_guest(const Draw& d, const Draw* ref)
{
    const uint32_t a = d.reg[0x08E4 / 4] & ~3u;
    if (ref && ref->fph) {
        uint32_t h = 2166136261u;   /* the VK side's FNV-1a over the record's fp_len bytes at SHADER_PROGRAM */
        for (uint32_t i = 0; i < ref->fp_len; i++) { h ^= (vm_read32(a + (i & ~3u)) >> (24 - 8 * (i & 3))) & 0xFF; h *= 16777619u; }
        return h;
    }
    return d.reg[0x08E4 / 4];
}

void raster(const Draw& d, uint32_t fpkey, Img& im)
{
    const auto R = [&](uint32_t m) { return d.reg[m / 4]; };
    uint32_t h = fnv(2166136261u, fpkey);
    h = fnv(h, d.prim);
    for (uint32_t m = 0; m < 0x10000; m += 4) if (px_reg(m)) h = fnv(h, R(m) ^ m);
    uint32_t hc = 2166136261u, hv = 2166136261u;
    for (uint32_t i = 0; i < NC * 4; i++) hc = fnv(hc, d.c[i]);
    const uint32_t src = mix(h ^ hc);
    /* the vertex seed: every vertex-array register (offset / format / base) and the whole constant file, as a VP may
       consume any of them for the position (c32..35, the tie VPs' position rows, are also applied below) */
    for (uint32_t m = 0x1680; m < 0x16C0; m += 4) hv = fnv(hv, R(m));
    for (uint32_t m = 0x1740; m < 0x1780; m += 4) hv = fnv(hv, R(m));
    hv = fnv(fnv(hv, R(0x1738)), hc);
    const uint32_t a0 = hv, bi = R(0x173C);
    const uint32_t isz = (R(0x1820) & 0x10) ? 2 : 4, ib = R(0x181C);
    float M[16];
    for (int r = 0; r < 4; r++) for (int j = 0; j < 4; j++) M[r * 4 + j] = f32(d.c[(32 + r) * 4 + j]);
    std::vector<uint32_t> idx;
    for (const auto& [first, cnt] : d.ranges)
        for (uint32_t i = 0; i < cnt; i++) {
            const uint32_t n = first + i;
            uint32_t v = n;
            if (d.indexed) {
                const uint32_t ea = ib + n * isz;
                v = (isz == 2 ? vm_read16(ea) : vm_read32(ea)) ^ (mix(ea * 2654435761u + isz) & 0xFFF);
            }
            idx.push_back(v + bi);
        }
    /* viewport transform: window = ndc * VIEWPORT_SCALE + VIEWPORT_OFFSET (0A30.. / 0A20..); the raster rectangle is
       VIEWPORT_HORIZONTAL / VERTICAL (0A00 / 0A04: x | w << 16) intersected with SCISSOR (08C0 / 08C4); window z
       outside CLIP_MIN / CLIP_MAX (0394 / 0398) is clipped */
    const float ox = f32(R(0x0A20)), oy = f32(R(0x0A24)), oz = f32(R(0x0A28)), sx = f32(R(0x0A30)), sy = f32(R(0x0A34)), sz = f32(R(0x0A38));
    const float cmin = f32(R(0x0394)), cmax = f32(R(0x0398));
    const float rx0 = (float)std::max(R(0x0A00) & 0xFFFF, R(0x08C0) & 0xFFFF),
                rx1 = (float)std::min((R(0x0A00) & 0xFFFF) + (R(0x0A00) >> 16), (R(0x08C0) & 0xFFFF) + (R(0x08C0) >> 16)),
                ry0 = (float)std::max(R(0x0A04) & 0xFFFF, R(0x08C4) & 0xFFFF),
                ry1 = (float)std::min((R(0x0A04) & 0xFFFF) + (R(0x0A04) >> 16), (R(0x08C4) & 0xFFFF) + (R(0x08C4) >> 16));
    auto vtx = [&](uint32_t v, float out[3]) {
        uint32_t s = mix(v * 0x9E3779B1u ^ a0);
        /* the c32..35 transform (the tie VPs' position rows) folded in by its result's bits: the synthetic constants are
           arbitrary floats (overflow / NaN are deterministic here), and every changed bit moves the vertex */
        const float p[4] = {unit(mix(s)) * 2 - 1, unit(mix(s + 1)) * 2 - 1, unit(mix(s + 2)), 1.0f};
        for (int r = 0; r < 4; r++) {
            const float q = M[r * 4] * p[0] + M[r * 4 + 1] * p[1] + M[r * 4 + 2] * p[2] + M[r * 4 + 3];
            uint32_t u; memcpy(&u, &q, 4);
            s = mix(s ^ u ^ (uint32_t)r << 28);
        }
        out[0] = ((unit(mix(s + 3)) * 2 - 1) * sx + ox) / S;   /* buffer units */
        out[1] = ((unit(mix(s + 4)) * 2 - 1) * sy + oy) / S;
        out[2] = unit(mix(s + 5)) * sz + oz;
    };
    const bool cull = R(0x183C) != 0, ccw = R(0x1834) == 0x901;
    const uint32_t cface = R(0x1830);
    const bool ztest = R(0x0A74) != 0, zwrite = R(0x0A70) != 0;
    const uint32_t zfunc = R(0x0A6C);
    const bool off = R(0x0A68) != 0;
    const float units = f32(R(0x0A7C)), factor = f32(R(0x0A78));
    const bool atest = R(0x0304) != 0;
    const uint32_t afunc = R(0x0308), aref = R(0x030C) & 0xFF, cmask = R(0x0324);
    const bool blend = R(0x0310) != 0;
    const uint32_t bf = R(0x0314), bd = R(0x0318);
    uint32_t wmask = 0;
    for (int ch = 0; ch < 4; ch++) if ((cmask >> (8 * ch)) & 0xFF) wmask |= 0xFFu << (8 * ch);
    auto cmp = [](uint32_t f, float a, float b) {
        switch (f) { case 0x200: return false; case 0x201: return a < b; case 0x202: return a == b; case 0x203: return a <= b;
                     case 0x204: return a > b; case 0x205: return a != b; case 0x206: return a >= b; default: return true; }
    };
    for (size_t t = 0; t + 2 < idx.size(); t += 3) {
        float v[3][3];
        for (int i = 0; i < 3; i++) vtx(idx[t + i], v[i]);
        const float area = (v[1][0] - v[0][0]) * (v[2][1] - v[0][1]) - (v[2][0] - v[0][0]) * (v[1][1] - v[0][1]);
        if (area == 0 || !std::isfinite(area)) continue;
        const bool front = (area > 0) == ccw;
        if (cull && (cface == 0x408 || (cface == 0x404 ? front : !front))) continue;
        float zb = 0;
        if (off) {
            const float dzx = std::fabs(((v[1][2] - v[0][2]) * (v[2][1] - v[0][1]) - (v[2][2] - v[0][2]) * (v[1][1] - v[0][1])) / area);
            const float dzy = std::fabs(((v[2][2] - v[0][2]) * (v[1][0] - v[0][0]) - (v[1][2] - v[0][2]) * (v[2][0] - v[0][0])) / area);
            zb = factor * std::fmax(dzx, dzy) + units * (1.0f / 16777216.0f);
            if (!std::isfinite(zb)) zb = 0;
        }
        const int x0 = std::max(0, (int)std::floor(std::fmin(v[0][0], std::fmin(v[1][0], v[2][0])))),
                  x1 = std::min(W - 1, (int)std::ceil(std::fmax(v[0][0], std::fmax(v[1][0], v[2][0])))),
                  y0 = std::max(0, (int)std::floor(std::fmin(v[0][1], std::fmin(v[1][1], v[2][1])))),
                  y1 = std::min(H - 1, (int)std::ceil(std::fmax(v[0][1], std::fmax(v[1][1], v[2][1]))));
        /* the fragment colour: the draw's state hash, the triangle's vertex indices and the pixel (alpha varies too, so an
           alpha test passes some fragments and rejects others) */
        const uint32_t tri = mix(src ^ idx[t] * 0x2545F491u ^ idx[t + 1] * 0x9E3779B1u ^ idx[t + 2] * 0x85EBCA77u);
        for (int y = y0; y <= y1; y++)
            for (int x = x0; x <= x1; x++) {
                const float px = x + 0.5f, py = y + 0.5f;
                if (px * S < rx0 || px * S >= rx1 || py * S < ry0 || py * S >= ry1) continue;
                float w0 = (v[1][0] - px) * (v[2][1] - py) - (v[2][0] - px) * (v[1][1] - py);
                float w1 = (v[2][0] - px) * (v[0][1] - py) - (v[0][0] - px) * (v[2][1] - py);
                float w2 = (v[0][0] - px) * (v[1][1] - py) - (v[1][0] - px) * (v[0][1] - py);
                if (area < 0) { w0 = -w0; w1 = -w1; w2 = -w2; }
                if (w0 < 0 || w1 < 0 || w2 < 0) continue;
                const float aa = std::fabs(area);
                float z = (w0 * v[0][2] + w1 * v[1][2] + w2 * v[2][2]) / aa;
                if (!(z >= cmin && z <= cmax)) continue;
                z = std::fmin(1.0f, std::fmax(0.0f, z + zb));
                const int o = y * W + x;
                uint32_t c = mix(tri + (uint32_t)o * 0x27D4EB2Fu);
                if (atest && !cmp(afunc, (float)(c >> 24), (float)aref)) continue;
                if (ztest) { if (!cmp(zfunc, z, im.z[o])) continue; if (zwrite) im.z[o] = z; }
                if (blend) c = mix(c ^ (im.col[o] * (2 * (bd & 0xFF) + 1)) ^ bf);
                im.col[o] = (im.col[o] & ~wmask) | (c & wmask);
            }
    }
}

uint32_t diff(const Img& a, const Img& b)
{
    uint32_t n = 0;
    for (int i = 0; i < W * H; i++) if (a.col[i] != b.col[i] || memcmp(&a.z[i], &b.z[i], 4)) n++;
    return n;
}
uint32_t covered(const Img& a)
{
    uint32_t n = 0;
    for (int i = 0; i < W * H; i++) if (a.col[i] || a.z[i] != 1.0f) n++;
    return n;
}

/* the guest FIFO walk: [put0, put1) from the late copy (big-endian words), JUMP / CALL targets from guest memory */
/* the state a run inherits (the same on both sides, as RPCS3's registers / tc0 on the VK side): visible by default, so
   runs that never write the colour mask / depth registers still put pixels down (zero would draw nothing) */
std::vector<uint32_t> inherited()
{
    std::vector<uint32_t> reg(NREG, 0);
    reg[0x0324 / 4] = 0x01010101; reg[0x0A74 / 4] = 1; reg[0x0A70 / 4] = 1; reg[0x0A6C / 4] = 0x203;
    /* a 2048 x 2048 viewport over the whole buffer, scissor 4096 (the RSX reset value), depth range / clip [0, 1] */
    reg[0x0A00 / 4] = reg[0x0A04 / 4] = 2048u << 16;
    reg[0x08C0 / 4] = reg[0x08C4 / 4] = 4096u << 16;
    reg[0x0A20 / 4] = reg[0x0A24 / 4] = reg[0x0A30 / 4] = reg[0x0A34 / 4] = 0x44800000u;   /* 1024.0 */
    reg[0x0A38 / 4] = reg[0x0398 / 4] = 0x3F800000u;
    return reg;
}

bool walk(uint32_t put0, uint32_t put1, const std::string& late, std::vector<Draw>& out, std::string& err)
{
    std::vector<uint32_t> reg = inherited(), c(NC * 4, 0);
    uint32_t load = 0;
    auto rd = [&](uint32_t a) -> uint32_t {
        if (a >= put0 && a + 4 <= put1) { uint32_t v; memcpy(&v, &late[a - put0], 4); return _byteswap_ulong(v); }
        return vm_read32(a);
    };
    std::vector<uint32_t> stack;
    Draw cur; bool open = false;
    uint32_t a = put0;
    for (uint32_t steps = 0; a != put1; steps++) {
        if (steps > 4000000) { err = "walk does not end"; return false; }
        const uint32_t w = rd(a);
        if ((w & 0xE0000003u) == 0x20000000u) { a = w & 0x1FFFFFFCu; continue; }
        if ((w & 3) == 1) { a = w & ~3u; continue; }
        if ((w & 3) == 2) { stack.push_back(a + 4); a = w & ~3u; continue; }
        if ((w & 0xFFFF0003u) == 0x00020000u) {
            if (stack.empty()) { err = "RETURN without CALL"; return false; }
            a = stack.back(); stack.pop_back(); continue;
        }
        if (w & 0xA0000003u) { a += 4; continue; }
        const uint32_t n = (w >> 18) & 0x7FF, m = w & 0xFFFC;
        const bool ni = (w & 0x40000000u) != 0;
        for (uint32_t j = 0; j < n; j++) {
            const uint32_t v = rd(a + 4 + 4 * j), mm = ni ? m : (m + 4 * j) & 0xFFFC;
            if (mm == 0x1808) {
                if (v) { cur = Draw(); cur.prim = v; open = true; }
                else if (open) { cur.reg = reg; cur.c = c; out.push_back(std::move(cur)); cur = Draw(); open = false; }
            } else if (mm == 0x1824) { if (open) { cur.indexed = true; cur.ranges.emplace_back(v & 0xFFFFFF, (v >> 24) + 1); } }
            else if (mm == 0x1814) { if (open) { cur.indexed = false; cur.ranges.emplace_back(v & 0xFFFFFF, (v >> 24) + 1); } }
            else if (mm >= 0x1F00 && mm < 0x1F80) {
                const uint32_t id = load + (mm - 0x1F00) / 16;
                if (id < NC) c[id * 4 + ((mm - 0x1F00) / 4) % 4] = v;
            } else {
                if (mm == 0x1EFC) load = v;
                if (mm != 0x0100) reg[mm / 4] = v;
            }
        }
        if (!ni && m >= 0x1F00 && m < 0x1F80) load += n / 4;
        a += 4 + 4 * n;
    }
    return true;
}

/* the native draw k from record r over the run's inherited state (zero registers / constants here, as the walk's) */
bool native_draw(const r2nv_ndraw& r, const Draw& g, Draw& d)
{
    if (r.flags & (R2NV_D_COVF | R2NV_D_WOVF | R2NV_D_CINC)) return false;
    /* a deferred (00664B54) draw: with R2_NATIVE_DEFER=1 the VK side takes 181C / 1820 and the one draw-clause range RPCS3
       decoded from the SPU-patched words (the late copy's); else it falls back */
    const bool def = (r.flags & R2NV_D_DEFERRED) != 0;
    std::vector<std::pair<uint32_t, uint32_t>> dr;
    if (def) {
        if (!g_defer || !g.indexed) return false;
        for (const auto& [f, c] : g.ranges)   /* RPCS3's draw clause appends a contiguous range to the last one */
            if (!dr.empty() && dr.back().first + dr.back().second == f) dr.back().second += c; else dr.emplace_back(f, c);
        if (dr.size() != 1) return false;
    } else if (!(r.flags & R2NV_D_HAS181C)) return false;
    d.prim = g.prim;   /* the primitive type comes from RPCS3 on the VK side too */
    d.indexed = true;
    d.ranges = def ? dr : std::vector<std::pair<uint32_t, uint32_t>>{{r.first, r.count}};
    d.reg = r.nw ? inherited() : g.reg;   /* slice-1 records (nw 0): fixed fields only, as the VK side */
    for (uint32_t j = 0; j < r.nw && j < R2NV_MAX_W; j++) if (!unp_reg(r.wm[j])) d.reg[r.wm[j] / 4] = r.wv[j];
    for (uint32_t m = 0; m < 0x10000; m += 4) if (unp_reg(m)) d.reg[m / 4] = g.reg[m / 4];   /* from RPCS3 on the VK side */
    d.reg[0x1738 / 4] = (r.flags & R2NV_D_HAS1738) ? r.r1738 : g.reg[0x1738 / 4];   /* sky / bucket 9 never write 1738: RPCS3's */
    d.reg[0x181C / 4] = def ? g.reg[0x181C / 4] : r.r181c; d.reg[0x1820 / 4] = def ? g.reg[0x1820 / 4] : r.r1820;
    if (r.flags & R2NV_D_HAS1690) d.reg[0x1690 / 4] = r.r1690;
    if (r.flags & R2NV_D_HAS1834) d.reg[0x1834 / 4] = r.r1834;
    if (r.flags & R2NV_D_HAS183C) d.reg[0x183C / 4] = r.r183c;
    d.c.assign(NC * 4, 0);
    for (uint32_t j = 0; j < r.nc && j < R2NV_MAX_C; j++)
        if (r.cid[j] < NC) for (int l = 0; l < 4; l++) d.c[r.cid[j] * 4 + l] = r.cv[j][l];
    d.fph = (r.flags & R2NV_D_FPH) != 0; d.fp_hash = r.fp_hash; d.fp_len = r.fp_len;
    if (g_ovr_m) d.reg[g_ovr_m / 4] = g_ovr_v;
    if (g_zoff) d.reg[0x0A74 / 4] = 0;
    return true;
}

void render(const std::vector<Draw>& gd, const std::vector<r2nv_ndraw>& recs, Img& gi, Img& ni, uint32_t* nat, uint32_t* fb,
            size_t lo = 0, size_t hi = SIZE_MAX)
{
    const size_t n = std::min(gd.size(), recs.size());
    for (size_t k = lo; k < gd.size() && k < hi; k++) {
        Draw nd, gz;
        if (g_zoff) { gz = gd[k]; gz.reg[0x0A74 / 4] = 0; }
        const Draw& g = g_zoff ? gz : gd[k];
        if (k < n && native_draw(recs[k], gd[k], nd)) {
            raster(g, fp_key_guest(g, &nd), gi);
            raster(nd, nd.fph ? nd.fp_hash : nd.reg[0x08E4 / 4], ni);
            if (nat) { ++*nat; if (recs[k].flags & R2NV_D_DEFERRED) g_defn++; }
        } else if (k < n) {
            raster(g, fp_key_guest(g, nullptr), gi);
            raster(g, fp_key_guest(g, nullptr), ni);   /* VKR2Native.cpp's fallback: RPCS3's own draw */
            if (fb) ++*fb;
        }
        /* k >= n: TRUNC (guest stopped) cannot happen here; guest draws beyond the records fall back (and match) */
        else { raster(g, fp_key_guest(g, nullptr), gi); raster(g, fp_key_guest(g, nullptr), ni); if (fb) ++*fb; }
    }
}

void ppm(const std::string& path, const Img& im)
{
    if (FILE* f = fopen(path.c_str(), "wb")) {
        fprintf(f, "P6\n%d %d\n255\n", W, H);
        for (int i = 0; i < W * H; i++) { const uint32_t c = im.col[i]; const unsigned char p[3] = {(unsigned char)(c >> 16), (unsigned char)(c >> 8), (unsigned char)c}; fwrite(p, 1, 3, f); }
        fclose(f);
    }
}

} // namespace

void px_run_begin() { g_recs.clear(); }
void px_push(const r2nv_ndraw* d, uint32_t n) { g_recs.insert(g_recs.end(), d, d + n); }

/* one harness frame; corrupt = the negative control (the first natively drawn record that covers pixels alone: first index + 1) */
bool px_frame(uint32_t k, uint32_t put0, uint32_t put1, const std::string& late, const char* outdir, bool corrupt)
{
    std::vector<Draw> gd;
    std::string err;
    char t[512];
    if (!walk(put0, put1, late, gd, err)) {
        snprintf(t, sizeof t, "frame %u: FIFO walk failed (%s)\n", k, err.c_str());
        g_lines += t; g_fail++; g_frames++; return false;
    }
    if (!corrupt) c2_frame(k, put0, put1, late, inherited());
    std::vector<r2nv_ndraw> recs = g_recs;
    bool cdone = false;
    /* the solo coverage of guest draw d (alone over the inherited buffer, its own state) */
    const auto solo = [&](size_t d) { Img g1, n1; render(gd, g_recs, g1, n1, nullptr, nullptr, d, d + 1); return covered(g1); };
    if (corrupt)
        for (size_t d = 0; d < std::min(gd.size(), recs.size()); d++) {
            Draw probe;   /* the first natively drawn record that puts pixels down alone (a NEVER / EQUAL-vs-clear depth draw cannot show a diff) */
            if (!(recs[d].flags & R2NV_D_DEFERRED) && native_draw(recs[d], gd[d], probe) && solo(d)) { recs[d].first += 1; cdone = true; break; }
        }
    Img gi, ni;
    uint32_t nat = 0, fb = 0;
    render(gd, recs, gi, ni, &nat, &fb);
    const uint32_t dpx = diff(gi, ni), cov = covered(gi);
    g_frames++; g_draws += (uint32_t)std::min(gd.size(), recs.size()); g_native += nat; g_fallback += fb;
    if (!cov && !gd.empty()) g_empty++;
    /* record-field mutations, every natively drawn draw rendered alone (later draws may hide it in the frame): first,
       count, 1834 (with culling on), the last constant, a vertex-array register word, 1738 -- each must change pixels */
    uint32_t mt = 0, mc = 0;
    if (!corrupt) {
        const size_t n = std::min(gd.size(), recs.size());
        for (size_t d = 0; d < n; d++) {
            Draw probe;
            if (!native_draw(recs[d], gd[d], probe) || !recs[d].count) continue;
            /* a draw its own depth state hides alone (NEVER, EQUAL / GREATER against the cleared 1.0) is re-tested with
               the depth test off on both sides; one that still covers nothing (colour mask, cull, alpha) is not
               pixel-testable (its words stay with word_oracle) and is counted apart */
            g_zoff = false;
            if (!solo(d)) {
                g_zoff = true;
                if (!solo(d)) { g_zoff = false; g_hidden++; continue; }
                g_zoff_draws++;
            }
            for (int kind = 0; kind < 18; kind++) {
                std::vector<r2nv_ndraw> m = recs;
                r2nv_ndraw& r = m[d];
                bool ok = true;
                const auto P = [&](uint32_t mm) { return probe.reg[mm / 4]; };
                const auto u32f = [](float f) { uint32_t u; memcpy(&u, &f, 4); return u; };
                const auto half = [&](uint32_t mm) {   /* the rectangle moved by half its size: its first half drops */
                    const uint32_t x = P(mm) & 0xFFFF, w = P(mm) >> 16;
                    return w < 2 ? 0u : (x + w / 2) | (w << 16);
                };
                const auto rhalf = [&](uint32_t vm, uint32_t sm) {   /* the scissor starting mid-way through the raster rect */
                    const uint32_t x0 = std::max(P(vm) & 0xFFFF, P(sm) & 0xFFFF),
                                   x1 = std::min((P(vm) & 0xFFFF) + (P(vm) >> 16), (P(sm) & 0xFFFF) + (P(sm) >> 16));
                    return x1 < x0 + 2 ? 0u : ((x0 + x1) / 2) | (4096u << 16);
                };
                const float sz = f32(P(0x0A38)), oz = f32(P(0x0A28)), zmid = oz + 0.5f * sz, zlo = oz + 0.25f * sz;
                const bool zvis = !g_zoff && P(0x0A74) && P(0x0A70);
                uint32_t mm = 0, mv = 0;
                switch (kind) {
                case 0: if (r.flags & R2NV_D_DEFERRED) ok = false; else r.first += 1; break;   /* + 3 would only drop one triangle and add one: often hidden; a deferred draw's range is the guest's */
                case 1: if (r.flags & R2NV_D_DEFERRED) ok = false; else r.count += 30; break;
                case 2: if (!(r.flags & R2NV_D_HAS1834) || !probe.reg[0x183C / 4]) ok = false; else r.r1834 = r.r1834 == 0x901 ? 0x900 : 0x901; break;
                case 3: if (!r.nc) ok = false; else r.cv[r.nc - 1][0] ^= 0x00400000u; break;
                case 4: {
                    ok = false;
                    for (uint32_t j = 0; j < r.nw && j < R2NV_MAX_W; j++)
                        if ((r.wm[j] >= 0x1680 && r.wm[j] < 0x16C0) || (r.wm[j] >= 0x1740 && r.wm[j] < 0x1780)) { r.wv[j] ^= 0x10; ok = true; break; }
                    break;
                }
                case 5: if (!(r.flags & R2NV_D_HAS1738)) ok = false; else r.r1738 ^= 0x10; break;
                /* viewport / clip / scissor: the record's word when it carries the register, else the inherited state */
                case 6: mm = 0x0A00; mv = half(mm); break;
                case 7: mm = 0x0A04; mv = half(mm); break;
                case 8: mm = 0x0A20; mv = u32f(f32(P(mm)) + 0.5f * std::fabs(f32(P(0x0A30)))); break;
                case 9: mm = 0x0A24; mv = u32f(f32(P(mm)) + 0.5f * std::fabs(f32(P(0x0A34)))); break;
                case 10: mm = 0x0A30; mv = u32f(f32(P(mm)) * 0.5f); break;
                case 11: mm = 0x0A34; mv = u32f(f32(P(mm)) * 0.5f); break;
                case 12: if (zvis) { mm = 0x0A38; mv = u32f(sz * 0.5f); } break;
                case 13: if (zvis) { mm = 0x0A28; mv = u32f(oz + 0.25f * sz); } break;
                case 14: if (zlo > f32(P(0x0394)) && zlo < f32(P(0x0398))) { mm = 0x0398; mv = u32f(zlo); } break;   /* a quarter in: clipping only the far half can stay hidden behind the draw's own near fragments */
                case 15: if (zmid > f32(P(0x0394)) && zmid < f32(P(0x0398))) { mm = 0x0394; mv = u32f(zmid); } break;
                case 16: mm = 0x08C0; mv = rhalf(0x0A00, mm); break;
                case 17: mm = 0x08C4; mv = rhalf(0x0A04, mm); break;
                }
                if (kind >= 6) {
                    if (!mm || !mv || mv == P(mm) || !std::isfinite(f32(mv)) && (mm >= 0x0A20 || mm < 0x0400)) ok = false;
                    else {
                        bool inrec = false;
                        for (uint32_t j = 0; j < r.nw && j < R2NV_MAX_W; j++) if (r.wm[j] == mm) { r.wv[j] = mv; inrec = true; }
                        if (!inrec || !r.nw) { g_ovr_m = mm; g_ovr_v = mv; }
                    }
                }
                if (!ok) continue;
                Img g2, n2;
                render(gd, m, g2, n2, nullptr, nullptr, d, d + 1);
                g_ovr_m = 0;
                mt++; g_kt[kind]++;
                if (diff(g2, n2)) { mc++; g_kc[kind]++; }
                else {
                    Img g3, n3;
                    render(gd, recs, g3, n3, nullptr, nullptr, d, d + 1);
                    const Draw& gg = gd[d];
                    snprintf(t, sizeof t, "  frame %u draw %zu: mutation %d not visible (draw alone covers %u px; first %u count %u guest %u..+%u x%zu, 183C %X 1830 %X, 0324 %X, 0A74 %X 0A6C %X, 0304 %X)\n",
                             k, d, kind, covered(g3), recs[d].first, recs[d].count, gg.ranges.empty() ? 0 : gg.ranges[0].first,
                             gg.ranges.empty() ? 0 : gg.ranges[0].second, gg.ranges.size(), gg.reg[0x183C / 4], gg.reg[0x1830 / 4], gg.reg[0x0324 / 4], gg.reg[0x0A74 / 4],
                             gg.reg[0x0A6C / 4], gg.reg[0x0304 / 4]);
                    g_lines += t;
                }
            }
            g_zoff = false;
        }
        g_mut += mt; g_mut_caught += mc;
    }
    snprintf(t, sizeof t, "frame %u: guest draws %zu, records %zu, native %u, fallback %u, covered px %u, diff px %u, mutations %u/%u%s\n",
             k, gd.size(), recs.size(), nat, fb, cov, dpx, mc, mt, corrupt ? (dpx ? " (corrupt: caught)" : cdone ? " (corrupt: MISSED)" : nat ? " (corrupt: no native draw visible alone)" : " (corrupt: no native draw)") : (dpx ? " PIXEL-DIFF" : ""));
    g_lines += t;
    if (corrupt ? (!dpx && cdone) : dpx) g_fail++;
    if (corrupt && cdone) { g_neg++; g_neg_caught += dpx != 0; }
    if (dpx && !corrupt) {
        ppm(std::string(outdir) + "\\px_f" + std::to_string(k) + "_guest.ppm", gi);
        ppm(std::string(outdir) + "\\px_f" + std::to_string(k) + "_native.ppm", ni);
    }
    return corrupt ? (dpx || !cdone) : !dpx;
}

bool px_summary(const char* outdir, bool corrupt)
{
    char t[512];
    snprintf(t, sizeof t, "pixel replay%s: %u frames, %u draws compared (%u native, %u fallback), %u frames with pixel diffs/misses, "
             "record mutations caught %u/%u, frames with no covered pixel %u, draws tested with depth off %u, draws invisible alone %u, deferred drawn natively %u (R2_NATIVE_DEFER %s)\n",
             corrupt ? " (NEGATIVE CONTROL: first native record visible alone, first + 1)" : "", g_frames, g_draws, g_native, g_fallback, g_fail, g_mut_caught, g_mut, g_empty, g_zoff_draws, g_hidden, g_defn, g_defer ? "on" : "off");
    g_lines += t;
    if (!corrupt) {
        std::string ks = "record mutations by kind (first, count, 1834, constant, vertex array, 1738, 0A00, 0A04, 0A20, 0A24, 0A30, 0A34, 0A38, 0A28, 0398, 0394, 08C0, 08C4):";
        for (int i = 0; i < 18; i++) ks += " " + std::to_string(g_kc[i]) + "/" + std::to_string(g_kt[i]);
        ks += "\n"; g_lines += ks; fputs(ks.c_str(), stdout);
    }
    if (!corrupt) c2_summary(g_lines);
    if (corrupt) { snprintf(t, sizeof t, "negative control: corrupted frames showing a pixel diff %u/%u\n", g_neg_caught, g_neg); g_lines += t; fputs(t, stdout); }
    if (FILE* f = fopen((std::string(outdir) + "\\pixels.txt").c_str(), "w")) { fputs(g_lines.c_str(), f); fclose(f); }
    fputs(t, stdout);
    return !g_fail && g_mut_caught == g_mut && c2_ok();
}
