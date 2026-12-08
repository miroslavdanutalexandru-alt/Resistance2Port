/* R2 native renderer, moby / guppy families (NATIVE_RE §9.15+): textually included by r2_native.cpp inside its
 * anonymous namespace (uses its S2 / NcsState / s2_* helpers); not a separate translation unit (not in CMakeLists). */

/* ---- moby bucket 0x30 (NATIVE_RE §9.15): callback 0069C6C4 (q16\dec21.c), every draw through the leaf 0069B894
 * (dec22.c, lifted ppu_recomp_003.cpp 0069B894), NCS_MAP_MOBY.md (its records are 16 bytes, not 8). The moby TOC
 * T = [r2 - 0x6E18]; gctx = [[T-0x7FFC]]. FIFO-room early-outs (callback break, leaf skipping the CALL) are not
 * modelled, as for the ties. */
struct M30Seg {                      /* the words a segment cache slot holds: c18, bones (nullopt: unknown), 1738/181C/1820 */
    std::vector<std::pair<uint32_t, std::array<uint32_t, 4>>> c;
    std::vector<uint32_t> unk;
    uint32_t r1738 = 0, r181c = 0, r1820 = 0;
};
struct M30 {
    uint32_t T = 0, K = 0;
    uint32_t qn = 0, gqn = 0;         /* simulated igMobyConst queue counts ([T-0x7FF8]+0x104, guppies [T-0x7F3C]+0x58) */
    std::map<uint32_t, M30Seg> built; /* segment cache slots (inst+0x1C)[mesh+0xE] this run fills, with their words */
};

inline uint32_t fbits(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
inline float bitsf(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }
inline uint32_t m30_hdr(uint32_t method, uint32_t n) { return n << 18 | method; }

/* the first-person viewport swap around a draw: V = [[[T-0x7F50]] + 0x14] (swap) / + 0x10 (restore). c8..11 = the 4x4
   at V+0x180 transposed (00AD74F4); 0A00/0A04 scissor-style packs; 0394/0398 = 0, 1; 0A20..0A3C = (x + w*K,
   y + h*K, 0, 0, w*K, -h*K, z, 0), K = f32 [T-0x7F34], z = [V+0x38] (swap) or 1.0 (restore); single-precision maths
   as the PPU's frsp / fmuls / fadds */
void m30_viewport(S2& s, const M30& m, bool restore)
{
    const uint32_t V = ld32(ld32(ld32(m.T - 0x7F50)) + (restore ? 0x10u : 0x14u));
    const uint32_t M = V + 0x180;
    for (uint32_t r = 0; r < 4; r++) s2_c(s, 8 + r, ld32(M + 4 * r), ld32(M + 0x10 + 4 * r), ld32(M + 0x20 + 4 * r), ld32(M + 0x30 + 4 * r));
    const uint32_t x = ld32(V + 0x20), y = ld32(V + 0x24), w = ld32(V + 0x30), h = ld32(V + 0x34);
    const float k = bitsf(m.K), wk = (float)w * k, hk = (float)h * k;
    auto& g = s.st.reg;
    g[0x0A00] = w << 16 | x; g[0x0A04] = h << 16 | y;
    g[0x0394] = 0; g[0x0398] = 0x3F800000u;
    g[0x0A20] = fbits((float)x + wk); g[0x0A24] = fbits((float)y + hk); g[0x0A28] = 0; g[0x0A2C] = 0;
    g[0x0A30] = fbits(wk); g[0x0A34] = fbits(-hk); g[0x0A38] = restore ? 0x3F800000u : ld32(V + 0x38); g[0x0A3C] = 0;
}

/* 0069B894(mesh, inst, lod, vpswap, skin): the instance's segment (built now or the cached one CALLed: the same
   words) = c18 = inst[0..0xF]; bones c32+3i..34+3i = the 3x4 at [inst+0x10] + 0x30 * list[i] (rigid: [mesh+0x20] == 0,
   one at +0; skinned: n = [mesh+0xC], list = u16 at [mesh+0x20]); 1738 = [inst+0x14] + [mesh+4]; 181C / 1820 from
   [inst+0x18]. Skinned bones go to the SPU (igMobyConst) while its queue has room: the same copy for mobys; guppies
   (skin != -1) take their list from 006CE504 there (not modelled: those constants become unknown, R2NV_D_CINC).
   Then 1714 x3 = 0, the indexed draw [mesh] + [mesh+0x10+4*lod], [mesh+0x12+4*lod] indices.
   Timing (NATIVE_RE Q39): this callback only predicts words and constants from the source data the SPU copies; vertex
   bytes, index bytes and the SPU-filled bone blocks are read by the RSX side when the RSX executes the draw (RPCS3's
   own vertex streams of that draw, VKR2Native r2nv_emit_draw), i.e. after any SPU fill / fence, as on hardware. */
/* a segment cache slot's words, applied as the CALL executes them: constants in segment order (the load pointer ends
   after the last block, known or not), then 1738 / 181C / 1820 */
void m30_apply(S2& s, const M30Seg& g)
{
    size_t ki = 0, ui = 0;
    while (ki < g.c.size() || ui < g.unk.size()) {   /* both lists ascend in id = segment order */
        if (ui == g.unk.size() || (ki < g.c.size() && g.c[ki].first < g.unk[ui])) {
            const auto& e = g.c[ki++];
            s2_c(s, e.first, e.second[0], e.second[1], e.second[2], e.second[3]);
        } else { s.st.unkc(g.unk[ui]); s.cload = g.unk[ui++] + 1; s.cload_ok = true; }
    }
    s.st.reg[0x1738] = g.r1738; s.st.reg[0x181C] = g.r181c; s.st.reg[0x1820] = g.r1820;
}

/* a slot built in an earlier bucket: its segment at EA = (value & 0x7FFFFFFF) + [[T-0x7F38]+4] (dec22.c:248-257).
   c18 and the 1738 / 181C / 1820 tail are PPU-written, and so are CPU-path bone blocks (0x341EFC right after c18);
   an SPU-path bone area (zero pad, then igMobyConst's blocks) may still be in flight at callback time, so *spu = true
   and the bones are taken from the source. false: no segment there (the caller rebuilds from the source) */
bool m30_parse(const M30& m, uint32_t val, M30Seg& g, bool* spu)
{
    const uint32_t ea = (val & 0x7FFFFFFFu) + ld32(ld32(m.T - 0x7F38) + 4);
    if (!ea_ok(ea) || !ea_ok(ea + 0x8000) || ld32(ea) != m30_hdr(0x1EFC, 5) || ld32(ea + 4) != 18) return false;
    g.c.push_back({18, {ld32(ea + 8), ld32(ea + 12), ld32(ea + 16), ld32(ea + 20)}});
    uint32_t p = ea + 0x18;
    *spu = ld32(p) != m30_hdr(0x1EFC, 13);
    for (; !*spu && ld32(p) == m30_hdr(0x1EFC, 13); p += 0x38)
        for (uint32_t r = 0; r < 3; r++)
            g.c.push_back({ld32(p + 4) + r, {ld32(p + 8 + 16 * r), ld32(p + 12 + 16 * r), ld32(p + 16 + 16 * r), ld32(p + 20 + 16 * r)}});
    for (const uint32_t end = ea + 0x8000; p < end; p += 4)
        if (ld32(p) == m30_hdr(0x1738, 1) && ld32(p + 8) == m30_hdr(0x181C, 2) && ld32(p + 0x14) == 0x00020000u) {
            g.r1738 = ld32(p + 4); g.r181c = ld32(p + 12); g.r1820 = ld32(p + 16);
            return true;
        }
    return false;
}

/* 0069B894(mesh, inst, lod, vpswap, skin) (dec22.c): the instance's segment for slot [mesh+0xE] = c18 = inst[0..0xF];
   bones c32+3i..34+3i = the 3x4 at [inst+0x10] + 0x30 * list[i] (rigid: [mesh+0x20] == 0, one at +0; skinned:
   n = [mesh+0xC], list = u16 at [mesh+0x20]); 1738 = [inst+0x14] + [mesh+4]; 181C / 1820 from [inst+0x18], then CALLed.
   A cached slot ([inst+0x1C] table, entry != 0) is CALLed as built, whatever the mesh now: built in this run = the
   words recorded then; built earlier = parsed from memory (m30_parse). Skinned bones go to the SPU (igMobyConst)
   while its queue has room: the same copy for mobys; guppies (skin != -1) take their list from 006CE504 there (not
   modelled: those constants become unknown, R2NV_D_CINC). Then 1714 x3 = 0, the indexed draw [mesh] +
   [mesh+0x10+4*lod], [mesh+0x12+4*lod] indices.
   Timing (NATIVE_RE Q39): this callback only predicts words and constants from the source data the SPU copies; vertex
   bytes, index bytes and the SPU-filled bone blocks are read by the RSX side when the RSX executes the draw (RPCS3's
   own vertex streams of that draw, VKR2Native r2nv_emit_draw), i.e. after any SPU fill / fence, as on hardware. */
void m30_leaf(S2& s, M30& m, uint32_t mesh, uint32_t inst, uint32_t lod, bool vpswap, uint32_t skin)
{
    if (vpswap) m30_viewport(s, m, false);
    const uint32_t cache = ld32(inst + 0x1C), ce = cache ? cache + 4 * (uint32_t)ld8(mesh + 0xE) : 0;
    const auto hit = ce ? m.built.find(ce) : m.built.end();
    M30Seg g;
    bool spu = false;
    const uint32_t list = ld32(mesh + 0x20), src = ld32(inst + 0x10);
    const bool guppy = list && skin != 0xFFFFFFFFu;
    if (hit != m.built.end()) g = hit->second;
    else if (ce && ld32(ce) != 0 && m30_parse(m, ld32(ce), g, &spu)) {
        if (spu && list) {   /* the SPU bone area: from the source, the current mesh's list (unknown for guppies) */
            for (uint32_t i = 0, n = ld8(mesh + 0xC); i < n; i++)
                for (uint32_t r = 0; r < 3; r++) {
                    if (guppy) g.unk.push_back(32 + 3 * i + r);
                    else {
                        const uint32_t b = src + 0x30 * (uint32_t)ld16(list + 2 * i) + 16 * r;
                        g.c.push_back({32 + 3 * i + r, {ld32(b), ld32(b + 4), ld32(b + 8), ld32(b + 12)}});
                    }
                }
        }
    } else {
        g.c.push_back({18, {ld32(inst), ld32(inst + 4), ld32(inst + 8), ld32(inst + 12)}});
        bool unk = false;
        if (list) {
            uint32_t& q = guppy ? m.gqn : m.qn;
            if (q < 0x1000) { q++; unk = guppy; }
        }
        const uint32_t n = list ? ld8(mesh + 0xC) : 1;
        for (uint32_t i = 0; i < n; i++) {
            const uint32_t b = src + (list ? 0x30 * (uint32_t)ld16(list + 2 * i) : 0);
            for (uint32_t r = 0; r < 3; r++) {
                if (unk) g.unk.push_back(32 + 3 * i + r);
                else g.c.push_back({32 + 3 * i + r, {ld32(b + 16 * r), ld32(b + 16 * r + 4), ld32(b + 16 * r + 8), ld32(b + 16 * r + 12)}});
            }
        }
        g.r1738 = (ld32(inst + 0x14) + ld32(mesh + 4)) & 0x7FFFFFFFu;
        g.r181c = ld32(inst + 0x18) & 0x1FFFFFFFu;
        g.r1820 = ld32(inst + 0x18) >> 31 | 0x10u;
        if (ce) m.built[ce] = g;
    }
    m30_apply(s, g);
    s.st.reg[0x1714] = 0;
    s2_emit(s, ld32(mesh) + ld16(mesh + 0x10 + 4 * lod), ld16(mesh + 0x12 + 4 * lod), false);
    if (vpswap) m30_viewport(s, m, true);
}

/* the per-record trackers every moby callback shares (initial -1) */
struct MobTrk { uint32_t mi = 0xFFFFFFFFu, b183c = 0xFFFFFFFFu, md = 0xFFFFFFFFu, loc = 0xFFFFFFFFu; };

/* material change (u16 mesh+8 -> mat = idx*0x80 + [[T-0x7F20]]): tex 0 = [mat] when tex0, 183C = ((mat[0x13]^2)>>1)&1
   when that value changes; mi is tracked even when unchanged-material work is skipped */
void mob_mat(S2& s, MobTrk& k, uint32_t mats, uint32_t mesh, bool tex0)
{
    const uint32_t mi = ld16(mesh + 8);
    if (mi != k.mi) {
        const uint32_t mat = mi * 0x80 + mats;
        if (tex0) s2_tex(s, 0, ld32(mat));
        const uint32_t v = ((ld8(mat + 0x13) ^ 2u) >> 1) & 1;
        if (v != k.b183c) { s.st.reg[0x183C] = v; k.b183c = v; }
    }
    k.mi = mi;
}

/* 00ADEEC0: VERTEX_DATA_ARRAY_OFFSET 0-5 on a change of [inst+0x14] bit 31 */
void mob_loc(S2& s, MobTrk& k, uint32_t inst)
{
    const uint32_t l = ld32(inst + 0x14) >> 31;
    if (l == k.loc) return;
    static const uint32_t o[6] = {0, 8, 0xC, 0x10, 0x14, 0x18};
    for (uint32_t j = 0; j < 6; j++) s.st.reg[0x1680 + 4 * j] = l << 31 | o[j];
    k.loc = l;
}

/* md = mesh[0xD] change (0x30 / 0x48): formats (0x64, 0x60, m0) or (0x6C, 0x68, m1), then VP [[T-0x7F18] + (md + vbase)*4] */
void mob_md(S2& s, MobTrk& k, uint32_t vp_tab, uint32_t mesh, uint32_t m0, uint32_t m1, uint32_t vbase)
{
    const uint32_t d = ld8(mesh + 0xD);
    if (d == k.md) return;
    if (d == 0) s2_formats(s, 0x64, 0x60, m0); else s2_formats(s, 0x6C, 0x68, m1);
    s2_vp(s, ld32(vp_tab + (d + vbase) * 4));
    k.md = d;
}

inline void mob_leaf_rec(S2& s, M30& m, uint32_t rec)
{
    const uint32_t mw = ld32(rec + 4), lod = mw & 0xF, W = ld32(rec + 8);
    m30_leaf(s, m, mw ^ lod, ld32(W), lod, (ld16(W + 4) >> 15) != 0, ld32(W + 0x18));
}

/* the callback frame every moby bucket shares: TOC, ctx caches, file / record output; body(s, m, recs, n) */
template <class Body>
void mob_run(ppu_context* ctx, uint32_t bucket, uint32_t opd, uint32_t seq, uint32_t frame, uint32_t seq_rec, Body body)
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
    M30 m;
    m.T = ld32(r2 - 0x6E18);
    const uint32_t T = m.T;
    s.gctx = ea_ok(T) ? ld32(ld32(T - 0x7FFC)) : 0;
    const bool ok = n && ea_ok(T) && ea_ok(s.gctx);
    if (ok) {
        m.K = ld32(T - 0x7F34);
        m.qn = ld32(ld32(T - 0x7FF8) + 0x104);
        m.gqn = ld32(ld32(T - 0x7F3C) + 0x58);
        s.va_cfg = ld32(T - 0x7F1C);
        for (uint32_t u = 0; u < 15; u++) s.tex[u] = ld32(s.gctx + 0x1C + 4 * u);
        s.vp_cur = ld32(s.gctx + 0x60); s.fp_cur = ld32(s.gctx + 0x5C); s.va_mask = ld16(s.gctx + 0x18);
        body(s, m, recs, n);
    }
    if (g_r2nv_emit) r2nv_push_run(seq_rec, nd.data(), (uint32_t)nd.size());
    if (!seq || !g_ncs.f) return;
    fprintf(g_ncs.f, "run seq %u bucket 0x%02X emitter 0x%08X draws %u%s\n%s", seq, bucket & 0xFF, emitter, s.draws,
            ok ? "" : " unsupported", s.body.c_str());
    fflush(g_ncs.f);
}

/* 0x30 / 0x31 shadow, 0069C6C4 (dec21.c:806-957): FP +0x128, 0324 / 0370 = 0, alpha GEQUAL 0x80; tex 0 + 183C;
   md: formats masks 3 / 0xF, VP + 0x80 (+2 when rec0 == 0xE) */
void m30_body(S2& s, M30& m, uint32_t recs, uint32_t n)
{
    const uint32_t T = m.T, vp_tab = ld32(T - 0x7F18), mats = ld32(ld32(T - 0x7F20));
    s2_fp(s, ld32(ld32(T - 0x7F24) + 0x128));
    s.st.reg[0x0324] = 0; s.st.reg[0x0370] = 0; s.st.reg[0x0304] = 1; s.st.reg[0x0308] = 0x206; s.st.reg[0x030C] = 0x80;
    const uint32_t vb = 0x80 + (ld16(recs) == 0xE ? 2u : 0u);
    MobTrk k;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t rec = recs + i * 0x10, mesh = ld32(rec + 4) & ~0xFu;
        mob_mat(s, k, mats, mesh, true);
        mob_md(s, k, vp_tab, mesh, 3, 0xF, vb);
        mob_loc(s, k, ld32(ld32(rec + 8)));
        mob_leaf_rec(s, m, rec);
    }
}

/* 0x48 / 0x4A depth prepass, 0069C200 (dec21.c:1181-1344): 0324 / 0370 = 0, 0A70 = 1, FP +0x34; phase 1 (no tex 0,
   format masks 1 / 7, VP + 0x7C) until the first mesh with [mesh+0x25] != 0 switches once: md tracker reset, FP +0x128,
   alpha 0304 = 1 / 0308 = GEQUAL / 030C = 0x80, then tex 0, masks 3 / 0xF, VP + 0x80 */
void m48_body(S2& s, M30& m, uint32_t recs, uint32_t n)
{
    const uint32_t T = m.T, vp_tab = ld32(T - 0x7F18), mats = ld32(ld32(T - 0x7F20));
    s.st.reg[0x0324] = 0; s.st.reg[0x0370] = 0; s.st.reg[0x0A70] = 1;
    s2_fp(s, ld32(ld32(T - 0x7F24) + 0x34));
    bool p1 = true;
    MobTrk k;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t rec = recs + i * 0x10, mesh = ld32(rec + 4) & ~0xFu;
        if (p1 && ld8(mesh + 0x25) != 0) {
            k.md = 0xFFFFFFFFu; p1 = false;
            s2_fp(s, ld32(ld32(T - 0x7F24) + 0x128));
            s.st.reg[0x0304] = 1; s.st.reg[0x0308] = 0x206; s.st.reg[0x030C] = 0x80;
        }
        mob_mat(s, k, mats, mesh, !p1);
        mob_md(s, k, vp_tab, mesh, p1 ? 1 : 3, p1 ? 7 : 0xF, p1 ? 0x7C : 0x80);
        mob_loc(s, k, ld32(ld32(rec + 8)));
        mob_leaf_rec(s, m, rec);
    }
}

/* the registration hook (r2_native.cpp r2nv_run). Guppy twins share the callbacks (NCS_MAP_MOBY §A); except 0x31 they are
   r2_native_guppy.cpp's (NATIVE_RE §15), which can reuse the *_body functions here */
bool mob_dispatch(ppu_context* ctx, uint32_t emitter, uint32_t b, uint32_t bucket, uint32_t opd, uint32_t seq, uint32_t frame, uint32_t seq_rec)
{
    if (emitter == 0x0069C6C4u && (b == 0x30 || b == 0x31)) mob_run(ctx, bucket, opd, seq, frame, seq_rec, m30_body);
    else if (emitter == 0x0069C200u && b == 0x48) mob_run(ctx, bucket, opd, seq, frame, seq_rec, m48_body);
    else return false;
    return true;
}