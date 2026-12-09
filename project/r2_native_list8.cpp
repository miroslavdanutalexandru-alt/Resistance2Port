/*
 * R2_NATIVE=shadow token model of BUCKET 8, the list-8 depth pre-pass 00628A68 (NATIVE_RE §19, NCS_MAP_MISC.md §5).
 * Included by r2_native.cpp after r2_native_decal.cpp (misc_draw / misc_out, dc_lf / dc_i2f).
 *
 * 00628A68(recs, n), T = [r2 - 0x6EF8], gctx = [[T-0x7F40]]; nothing at all unless byte [[T-0x7F28]] + 0xC80 != 0:
 *   0304 = 1, 0308 = 0x203, 030C = 0x80, 183C = 0; formats 006B6E04(tab [[T-0x7F34]+4], n [[T-0x7F34]], mask -1);
 *   VP [[T-0x7F30]+0x1E8] (00A927D8 unless current); FP [[T-0x7F68]+0x940] (00A931B4)
 *   per record (stride 0x10) while i != n and the FIFO room ([[T-0x7FD4]+4] & ~0xF - (put + 0xF) & ~0xF, clamped at 0)
 *   is > 0x7FFF: obj = [rec+4], d = [rec+8];
 *     obj != the previous obj (0 at the start): mat = [[T-0x7F4C]] + u16(obj+0x32)*0x80, 00627C88(obj, mat), tex 1 = [mat+4]
 *     c88..92 = 5 rows at d+0x60 (00ADD730); 1714 x3 = 0; QUADS DRAW_ARRAYS from d[0], d[1] - d[0] vertices
 *     (full words (d[0] | 0xFF000000) + 0x100*k, unmasked; the remainder ((len & 0xFF) - 1) << 24 | first & 0xFFFFFF)
 *   end (after the last draw, untokened): 0304 = 0, 183C = 1, formats bits >= 3 -> 2
 * 00627C88(obj, mat): tex 0 = mat[0]; 1680 = [obj+0x58], 1684 = +6, 1688 = +10, 168C = [obj+0x5C]; 1FF8 = byte mat+0x1C;
 *   c80..82 = obj[0..11]; b = byte mat+0x1D: b - 0x7F < 2 (u8): c32..79 = 48 rows at [T-0x7FE0]+0x70; else
 *   [obj+0xB4] == [[T-0x7FCC]+0x6C] (frame): rows at [obj+0xB0]; else 0x300 bytes from the FIFO end ([T-0x7FC8], the
 *   same word as [T-0x7FD4]+4: end = (end - 0x300) & ~0xF when its own room check is > 0x2FF; a 0 result and a failed
 *   check take a fixed region) filled by 00626BA0(f1 = frsp(b) * [T-0x7F3C]), cached at obj+0xB0 / +0xB4.
 * 006B6E04(gctx, tab, n, mask): 6-byte entries {i, b1..b5}, bit = 1 << i (slw: 0 for i & 0x20); mask & bit:
 *   1740 + 4*i (i unmasked) = b1 | b2 << 4 | b3 << 8 | b4 << 16, freq |= b5 << i; then ((old | 7) & ~now) -> 2, 1FC0 = freq & 0xFFFF.
 * The model calls the lifted 00626BA0 into free stack below r1 (it reads only T's constants and [T-0x7FE0]+0x50) and
 * writes nothing else: obj+0xB0 / +0xB4 and the end word stay the guest's, the model tracks the end it would leave.
 * RE: q16\dec28.c:23 (00628A68), q16\misc\dec_list8.c (00627C88, 006B6E04, 00626BA0), lifted ppu_recomp_003.cpp.
 * Not modelled (as bucket 9): the guest's own FIFO use moving put during the run (the model runs before it).
 */
namespace {

struct L8 {
    uint32_t t = 0, r2 = 0, r1 = 0, end_ea = 0, end = 0;
    ppu_context* ctx = nullptr;
    std::unordered_map<uint32_t, bool> done;   /* objs whose rows this run already computed (the guest's cache hit) */
};

uint32_t l8_end(const L8& l, uint32_t ea) { return ea == l.end_ea ? l.end : ld32(ea); }

int32_t l8_room(const L8& l)
{
    const uint32_t t = l.t;
    const uint32_t end = l8_end(l, ld32(t - 0x7FD4) + 4) & ~0xFu;
    const uint32_t c = ld32(ld32(t - 0x7FD0) + 4 * ld32(ld32(t - 0x7FCC) + 0x70));
    const int32_t r = (int32_t)(end - ((ld32(c + 8) + 0xF) & ~0xFu));
    return r < 0 ? 0 : r;
}

/* 006B6E04 */
bool l8_formats(S2& s, uint32_t tab, uint32_t n, uint32_t mask)
{
    if (n > 0x1000) return false;
    uint32_t now = 0, freq = 0;
    for (uint32_t j = 0; j < n; j++) {
        const uint32_t e = tab + 6 * j, i = ld8(e);
        const uint32_t bit = (i & 0x20) ? 0 : 1u << (i & 0x1F);
        if (!(mask & bit)) continue;
        now |= bit;
        freq |= (i & 0x20) ? 0 : (uint32_t)ld8(e + 5) << (i & 0x1F);
        s.st.reg[0x1740 + 4 * i] = ld8(e + 1) | (uint32_t)ld8(e + 2) << 4 | (uint32_t)ld8(e + 3) << 8 | (uint32_t)ld8(e + 4) << 16;
    }
    uint32_t off = ((uint32_t)s.va_mask | 7) & ~now;
    s.va_mask = (uint16_t)now;
    for (uint32_t i = 0; off; i++, off >>= 1)
        if (off & 1) s.st.reg[0x1740 + 4 * i] = 2;
    s.st.reg[0x1FC0] = freq & 0xFFFF;
    return true;
}

/* 00627C88 */
void l8_obj(S2& s, L8& l, uint32_t obj, uint32_t mat)
{
    const uint32_t t = l.t;
    s2_tex(s, 0, ld32(mat));
    const uint32_t v = ld32(obj + 0x58);
    s.st.reg[0x1680] = v; s.st.reg[0x1684] = v + 6; s.st.reg[0x1688] = v + 10; s.st.reg[0x168C] = ld32(obj + 0x5C);
    s.st.reg[0x1FF8] = ld8(mat + 0x1C);
    for (uint32_t j = 0; j < 3; j++) s2_c_ea(s, 80 + j, obj + 16 * j);
    const uint32_t b = ld8(mat + 0x1D);
    uint32_t src;
    if (((b - 0x7F) & 0xFF) < 2) src = ld32(t - 0x7FE0) + 0x70;
    else if (ld32(obj + 0xB4) == ld32(ld32(t - 0x7FCC) + 0x6C) && !l.done.count(obj)) src = ld32(obj + 0xB0);
    else {
        if (!l.done.count(obj)) {
            l.done[obj] = true;
            if (l8_room(l) > 0x2FF) l.end = (l8_end(l, l.end_ea) - 0x300) & ~0xFu;
        }
        /* the rows are recomputed for a repeated obj: 00626BA0 depends on b and T only */
        ppu_context c2 = *l.ctx;
        src = (l.r1 - 0x500) & ~0xFu;
        c2.gpr[1] = (l.r1 - 0x800) & ~0xFu;
        c2.gpr[2] = l.r2;
        c2.gpr[3] = src;
        c2.fpr[1] = ppu_fmuls(dc_i2f(b), dc_lf(t - 0x7F3C));
        func_00626BA0(&c2);
    }
    for (uint32_t j = 0; j < 48; j++) s2_c_ea(s, 32 + j, src + 16 * j);
}

void list8_run(ppu_context* ctx, uint32_t bucket, uint32_t opd, uint32_t seq, uint32_t frame, uint32_t seq_rec)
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
    L8 l;
    l.ctx = ctx; l.r2 = r2; l.r1 = (uint32_t)ctx->gpr[1];
    l.t = ld32(r2 - 0x6EF8);
    const uint32_t t = l.t, gp = ld32(t - 0x7F40), gate = ld32(t - 0x7F28);
    s.gctx = ea_ok(gp) ? ld32(gp) : 0;
    bool ok = ea_ok(s.gctx) && ea_ok(recs) && ea_ok(gate);
    if (ok && ld8(ld32(gate) + 0xC80)) {
        l.end_ea = ld32(t - 0x7FC8);
        l.end = ld32(l.end_ea);
        for (uint32_t u = 0; u < 15; u++) s.tex[u] = ld32(s.gctx + 0x1C + 4 * u);
        s.vp_cur = ld32(s.gctx + 0x60); s.fp_cur = ld32(s.gctx + 0x5C); s.va_mask = ld16(s.gctx + 0x18);
        s.st.reg[0x0304] = 1; s.st.reg[0x0308] = 0x203; s.st.reg[0x030C] = 0x80; s.st.reg[0x183C] = 0;
        const uint32_t va = ld32(t - 0x7F34);
        ok = l8_formats(s, ld32(va + 4), ld32(va), 0xFFFFFFFFu);
        s2_vp(s, ld32(ld32(t - 0x7F30) + 0x1E8));
        s2_fp(s, ld32(ld32(t - 0x7F68) + 0x940));
        uint32_t prev = 0;
        std::vector<uint32_t> w;
        for (uint32_t i = 0; ok && i != n && l8_room(l) > 0x7FFF; i++) {
            const uint32_t rec = recs + 0x10 * i, obj = ld32(rec + 4), d = ld32(rec + 8);
            if (obj != prev) {
                const uint32_t mat = ld32(ld32(t - 0x7F4C)) + ld16(obj + 0x32) * 0x80;
                l8_obj(s, l, obj, mat);
                s2_tex(s, 1, ld32(mat + 4));
            }
            prev = obj;
            for (uint32_t j = 0; j < 5; j++) s2_c_ea(s, 88 + j, d + 0x60 + 16 * j);
            s.st.reg[0x1714] = 0;
            const uint32_t u = ld32(d) | 0xFF000000u, len = ld32(d + 4) - ld32(d), full = len >> 8;
            if (((len + 0xFF) >> 8) > 0x7FF) { ok = false; break; }   /* the guest's 1814 header count overflows */
            w.clear();
            for (uint32_t k = 0; k < full; k++) w.push_back(u + 0x100 * k);
            if (len & 0xFF) w.push_back(((len & 0xFF) - 1) << 24 | ((u + full * 0x100) & 0xFFFFFFu));
            misc_draw(s, 8, true, w.data(), (uint32_t)w.size());
        }
    }
    misc_out(s, ok, bucket, emitter, seq, seq_rec, nd);
}

} // namespace
