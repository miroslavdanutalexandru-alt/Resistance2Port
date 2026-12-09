/*
 * R2_NATIVE=shadow token model of the DECAL record-run callback 0061C7B8 (bucket 0x38; NATIVE_RE §13, NCS_MAP_MISC.md §3).
 * Included by r2_native.cpp after r2_native_fixed.cpp (misc_draw / misc_out / misc_blend, the S2 helpers and the PPU FP
 * helpers of r2_native_ppufp.inc).
 *
 * 0061C7B8 (r30 = T = [r2 - 0x6F04], gctx = [[T-0x7FEC]]):
 *   0324 = 0x01010101, 0370 = 0xFFF0, 0A70 (depth mask) = 0, 0310 = 1, blend (0x302, 0x303, 0, 0x303) (00A92DD0), 1A1C/1A3C/1A5C = 0;
 *   0064D8F0(1, 1): tex 6 / 5; 00ADD9D8: 1680..168C. No polygon offset (0A68 / 0A78 / 0A7C) anywhere on this path.
 *   records (0x10: u16 type +2, entry list +4, u32 count +8) in four blocks while the remaining count != 0:
 *     block 1 type <= 1, 2 <= 3, 3 <= 5, 4 <= 7 (anything else ends the run): VP / formats / c20 / FP / 183C per record,
 *     then per 4-byte entry {u16 item, u8 b, u8 b3} (item = [[T-0x8000]] + idx*0x80):
 *       c20 colour (fade table or the LUT key), c16 (blocks 2 / 4: LUT[b3]), 183C, c31, c32..34 (blocks 1 / 2),
 *       c28 / c29, c10, material (patch FP slots 1.., tex 0 (/1) / 2, blend: additive when mat byte 0x11 == 2),
 *       blocks 1 / 2: 00643568 (lifted, called here into free stack) when the u64 at item+0x20 changes, FP slots 6..;
 *       blocks 3 / 4: p = [[[T-0x7F24]+0x80] + 4*key], FP slots 6.. from p (+ scaled copy), 00ADDA70 (c18, rows, c28/c29)
 *       00A92F98 (FP ring), 00ADDCE8 (1738 / 181C / 1820 / 1714, DRAW_INDEX_ARRAY triangles)
 *   block 2 (only) checks the FIFO room first per entry (<= 0x7FFF: straight to the epilogue).
 * RE: q16\dec24.c:58, dec28.c:1028+, lifted func_0061C7B8 / 00ADDA70 / 00ADDCE8 / 00ADD9D8 / 0064D8F0.
 * Not modelled: the epilogue (loc_0061EFC8), a room check failing because of the guest's own FIFO use in this run.
 */
namespace {

using namespace tfp;

double dc_lf(uint32_t ea)
{
    const uint32_t u = ld32(ea);
    float f;
    memcpy(&f, &u, 4);
    return f;
}

uint32_t dc_sf(double d)
{
    const float f = (float)d;
    uint32_t u;
    memcpy(&u, &f, 4);
    return u;
}

double dc_i2f(uint32_t u) { return ppu_frsp((double)(int64_t)(uint64_t)u); }

/* fsel(fsub(x, k), k, x): min against k */
double dc_min(double x, double k) { return ppu_fsub(x, k) >= 0.0 ? k : x; }

/* [[T-0x7FDC]+4] & ~0xF  -  ([[[T-0x7FD8] + 4*[[T-0x7FD4]+0x70]] + 8] + 0xF) & ~0xF, clamped at 0 (as int32) */
int32_t dc_room(uint32_t t)
{
    const uint32_t end = ld32(ld32(t - 0x7FDC) + 4) & ~0xFu;
    const uint32_t c = ld32(ld32(t - 0x7FD8) + 4 * ld32(ld32(t - 0x7FD4) + 0x70));
    const int32_t r = (int32_t)(end - ((ld32(c + 8) + 0xF) & ~0xFu));
    return r < 0 ? 0 : r;
}

/* 00ADDCE8(item): 1738, 181C / 1820, 1714 = 0, TRIANGLES with the DRAW_INDEX_ARRAY words of u16 count item+2 from 0 */
void dc_draw(S2& s, uint32_t it)
{
    s.st.reg[0x1738] = ld32(it + 8) & 0x7FFFFFFFu;
    s.st.reg[0x181C] = ld32(it + 4) & 0x1FFFFFFFu;
    s.st.reg[0x1820] = (ld32(it + 4) >> 31) | 0x10u;
    s.st.reg[0x1714] = 0;
    const uint32_t cnt = ld16(it + 2), full = cnt >> 8, rem = cnt & 0xFF;
    std::vector<uint32_t> w;
    for (uint32_t k = 0; k < full; k++) w.push_back(0xFF000000u + 0x100u * k);
    if (rem) w.push_back((rem - 1) << 24 | ((full * 0x100u) & 0xFFFFFFu));
    misc_draw(s, 5, false, w.data(), (uint32_t)w.size());
}

/* 00ADDA70(item, p): c18 = [p][0..3], 3 rows per u16 index of [item+0x20] (u16 item+0x24 of them) from [[p]+0x10]
   at c(0x20 + 3k) (the guest's counter is already incremented), then c28 / c29 = M (= [p+0x1C]) times item+0x50 / item+0x60 */
void dc_adda70(S2& s, uint32_t it, uint32_t p)
{
    const uint32_t q = ld32(p);
    s2_c_ea(s, 18, q);
    const uint32_t nk = ld16(it + 0x24), lst = ld32(it + 0x20);
    for (uint32_t k = 0; k < nk; k++) {
        const uint32_t row = ld32(q + 0x10) + (uint32_t)ld16(lst + 2 * k) * 0x30;
        for (uint32_t r = 0; r < 3; r++) s2_c_ea(s, 0x20 + 3 * k + r, row + 16 * r);
    }
    const uint32_t m = ld32(p + 0x1C);
    for (uint32_t h = 0; h < 2; h++) {
        const uint32_t v = it + (h ? 0x60 : 0x50);
        const double x = dc_lf(v), y = dc_lf(v + 4), z = dc_lf(v + 8);
        uint32_t c[3];
        for (uint32_t j = 0; j < 3; j++) {
            const double a = ppu_fmuls(dc_lf(m + 0x10 + 4 * j), y);
            const double b = ppu_fmadds(dc_lf(m + 4 * j), x, a);
            c[j] = dc_sf(ppu_fmadds(dc_lf(m + 0x20 + 4 * j), z, b));
        }
        s2_c(s, 0x1C + h, c[0], c[1], c[2], 0);
    }
}

/* the 20 words at o (o0..o19, floats) scaled in place: o0..2 += K1 * (o4..6 + o8..10), o4..6 / o8..10 *= K0 */
void dc_scale(uint32_t o, double k1, double k0)
{
    for (uint32_t j = 0; j < 3; j++) {
        const double a = ppu_fmadds(dc_lf(o + 0x10 + 4 * j), k1, dc_lf(o + 4 * j));
        const double b = ppu_fmadds(dc_lf(o + 0x20 + 4 * j), k1, a);
        const uint32_t m4 = dc_sf(ppu_fmuls(dc_lf(o + 0x10 + 4 * j), k0));
        const uint32_t m8 = dc_sf(ppu_fmuls(dc_lf(o + 0x20 + 4 * j), k0));
        st32(o + 4 * j, dc_sf(b));
        st32(o + 0x10 + 4 * j, m4);
        st32(o + 0x20 + 4 * j, m8);
    }
}

struct Dc {
    ppu_context* ctx = nullptr;
    uint32_t t = 0, r2 = 0, fade = 0, ptab = 0, base = 0, lut = 0, mats = 0, r3 = 0, out = 0, r1 = 0;
    double k = 0, k8c = 0, kffc = 0, k50 = 0, kef8 = 0, k1 = 0, k0 = 0;
    double f19 = 0, f20 = 0, f21 = 0, f22 = 0, f23 = 0, f24 = 0, f25 = 0, f26 = 0, f27 = 0, f28 = 0, f29 = 0;
};

/* the fade-table colour: P = fade + s16*0x40; returns s (the clamped sqrt), c20 xyz into c, w (before scaling) */
double dc_fade(const Dc& d, uint32_t it, int32_t fi, uint32_t b, uint32_t c[3], double& w, double& f30, double& f10)
{
    const uint32_t pp = d.fade + ((uint32_t)fi << 6);
    const double f31 = dc_i2f(ld32(it + 0x30));
    const double s = sqrt(dc_min(ppu_fdivs(f31, dc_lf(pp + 0xC)), d.k));
    w = ppu_fmadds(s, ppu_fsubs(dc_lf(pp + 0x2C), dc_lf(pp + 0x1C)), dc_lf(pp + 0x1C));
    if (b) w = ppu_fmuls(w, ppu_fmuls(dc_i2f(b), d.k8c));
    for (uint32_t j = 0; j < 3; j++)
        c[j] = dc_sf(ppu_fmadds(s, ppu_fsubs(dc_lf(pp + 0x20 + 4 * j), dc_lf(pp + 0x10 + 4 * j)), dc_lf(pp + 0x10 + 4 * j)));
    f30 = ppu_fmuls(dc_lf(pp + 0x30), ppu_fsubs(d.k, s));
    const double s2 = sqrt(dc_min(ppu_fdivs(f31, dc_lf(pp)), d.k));
    f10 = ppu_fmadds(ppu_fsubs(dc_lf(pp + 8), dc_lf(pp + 4)), s2, dc_lf(pp + 4));
    return s;
}

uint32_t dc_key(uint32_t it, uint32_t b)
{
    uint32_t key = ld32(it + 0x14);
    if (b) key = (key & ~0xFFu) | ((((key & 0xFFu) * b) >> 8) & 0xFFFFFFu);
    return key;
}

uint32_t dc_lut(const Dc& d, uint32_t i) { return dc_sf(dc_lf(d.lut + 4 * i)); }

/* c31 = (f10, f10, g, g), g = (K - f10) * K50; f13 = f19 / max(dot(item+0x40 - eye, axis), KEF8) unless u16 item+0x12 & 0x40 */
double dc_c31_f13(S2& s, const Dc& d, uint32_t it, double f10, double dflt)
{
    const uint32_t g = dc_sf(ppu_fmuls(ppu_fsubs(d.k, f10), d.k50)), f = dc_sf(f10);
    s2_c(s, 31, f, f, g, g);
    if (ld16(it + 0x12) & 0x40) return dflt;
    const double a = ppu_fmuls(ppu_fsubs(dc_lf(it + 0x44), d.f21), d.f24);
    const double bb = ppu_fmadds(ppu_fsubs(dc_lf(it + 0x40), d.f22), d.f25, a);
    const double dd = ppu_fmadds(ppu_fsubs(dc_lf(it + 0x48), d.f20), d.f23, bb);
    return ppu_fdivs(d.f19, ppu_fsub(dd, d.kef8) >= 0.0 ? dd : d.kef8);
}

/* material change: FP slots 1.. from mat+0x30, tex 0 (/ 1) / 2, blend (0x302, x, 0, x), x = 1 when byte mat+0x11 == 2 */
void dc_mat(S2& s, uint32_t fp, uint32_t slots, uint32_t mat, bool tex1)
{
    s2_patch(s, fp, 1, slots, 0x1C, mat + 0x30);
    s2_tex(s, 0, ld32(mat));
    if (tex1) s2_tex(s, 1, ld32(mat + 4));
    s2_tex(s, 2, ld32(mat + 8));
    const uint32_t x = ld8(mat + 0x11) == 2 ? 1u : 0x303u;
    misc_blend(s, 0x302, x, 0, x);
}

/* blocks 1 / 2 (b2: the second); false = the room check sent the guest to the epilogue */
bool dc_block12(S2& s, const Dc& d, uint32_t rec, bool b2)
{
    const uint32_t t = d.t, list = ld32(rec + 4), cnt = ld32(rec + 8);
    s2_vp(s, ld32(ld32(t - 0x7F20) + (b2 ? 0x2F0 : 0x2EC)));
    s2_formats(s, 0x74, 0x70, 0xFFFFFFFFu);
    s2_c(s, 20, 0x3F800000u, 0x3F800000u, 0x3F800000u, 0x3F800000u);
    const uint32_t fp = ld32(ld32(t - 0x7F18) + (b2 ? 0x590 : 0x55C));
    s2_fp(s, fp);
    const uint32_t slots = ld8(ld32(t - 0x7F14) + (b2 ? 0xD : 0));
    s.st.reg[0x183C] = 1;
    uint32_t prev_mat = 0, prev_key = 0xFFFFFFFFu, prev_b3 = 0xFFFFFFFFu;
    uint64_t prev_u64 = ~0ull;
    for (int64_t i = 0; i < (int64_t)cnt; i++) {
        if (b2 && (uint32_t)dc_room(t) <= 0x7FFF) return false;
        const uint32_t e = list + 4 * (uint32_t)i, it = d.base + (uint32_t)ld16(e) * 0x80, b = ld8(e + 2);
        double f10 = dc_lf(it + 0x3C), f30;
        const int32_t fi = (int16_t)ld16(it + 0x3A);
        if (fi >= 0) {
            uint32_t c[3];
            double w;
            dc_fade(d, it, fi, b, c, w, f30, f10);
            s2_c(s, 20, c[0], c[1], c[2], dc_sf(w));
            prev_key = 0x87654321u;
            prev_u64 = ~0ull;
        } else {
            const uint32_t key = dc_key(it, b);
            f30 = d.kffc;
            if (key != prev_key) {
                s2_c(s, 20, dc_lut(d, key >> 24), dc_lut(d, (key >> 16) & 0xFF), dc_lut(d, (key >> 8) & 0xFF), dc_lut(d, key & 0xFF));
                prev_key = key;
            }
        }
        if (b2) {
            const uint32_t b3 = ld8(e + 3);
            if (b3 != prev_b3) { s2_c(s, 16, 0, dc_lut(d, b3), 0, 0); prev_b3 = b3; }
        }
        s.st.reg[0x183C] = ((ld16(it + 0x12) ^ 0x20u) >> 5) & 1;
        const double f13 = dc_c31_f13(s, d, it, f10, 0.0);
        for (uint32_t r = 0; r < 3; r++) s2_c_ea(s, 32 + r, it + 0x50 + 16 * r);
        const double f2c = dc_lf(it + 0x2C), f28 = dc_lf(it + 0x28);
        s2_c(s, 28, dc_sf(ppu_fmuls(-dc_lf(it + 0x58), f2c)), dc_sf(ppu_fmuls(-dc_lf(it + 0x68), f2c)),
             dc_sf(ppu_fmuls(-dc_lf(it + 0x78), f2c)), 0);
        s2_c(s, 29, dc_sf(ppu_fmuls(f28, dc_lf(it + 0x50))), dc_sf(ppu_fmuls(f28, dc_lf(it + 0x60))),
             dc_sf(ppu_fmuls(f28, dc_lf(it + 0x70))), 0);
        s2_c(s, 10, dc_sf(d.f29), dc_sf(d.f28), dc_sf(d.f27), dc_sf(ppu_fsubs(d.f26, f13)));
        const uint32_t mat = d.mats + (uint32_t)ld16(it + 0xE) * 0x80;
        const bool mch = mat != prev_mat;
        if (mch) { dc_mat(s, fp, slots, mat, b2); prev_mat = mat; }
        const uint64_t u = (uint64_t)ld32(it + 0x20) << 32 | ld32(it + 0x24);
        const bool uch = u != prev_u64;
        if (uch) {
            const uint32_t in = d.out - 0x10;
            st32(in, ld32(it + 0x20)); st32(in + 4, 0); st32(in + 8, 0);
            st32(in + 12, dc_sf(ppu_fadds(dc_lf(it + 0x24), f30)));
            ppu_context c2 = *d.ctx;
            c2.gpr[1] = (d.r1 - 0x800) & ~0xFull;
            c2.gpr[2] = d.r2;
            c2.gpr[3] = d.r3; c2.gpr[4] = d.out; c2.gpr[5] = in;
            func_00643568(&c2);
            dc_scale(d.out, d.k1, d.k0);
            s2_patch(s, fp, 6, b2 ? 3 : 5, 0x30, d.out);
            if (b2) { s2_c_ea(s, 24, d.out + 0x30); s2_c_ea(s, 25, d.out + 0x40); }
            prev_u64 = u;
        }
        if (mch || uch) s2_fp_ring(s, fp);
        dc_draw(s, it);
    }
    return true;
}

/* blocks 3 / 4 (b4: the second; no room check) */
bool dc_block34(S2& s, const Dc& d, uint32_t rec, bool b4)
{
    const uint32_t t = d.t, list = ld32(rec + 4), cnt = ld32(rec + 8);
    s2_vp(s, ld32(ld32(t - 0x7F20) + (b4 ? 0x2F8 : 0x2F4)));
    s2_formats(s, 0x7C, 0x78, 0xFFFFFFFFu);
    s2_c(s, 20, 0x3F800000u, 0x3F800000u, 0x3F800000u, 0x3B800000u);
    const uint32_t fp = ld32(ld32(t - 0x7F18) + (b4 ? 0x590 : 0x55C));
    s2_fp(s, fp);
    const uint32_t slots = ld8(ld32(t - 0x7F14) + (b4 ? 0xD : 0));
    s.st.reg[0x183C] = 1;
    uint32_t prev_mat = 0, prev_key = 0xFFFFFFFFu, prev_b3 = 0xFFFFFFFFu;
    for (int64_t i = 0; i < (int64_t)cnt; i++) {
        const uint32_t e = list + 4 * (uint32_t)i, it = d.base + (uint32_t)ld16(e) * 0x80, b = ld8(e + 2);
        uint32_t key2 = ld32(it + 0x18);
        if (ld16(it + 0x12) & 8) key2 = ld8(key2 + 0x28) == 0 ? ld32(ld32(key2 + 4) + 0x44) : 0;
        const uint32_t p = ld32(d.ptab + 4 * (key2 & 0xFFFF));
        if (!p) continue;
        double f10 = dc_lf(it + 0x3C), f30;
        const int32_t fi = (int16_t)ld16(it + 0x3A);
        if (fi >= 0) {
            uint32_t c[3];
            double w;
            dc_fade(d, it, fi, b, c, w, f30, f10);
            s2_c(s, 20, c[0], c[1], c[2], dc_sf(ppu_fmuls(w, d.k8c)));
            prev_key = 0x87654321u;
        } else {
            const uint32_t key = dc_key(it, b);
            f30 = d.kffc;
            if (key != prev_key) {
                s2_c(s, 20, dc_lut(d, key >> 24), dc_lut(d, (key >> 16) & 0xFF), dc_lut(d, (key >> 8) & 0xFF),
                     dc_sf(ppu_fmuls(dc_lf(d.lut + 4 * (key & 0xFF)), d.k8c)));
                prev_key = key;
            }
        }
        if (b4) {
            const uint32_t b3 = ld8(e + 3);
            if (b3 != prev_b3) { s2_c(s, 16, 0, dc_lut(d, b3), 0, 0); prev_b3 = b3; }
        }
        s.st.reg[0x183C] = ((ld16(it + 0x12) ^ 0x20u) >> 5) & 1;
        const double f0 = dc_c31_f13(s, d, it, f10, d.kffc);
        s2_c(s, 10, dc_sf(d.f29), dc_sf(d.f28), dc_sf(d.f27), dc_sf(ppu_fsubs(d.f26, f0)));
        const uint32_t mat = d.mats + (uint32_t)ld16(it + 0xE) * 0x80;
        if (mat != prev_mat) { dc_mat(s, fp, slots, mat, b4); prev_mat = mat; }
        if (f30 == d.kffc) {
            s2_patch(s, fp, 6, b4 ? 3 : 5, 0x30, p + 0x20);
            if (b4) { s2_c_ea(s, 24, p + 0x50); s2_c_ea(s, 25, p + 0x60); }
        } else {
            for (uint32_t j = 0; j < 0x50; j += 4) st32(d.out + j, ld32(p + 0x20 + j));
            dc_scale(d.out, d.k1, d.k0);
            s2_patch(s, fp, 6, b4 ? 3 : 5, 0x30, d.out);
            if (b4) { s2_c_ea(s, 24, d.out + 0x30); s2_c_ea(s, 25, d.out + 0x40); }
        }
        dc_adda70(s, it, p);
        s2_fp_ring(s, fp);
        dc_draw(s, it);
    }
    return true;
}

void decal_run(ppu_context* ctx, uint32_t bucket, uint32_t opd, uint32_t seq, uint32_t frame, uint32_t seq_rec)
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
    const uint32_t t = ld32(r2 - 0x6F04);
    const uint32_t gp = ld32(t - 0x7FEC);
    s.gctx = ea_ok(gp) ? ld32(gp) : 0;
    const bool ok = ea_ok(s.gctx) && ea_ok(recs);
    if (ok) {
        s.va_cfg = ld32(t - 0x7F1C);
        for (uint32_t u = 0; u < 15; u++) s.tex[u] = ld32(s.gctx + 0x1C + 4 * u);
        s.vp_cur = ld32(s.gctx + 0x60); s.fp_cur = ld32(s.gctx + 0x5C); s.va_mask = ld16(s.gctx + 0x18);
        s.st.reg[0x0324] = 0x01010101u; s.st.reg[0x0370] = 0xFFF0u; s.st.reg[0x0A70] = 0; s.st.reg[0x0310] = 1;
        misc_blend(s, 0x302, 0x303, 0, 0x303);
        s.st.reg[0x1A1C] = 0; s.st.reg[0x1A3C] = 0; s.st.reg[0x1A5C] = 0;
        Dc d;
        d.ctx = ctx; d.t = t; d.r2 = r2;
        d.r1 = (uint32_t)ctx->gpr[1];
        d.out = ((d.r1 - 0x1000) & ~0xFu) + 0x10;
        const uint32_t q = ld32(ld32(ld32(t - 0x7F30)) + 0x10);
        d.f19 = ppu_fmuls(dc_lf(q), dc_lf(t - 0x7F2C));
        d.f26 = dc_lf(q + 0x1B8); d.f20 = dc_lf(q + 0x208); d.f21 = dc_lf(q + 0x204); d.f22 = dc_lf(q + 0x200);
        d.f23 = dc_lf(q + 0x128); d.f24 = dc_lf(q + 0x124); d.f25 = dc_lf(q + 0x120);
        d.f29 = dc_lf(q + 0x188); d.f28 = dc_lf(q + 0x198); d.f27 = dc_lf(q + 0x1A8);
        /* 0064D8F0(1, 1) */
        const uint32_t t2 = ld32(r2 - 0x6EB4);
        s2_tex(s, 6, ld8(ld32(ld32(t2 - 0x7F38)) + 0xC80) == 0 ? ld32(t2 - 0x7F24) : ld32(t2 - 0x7F30));
        s2_tex(s, 5, ld32(ld32(t2 - 0x7F28) + 0x9BC));
        /* 00ADD9D8 */
        s.st.reg[0x1680] = 0; s.st.reg[0x1684] = 8; s.st.reg[0x1688] = 0xC; s.st.reg[0x168C] = 0x10;
        d.fade = ld32(ld32(t - 0x8000) + 0x20); d.ptab = ld32(ld32(t - 0x7F24) + 0x80); d.base = ld32(ld32(t - 0x8000));
        d.k = dc_lf(t - 0x7FB8); d.k8c = dc_lf(t - 0x7F8C); d.kffc = dc_lf(t - 0x7FFC); d.k50 = dc_lf(t - 0x7F50);
        d.kef8 = dc_lf(t - 0x7EF8); d.k1 = dc_lf(t - 0x7F08); d.k0 = dc_lf(t - 0x7F00);
        d.lut = ld32(t - 0x7F10); d.mats = ld32(ld32(t - 0x7F78)); d.r3 = ld32(t - 0x7F0C);
        uint32_t rem = n, rec = recs;
        for (uint32_t blk = 1; blk <= 4; blk++) {
            bool go = true;
            while (go && rem != 0 && ld16(rec + 2) <= 2 * blk - 1) {
                go = blk <= 2 ? dc_block12(s, d, rec, blk == 2) : dc_block34(s, d, rec, blk == 4);
                rem--;
                rec += 0x10;
            }
            if (!go) break;
        }
    }
    misc_out(s, ok, bucket, emitter, seq, seq_rec, nd);
}

} // namespace
