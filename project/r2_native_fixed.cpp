/*
 * R2_NATIVE=shadow token model of BUCKET 9, the instanced fixed-geometry pre-pass (NATIVE_RE §13, NCS_MAP_MISC.md §2).
 * Included by r2_native.cpp after r2_native_sky.cpp (misc_draw / misc_out / misc_c32).
 *
 * 00658E08 (r30 = T = [r2 - 0x6EA0], gctx = [[T-0x7FF4]], X = [T-0x8000]):
 *   0304 = 1, 0308 = 0x203, 030C = 0x80; formats ([T-0x7F78] +0xB4 / +0xB0, mask 3); c52..83 = 32 rows at X+0xA0
 *   (00ADD730); c25..27 = 12 words at [rec0+0xC]; c45 = (2^-15, 2^-10, 2^-5, 2^-10); FP [[T-0x7F74]+0x954] (00A931B4)
 *   per record (stride 0x10) while i != n, after the FIFO room check (break when room <= 0x7FFF):
 *     r = u16 rec+2; (r & 0xF00) != previous: VP [[T-0x7F70] + 0x1D8 + 4*((r>>8)&1)] (00A927D8 unless current)
 *     p = [X] + (r & 0xFF)*0x80: 1680 = p[0], 1684 = p[0]+8, 181C = p[1] & 0x1FFFFFFF, 1820 = p[1]>>31 | 0x10
 *     mat = [[T-0x7F6C]] + u16(p+0xE)*0x80: 183C = ((mat.b13 ^ 2) >> 1) & 1, tex 0 = mat[0] (00A92CDC unless cached)
 *     00658A40(inst [rec+4], n_i [rec+8], cnt p[2], f1 = lfs p+0x10, k0 = sum of the earlier records' n_i)
 *   end (after the last draw, untokened): 183C = 1, 0304 = 0, formats bits >= 3 -> 2
 * 00658A40, per 8-byte instance {mtx, w} (k = k0 + j): c46..49 = 16 words at mtx (00AD74F4), c50 = (f1, 0, 0, w),
 *   report idx = (k < [X+0x8C]) ? k + [X+0x90] : 0 (unsigned: srad mask of lim-k-1 in 64 bits), idx != 0: 17C8 = 1 before / 1800 = (idx<<4)+0x1000 |
 *   0x01000000 after the draw; DRAW_INDEX_ARRAY TRIANGLES 0..cnt (256-index words, remainder); instances 2.. re-check
 *   the room and copy the first instance's draw packet. RE: q16\dec28.c:390, q16\misc\dec_b9.c, lifted 297528 / 297820.
 * Not modelled: a room check that fails after the first record (the guest's own FIFO use; the model runs before it).
 */
namespace {

/* lfs / stfs through the host's float -> double -> float (the lifted code's ctx->fpr): a signalling NaN comes back
   quiet, everything else bit-exact */
uint32_t misc_fq(uint32_t u)
{
    return ((u & 0x7F800000u) == 0x7F800000u && (u & 0x3FFFFFu) && !(u & 0x400000u)) ? u | 0x400000u : u;
}

/* [[T-0x7FE8]+4] & ~0xF  -  ([[[T-0x7FE4] + 4*[[T-0x7FE0]+0x70]] + 8] + 0xF) & ~0xF, clamped at 0 (as int32) */
int32_t fixed_room(uint32_t t)
{
    const uint32_t end = ld32(ld32(t - 0x7FE8) + 4) & ~0xFu;
    const uint32_t ctx = ld32(ld32(t - 0x7FE4) + 4 * ld32(ld32(t - 0x7FE0) + 0x70));
    const int32_t r = (int32_t)(end - ((ld32(ctx + 8) + 0xF) & ~0xFu));
    return r < 0 ? 0 : r;
}

void fixed_run(ppu_context* ctx, uint32_t bucket, uint32_t opd, uint32_t seq, uint32_t frame, uint32_t seq_rec)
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
    const uint32_t t = ld32(r2 - 0x6EA0);
    const uint32_t gp = ld32(t - 0x7FF4);
    s.gctx = ea_ok(gp) ? ld32(gp) : 0;
    const uint32_t x = ld32(t - 0x8000);
    bool ok = ea_ok(s.gctx) && ea_ok(x) && ea_ok(recs);
    if (ok) {
        s.va_cfg = ld32(t - 0x7F78);
        for (uint32_t u = 0; u < 15; u++) s.tex[u] = ld32(s.gctx + 0x1C + 4 * u);
        s.vp_cur = ld32(s.gctx + 0x60); s.fp_cur = ld32(s.gctx + 0x5C); s.va_mask = ld16(s.gctx + 0x18);
        s.st.reg[0x0304] = 1; s.st.reg[0x0308] = 0x203; s.st.reg[0x030C] = 0x80;
        s2_formats(s, 0xB4, 0xB0, 3);
        for (uint32_t j = 0; j < 32; j++) s2_c_ea(s, 52 + j, x + 0xA0 + 16 * j);
        const uint32_t m0 = ld32(recs + 0xC);
        for (uint32_t j = 0; j < 3; j++) s2_c_ea(s, 25 + j, m0 + 16 * j);
        s2_c(s, 45, 0x38000000u, 0x3A800000u, 0x3D000000u, 0x3A800000u);
        s2_fp(s, ld32(ld32(t - 0x7F74) + 0x954));
        const bool room = fixed_room(t) > 0x7FFF;
        const uint32_t lim = ld32(x + 0x8C), base = ld32(x + 0x90);
        uint32_t prev = 0xFFFFFFFFu, k0 = 0;
        std::vector<uint32_t> w;
        for (uint32_t i = 0; room && i != n; i++) {
            const uint32_t rec = recs + 0x10 * i, r = ld16(rec + 2), list = ld32(rec + 4), ni = ld32(rec + 8);
            if (ni == 0) { ok = false; break; }   /* 00658A40 would walk past the list until the room check fails */
            if ((r & 0xF00) != prev) s2_vp(s, ld32(ld32(t - 0x7F70) + 0x1D8 + 4 * ((r >> 8) & 1)));
            prev = r & 0xF00;
            const uint32_t p = ld32(x) + (r & 0xFF) * 0x80, mat = ld32(ld32(t - 0x7F6C)) + ld16(p + 0xE) * 0x80;
            s.st.reg[0x1680] = ld32(p); s.st.reg[0x1684] = ld32(p) + 8;
            s.st.reg[0x181C] = ld32(p + 4) & 0x1FFFFFFFu; s.st.reg[0x1820] = (ld32(p + 4) >> 31) | 0x10u;
            s.st.reg[0x183C] = ((ld8(mat + 0x13) ^ 2u) >> 1) & 1;
            s2_tex(s, 0, ld32(mat));
            const uint32_t cnt = ld32(p + 8), full = cnt >> 8, rem = cnt & 0xFF, f1 = misc_fq(ld32(p + 0x10));
            w.clear();
            for (uint32_t q = 0; q < full; q++) w.push_back(0xFF000000u + 0x100u * q);
            if (rem) w.push_back((rem - 1) << 24 | ((full * 0x100u) & 0xFFFFFFu));
            for (uint32_t j = 0; j < ni; j++) {
                const uint32_t inst = list + 8 * j, k = k0 + j;
                for (uint32_t q = 0; q < 4; q++) s2_c_ea(s, 46 + q, ld32(inst) + 16 * q);
                s2_c(s, 50, f1, 0, 0, misc_fq(ld32(inst + 4)));
                const uint32_t idx = k < lim ? k + base : 0;
                misc_draw(s, 5, false, w.data(), (uint32_t)w.size(), idx ? (((idx << 4) + 0x1000u) | 0x01000000u) : 0);
            }
            k0 += ni;
        }
    }
    misc_out(s, ok, bucket, emitter, seq, seq_rec, nd);
}

} // namespace
