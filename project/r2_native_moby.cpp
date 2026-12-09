/* R2 native renderer, moby / guppy families (NATIVE_RE §9.15+): textually included by r2_native.cpp inside its
 * anonymous namespace (uses its S2 / NcsState / s2_* helpers); not a separate translation unit (not in CMakeLists). */

/* ---- moby bucket 0x30 (NATIVE_RE §9.15): callback 0069C6C4 (q16\dec21.c), every draw through the leaf 0069B894
 * (dec22.c, lifted ppu_recomp_003.cpp 0069B894), NCS_MAP_MOBY.md (its records are 16 bytes, not 8). The moby TOC
 * T = [r2 - 0x6E18]; gctx = [[T-0x7FFC]]. The callback's per-record FIFO-room break is not modelled (the guest draws
 * are then a prefix, word_oracle TRUNC); the leaf's own room check (segment build skipped) is, conservatively (m30_leaf). */
struct M30Seg {                      /* the words a segment cache slot holds: c18, bones (nullopt: unknown), 1738/181C/1820 */
    std::vector<std::pair<uint32_t, std::array<uint32_t, 4>>> c;
    std::vector<uint32_t> unk;
    uint32_t r1738 = 0, r181c = 0, r1820 = 0;
    bool tail_unk = false;            /* the slot's words are uncertain: 1738 / 181C / 1820 unknown, all ids in unk */
};
struct M30 {
    uint32_t T = 0, K = 0;
    uint32_t qn = 0, gqn = 0;         /* simulated igMobyConst queue counts ([T-0x7FF8]+0x104, guppies [T-0x7F3C]+0x58) */
    std::map<uint32_t, M30Seg> built; /* segment cache slots (inst+0x1C)[mesh+0xE] this run fills, with their words */
    uint32_t room0 = 0;               /* the leaf's FIFO room at callback start (m30_room) */
    uint64_t used = 0;                /* an upper bound on how much the room has shrunk since */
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
    if (g.tail_unk) { s.st.reg.erase(0x1738); s.st.reg.erase(0x181C); s.st.reg.erase(0x1820); }
    else { s.st.reg[0x1738] = g.r1738; s.st.reg[0x181C] = g.r181c; s.st.reg[0x1820] = g.r1820; }
}

/* the leaf's FIFO room (dec22.c:96-103): ([[T-0x7F44]+4] & ~0xF) - align16([[[T-0x7F4C] + 4*[[T-0x7F48]+0x70]]+8]),
   clamped at 0 */
uint32_t m30_room(const M30& m)
{
    const uint32_t end = ld32(ld32(m.T - 0x7F44) + 4) & ~0xFu;
    const uint32_t put = (ld32(ld32(ld32(m.T - 0x7F4C) + 4 * ld32(ld32(m.T - 0x7F48) + 0x70)) + 8) + 0xF) & ~0xFu;
    return (int32_t)(end - put) > 0 ? end - put : 0;
}

/* an uncertain segment: c18 and the bones of an n-block segment unknown, the tail unknown. nb = 0: a segment of
   unknown size (not parsable: the guest CALLs whatever is there, up to 255 blocks built by any mesh), so every bone
   constant c32..min(32 + 3 * 255, R2NV_MAX_C) */
M30Seg m30_unknown(uint32_t nb)
{
    M30Seg g;
    g.tail_unk = true;
    g.unk.push_back(18);
    const uint32_t n = nb ? 3 * nb : (3 * 255 < R2NV_MAX_C - 32 ? 3 * 255 : R2NV_MAX_C - 32);
    for (uint32_t i = 0; i < n; i++) g.unk.push_back(32 + i);
    return g;
}

/* a slot built in an earlier bucket: its segment at EA = (value & 0x7FFFFFFF) + [[T-0x7F38]+4] (dec22.c:248-257).
   c18 and the 1738 / 181C / 1820 tail are PPU-written, and so are CPU-path bone blocks (0x341EFC right after c18,
   the tail right after them); an SPU-path segment (dec22.c:188: zero pad to 16, then [mesh+0xC] blocks igMobyConst
   writes, possibly still in flight at callback time) has its tail at exactly ea + 0x20 + align16(n * 0x38), as the
   leaf places it (LAB_0069be54), n = [mesh+0xC] of the current mesh, and *spu = true (bones from the source).
   No scan: a stale tail left in old ring memory inside an unwritten bone area must not be taken.
   false: no well-formed segment there (the guest CALLs it anyway: the caller makes the draw unknown) */
bool m30_parse(const M30& m, uint32_t val, uint32_t mesh, M30Seg& g, bool* spu)
{
    const uint32_t ea = (val & 0x7FFFFFFFu) + ld32(ld32(m.T - 0x7F38) + 4);
    if (!ea_ok(ea) || !ea_ok(ea + 0x8000) || ld32(ea) != m30_hdr(0x1EFC, 5) || ld32(ea + 4) != 18) return false;
    g.c.push_back({18, {ld32(ea + 8), ld32(ea + 12), ld32(ea + 16), ld32(ea + 20)}});
    uint32_t p = ea + 0x18;
    *spu = ld32(p) != m30_hdr(0x1EFC, 13);
    if (*spu) {
        if (ld32(p) != 0 || ld32(p + 4) != 0 || !ld32(mesh + 0x20)) return false;
        p = ea + 0x20 + (((uint32_t)ld8(mesh + 0xC) * 0x38 + 0xF) & ~0xFu);
    } else
        for (; ld32(p) == m30_hdr(0x1EFC, 13) && p < ea + 0x8000; p += 0x38)
            for (uint32_t r = 0; r < 3; r++)
                g.c.push_back({ld32(p + 4) + r, {ld32(p + 8 + 16 * r), ld32(p + 12 + 16 * r), ld32(p + 16 + 16 * r), ld32(p + 20 + 16 * r)}});
    if (ld32(p) != m30_hdr(0x1738, 1) || ld32(p + 8) != m30_hdr(0x181C, 2) || ld32(p + 0x14) != 0x00020000u) return false;
    g.r1738 = ld32(p + 4); g.r181c = ld32(p + 12); g.r1820 = ld32(p + 16);
    return true;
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
    const uint32_t cnt = ld16(mesh + 0x12 + 4 * lod);
    /* bytes this record may take from the room before the leaf's check: record state, viewport swaps, the draw words,
       the VP upload (counted whenever one is current: at most one per record) */
    m.used += 0x400 + 4 * ((cnt + 0xFFu) >> 8) + (s.st.has_vpw ? 16u * s.st.vpw_n + 0x40 : 0u);
    if (vpswap) m30_viewport(s, m, false);
    const uint32_t cache = ld32(inst + 0x1C), ce = cache ? cache + 4 * (uint32_t)ld8(mesh + 0xE) : 0;
    const auto hit = ce ? m.built.find(ce) : m.built.end();
    M30Seg g;
    bool spu = false, skip = false;
    const uint32_t list = ld32(mesh + 0x20), src = ld32(inst + 0x10);
    const bool guppy = list && skin != 0xFFFFFFFFu;
    const uint32_t nb = list ? ld8(mesh + 0xC) : 1;
    if (hit != m.built.end()) {
        g = hit->second;
        if (g.tail_unk) {   /* the slot was built or left 0 (then rebuilt now, maybe with this mesh's blocks) */
            std::set<uint32_t> u(g.unk.begin(), g.unk.end());
            for (uint32_t i = 0; i < 3 * nb; i++) u.insert(32 + i);
            g.unk.assign(u.begin(), u.end());
        }
    } else if (ce && ld32(ce) != 0) {
        if (!m30_parse(m, ld32(ce), mesh, g, &spu)) { g = m30_unknown(0); spu = false; }
        else if (spu) {   /* the SPU bone area: from the source, the current mesh's list (unknown for guppies) */
            for (uint32_t i = 0; i < nb; i++)
                for (uint32_t r = 0; r < 3; r++) {
                    if (guppy) g.unk.push_back(32 + 3 * i + r);
                    else {
                        const uint32_t b = src + 0x30 * (uint32_t)ld16(list + 2 * i) + 16 * r;
                        g.c.push_back({32 + 3 * i + r, {ld32(b), ld32(b + 4), ld32(b + 8), ld32(b + 12)}});
                    }
                }
        }
    } else {
        /* the leaf's room check (dec22.c:94-103): room <= size + 0x8440 skips the segment (no CALL, slot left 0) but
           still draws. The room now is in [room0 - used, room0]: certain skip, certain build, or uncertain (then the
           slot's words and the draw's are unknown: R2NV_D_CINC, the native draw is skipped) */
        const uint32_t size = list ? (nb * 0x38 + 0xF) & ~0xFu : 0x40u, lim = size + 0x8440;
        m.used += size + 0x50;
        if (m.room0 <= lim) skip = true;
        else if ((uint64_t)m.room0 - lim <= m.used) {
            g = m30_unknown(nb);
            if (list) { uint32_t& q = guppy ? m.gqn : m.qn; if (q < 0x1000) q++; }   /* the queue count is unknown too */
            if (ce) m.built[ce] = g;
        } else {
            g.c.push_back({18, {ld32(inst), ld32(inst + 4), ld32(inst + 8), ld32(inst + 12)}});
            bool unk = false;
            if (list) {
                uint32_t& q = guppy ? m.gqn : m.qn;
                if (q < 0x1000) { q++; unk = guppy; }
            }
            for (uint32_t i = 0; i < nb; i++) {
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
    }
    if (!skip) m30_apply(s, g);
    s.st.reg[0x1714] = 0;
    s2_emit(s, ld32(mesh) + ld16(mesh + 0x10 + 4 * lod), cnt, false);
    /* word_oracle: constants (and 1738 / 181C / 1820) the model cannot know are not covered at this draw */
    if (!s.st.cunk.empty() && !s.body.empty() && s.body.back() == '\n') { s.body.pop_back(); s.body += " unk=seg\n"; }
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
        m.room0 = m30_room(m);
        m.used = 0x800;   /* the callback prologue */
        s.va_cfg = ld32(T - 0x7F1C);
        s.tocp = ld32(r2 - 0x6DC0);   /* 006B7E4C / 006B7EBC (0x16) */
        s.pcache = ld32(ld32(s.tocp - 0x7FF4));
        for (uint32_t u = 0; u < 15; u++) s.tex[u] = ld32(s.gctx + 0x1C + 4 * u);
        s.vp_cur = ld32(s.gctx + 0x60); s.fp_cur = ld32(s.gctx + 0x5C); s.va_mask = ld16(s.gctx + 0x18);
        body(s, m, recs, n);
    }
    if (g_r2nv_emit && seq_rec) r2nv_push_run(seq_rec, nd.data(), (uint32_t)nd.size());
    if (g_r2nv_vfy) r2nv_vfy_pred(ok, s.draws, s.body.data(), s.body.size());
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

/* 0x06 / 0x07 main, 0069CAEC (dec21.c:1-247): 005A3264 (0064 = 0x470, 0068 = 0), 0310 / 0304 = 0, 0A70 / 0A74 = 1,
   c25..27 = the 12 words at [rec0 + 0xC]. Per record f = u16(rec+2) >> 12: on an f change VP [[T-0x7F18] + 0x298 +
   (f&7)*4], FP [[T-0x7F24] + 0x900 + (f&0xE)*4], formats by mesh[0xD] with mask [[T-0x8000] + 0x10 + (f&7)*4]; on a
   material change c24 = (0, 0, [mat+0x38] * [T-0x7F14] (fmuls), 0), 183C, tex 0 (f&8), tex 1 (!(f&2)), tex 2 / 3 and
   c21 = ([mat+0x68], [mat+0x34], 0, 0) (!(f&4)); 00ADEEC0; c16 = mesh + 0x30; the leaf */
void m06_body(S2& s, M30& m, uint32_t recs, uint32_t n)
{
    const uint32_t T = m.T, vp_tab = ld32(T - 0x7F18), mats = ld32(ld32(T - 0x7F20)), fps = ld32(T - 0x7F24);
    const uint32_t masks = ld32(T - 0x8000) + 0x10;
    s.st.reg[0x0064] = 0x470; s.st.reg[0x0068] = 0;
    s.st.reg[0x0310] = 0; s.st.reg[0x0304] = 0; s.st.reg[0x0A70] = 1; s.st.reg[0x0A74] = 1;
    const uint32_t c25 = ld32(recs + 0xC);
    for (uint32_t j = 0; j < 3; j++) s2_c_ea(s, 25 + j, c25 + 16 * j);
    uint32_t pf = 0xFFFFFFFFu;
    MobTrk k;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t rec = recs + i * 0x10, mesh = ld32(rec + 4) & ~0xFu, f = ld16(rec + 2) >> 12;
        if (f != pf) {
            s2_vp(s, ld32(vp_tab + 0x298 + (f & 7) * 4));
            s2_fp(s, ld32(fps + 0x900 + (f & 0xE) * 4));
            if (ld8(mesh + 0xD) == 0) s2_formats(s, 0x64, 0x60, ld32(masks + (f & 7) * 4));
            else s2_formats(s, 0x6C, 0x68, ld32(masks + (f & 7) * 4));
            pf = f;
        }
        const uint32_t mi = ld16(mesh + 8);
        if (mi != k.mi) {
            const uint32_t mat = mi * 0x80 + mats;
            s2_c(s, 24, 0, 0, fbits(bitsf(ld32(mat + 0x38)) * bitsf(ld32(T - 0x7F14))), 0);
            const uint32_t v = ((ld8(mat + 0x13) ^ 2u) >> 1) & 1;
            if (v != k.b183c) { s.st.reg[0x183C] = v; k.b183c = v; }
            if (f & 8) s2_tex(s, 0, ld32(mat));
            if (!(f & 2)) s2_tex(s, 1, ld32(mat + 4));
            if (!(f & 4)) {
                s2_tex(s, 2, ld32(mat + 8)); s2_tex(s, 3, ld32(mat + 0xC));
                s2_c(s, 21, ld32(mat + 0x68), ld32(mat + 0x34), 0, 0);
            }
            k.mi = mi;
        }
        mob_loc(s, k, ld32(ld32(rec + 8)));
        s2_c_ea(s, 16, mesh + 0x30);
        mob_leaf_rec(s, m, rec);
    }
}

/* 0069D4C0 (dec22.c:368-550), the per-instance FP of 0x16 / 0x24 / 0x36 / 0x49: fp = [[T-0x7F24] + 0x4DC + 4*(p5*0x20 + p4)];
   when the material index, the u64 [W+8] or fp changed: patch slots 1.. (n = byte [[T-0x7F0C] + p4]) from mat+0x30 and
   slots 6.. (5, or 3 when p4&8) from W+0x20, 00A931B4; on a material change tex 0-3, c21 = ([mat+0x68], 0, 0, 0) and
   183C (own tracker); on a [W+8] change c24 / c25 = W+0x50 .. W+0x6F */
struct MobD4 { uint32_t mi = 0xFFFFFFFFu, fp = 0, b183c = 0xFFFFFFFFu; uint64_t ik = ~0ull; };
inline uint64_t mob_ld64(uint32_t ea) { return (uint64_t)ld32(ea) << 32 | ld32(ea + 4); }
void mob_d4c0(S2& s, MobD4& d, uint32_t T, uint32_t W, uint32_t mat, uint32_t mi, uint32_t p4, uint32_t p5)
{
    const uint32_t fp = ld32(ld32(T - 0x7F24) + 0x4DC + 4 * ((p5 & 0x7FFFFFFu) * 0x20 + p4));
    const uint64_t ik = mob_ld64(W + 8);
    const bool mc = mi != d.mi, ic = ik != d.ik;
    if (!mc && !ic && fp == d.fp) return;
    d.fp = fp; d.ik = ik;
    s2_patch(s, fp, 1, ld8(ld32(T - 0x7F0C) + p4), 0x1C, mat + 0x30);
    s2_patch(s, fp, 6, (p4 & 8) ? 3u : 5u, 0x30, W + 0x20);
    s2_fp(s, fp);
    if (mc) {
        d.mi = mi;
        for (uint32_t u = 0; u < 4; u++) s2_tex(s, u, ld32(mat + 4 * u));
        s2_c(s, 21, ld32(mat + 0x68), 0, 0, 0);
        const uint32_t v = ((ld8(mat + 0x13) ^ 2u) >> 1) & 1;
        if (v != d.b183c) { s.st.reg[0x183C] = v; d.b183c = v; }
    }
    if (ic) { s2_c_ea(s, 24, W + 0x50); s2_c_ea(s, 25, W + 0x60); }
}

/* the c20 tint: mat+0x20..0x28, times W+0x70..0x78 unless mat[0x13]&0x10 (fmuls); re-sent as (tint, 1.0) when the largest
   |previous - tint| (fsubs, fsel max: a NaN difference picks the other operand) exceeds f32 [T-0x7F68] */
struct MobTint { float x = 1.0f, y = 1.0f, z = 1.0f; };
void mob_tint(S2& s, MobTint& t, uint32_t T, uint32_t mat, uint32_t W)
{
    float x = bitsf(ld32(mat + 0x20)), y = bitsf(ld32(mat + 0x24)), z = bitsf(ld32(mat + 0x28));
    if (!(ld8(mat + 0x13) & 0x10)) { x *= bitsf(ld32(W + 0x70)); y *= bitsf(ld32(W + 0x74)); z *= bitsf(ld32(W + 0x78)); }
    auto ab = [](float v) { return (double)(v < 0.0f ? -v : v); };
    const double ax = ab(t.x - x), ay = ab(t.y - y), az = ab(t.z - z);
    const double m1 = (ax - ay >= 0.0) ? ax : ay, m2 = (m1 - az >= 0.0) ? m1 : az;
    if (m2 > (double)bitsf(ld32(T - 0x7F68))) {
        t.x = x; t.y = y; t.z = z;
        s2_c(s, 20, fbits(x), fbits(y), fbits(z), 0x3F800000u);
    }
}

/* 0069F128 (dec22.c:594-953), 0x16's f&8 handoff for the remaining records: c20 = 1 (fresh tint / location trackers).
   Phase A until an f change with f&4: on f changes formats (0x64, 0x60, 7) / (0x6C, 0x68, 0x1F) by f&2, VP [[T-0x7F18] +
   0x218 / 0x21C], fp = [[T-0x7F24] + 0x4EC] (00A931B4); on a material change (pointer, first != 0) patch slots 1-3 from
   mat+0x30, tex 0 / 2, 183C (always sent); on a [W+8] change slots 6-10 from W+0x20; either: 00A92F98. Phase B: VP + 0x210
   / 0x214, fp + 0x4DC, material change without patches, [W+8] tracker restarted (-1): patches + 00A92F98. No c16 / packets. */
void m16_f128(S2& s, M30& m, uint32_t recs, uint32_t n)
{
    const uint32_t T = m.T, vpt = ld32(T - 0x7F18), mats = ld32(ld32(T - 0x7F20)), fps = ld32(T - 0x7F24);
    s2_c(s, 20, 0x3F800000u, 0x3F800000u, 0x3F800000u, 0x3F800000u);
    MobTint t;
    MobTrk k;
    uint32_t pf = 0xFFFFFFFFu, pm = 0, fp = 0, i = 0;
    uint64_t pik = ~0ull;
    auto rec_fmt = [&](uint32_t f, uint32_t va, uint32_t vb, uint32_t fpo) {
        if (f & 2) s2_formats(s, 0x6C, 0x68, 0x1F); else s2_formats(s, 0x64, 0x60, 7);
        s2_vp(s, ld32(vpt + ((f & 2) ? vb : va)));
        fp = ld32(fps + fpo);
        s2_fp(s, fp);
    };
    for (; i < n; i++) {
        const uint32_t rec = recs + i * 0x10, f = ld16(rec + 2) >> 12, W = ld32(rec + 8);
        if ((f & 0xE) != pf) {
            if (f & 4) break;
            rec_fmt(f, 0x218, 0x21C, 0x4EC);
        }
        mob_loc(s, k, ld32(W));
        const uint32_t mat = ld16((ld32(rec + 4) & ~0xFu) + 8) * 0x80 + mats;
        const bool mc = mat != pm;
        if (mc) {
            s2_patch(s, fp, 1, 3, 0x1C, mat + 0x30);
            s2_tex(s, 0, ld32(mat)); s2_tex(s, 2, ld32(mat + 8));
            s.st.reg[0x183C] = ((ld8(mat + 0x13) ^ 2u) >> 1) & 1;
            pm = mat;
        }
        const uint64_t ik = mob_ld64(W + 8);
        const bool ic = ik != pik;
        if (ic) { s2_patch(s, fp, 6, 5, 0x30, W + 0x20); pik = ik; }
        if (mc || ic) s2_fp_ring(s, fp);
        mob_tint(s, t, T, mat, W);
        mob_leaf_rec(s, m, rec);
        pf = f & 0xE;
    }
    pik = ~0ull;
    for (; i < n; i++) {
        const uint32_t rec = recs + i * 0x10, f = ld16(rec + 2) >> 12, W = ld32(rec + 8);
        if ((f & 0xE) != pf) rec_fmt(f, 0x210, 0x214, 0x4DC);
        mob_loc(s, k, ld32(W));
        const uint32_t mat = ld16((ld32(rec + 4) & ~0xFu) + 8) * 0x80 + mats;
        if (mat != pm) {
            s2_tex(s, 0, ld32(mat)); s2_tex(s, 2, ld32(mat + 8));
            s.st.reg[0x183C] = ((ld8(mat + 0x13) ^ 2u) >> 1) & 1;
            pm = mat;
        }
        const uint64_t ik = mob_ld64(W + 8);
        if (ik != pik) { s2_patch(s, fp, 6, 5, 0x30, W + 0x20); s2_fp_ring(s, fp); pik = ik; }
        mob_tint(s, t, T, mat, W);
        mob_leaf_rec(s, m, rec);
        pf = f & 0xE;
    }
}

/* 0x16 / 0x17, 0069FAEC (dec21.c:248-508): 0A70 = (byte [[T-0x7F50]]+0xC80 == 0), 0064D8F0(1,1) (tex 5 / 6, untracked),
   c20 = 1. f = u16(rec+2) >> 12; on an f&0xE change: loop 1 (until f&0xC) formats (0x64, 0x60) / (0x6C, 0x68) by f&2, mask
   -1, and the prebuilt block 8 / 9 (006B7E4C); loop 2 the same with blocks 6 / 7, or with f&8 the 0069F128 handoff for
   the rest. Per record: 00ADEEC0, the 006B7EBC packet (rec[0xF] >> 3), the c20 tint, c16 = mesh+0x30, 0069D4C0 (p4 =
   rec[0xF]), the leaf. The per-record FIFO room check (< 0x8000: epilogue) is a guest-side prefix (word_oracle TRUNC). */
void m16_body(S2& s, M30& m, uint32_t recs, uint32_t n)
{
    const uint32_t T = m.T, mats = ld32(ld32(T - 0x7F20));
    s.st.reg[0x0A70] = ld8(ld32(ld32(T - 0x7F50)) + 0xC80) == 0 ? 1u : 0u;
    s.unp = true;
    s2_c(s, 20, 0x3F800000u, 0x3F800000u, 0x3F800000u, 0x3F800000u);
    MobTint t;
    MobTrk k;
    MobD4 d;
    uint32_t pf = 0xFFFFFFFFu;
    bool p2 = false;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t rec = recs + i * 0x10, f = ld16(rec + 2) >> 12, W = ld32(rec + 8);
        if ((f & 0xE) != pf) {
            if (!p2 && (f & 0xC)) p2 = true;
            if (p2 && (f & 8)) { m16_f128(s, m, rec, n - i); return; }
            if (f & 2) s2_formats(s, 0x6C, 0x68, 0xFFFFFFFFu); else s2_formats(s, 0x64, 0x60, 0xFFFFFFFFu);
            s2_call(s, (p2 ? 6u : 8u) + ((f & 2) ? 1u : 0u));
        }
        mob_loc(s, k, ld32(W));
        const uint32_t mesh = ld32(rec + 4) & ~0xFu, mi = ld16(mesh + 8), mat = mi * 0x80 + mats, p4 = ld32(rec + 0xC) & 0xFF;
        s2_packet(s, p4 >> 3);
        mob_tint(s, t, T, mat, W);
        s2_c_ea(s, 16, mesh + 0x30);
        mob_d4c0(s, d, T, W, mat, mi, p4, 0);
        mob_leaf_rec(s, m, rec);
        pf = f & 0xE;
    }
}

/* the registration hook (r2_native.cpp r2nv_run). Guppy twins share the callbacks (NCS_MAP_MOBY §A); except 0x31 they are
   r2_native_guppy.cpp's (NATIVE_RE §15), which can reuse the *_body functions here */
bool mob_dispatch(ppu_context* ctx, uint32_t emitter, uint32_t b, uint32_t bucket, uint32_t opd, uint32_t seq, uint32_t frame, uint32_t seq_rec)
{
    if (emitter == 0x0069C6C4u && (b == 0x30 || b == 0x31)) mob_run(ctx, bucket, opd, seq, frame, seq_rec, m30_body);
    else if (emitter == 0x0069C200u && b == 0x48) mob_run(ctx, bucket, opd, seq, frame, seq_rec, m48_body);
    else if (emitter == 0x0069CAECu && b == 0x06) mob_run(ctx, bucket, opd, seq, frame, seq_rec, m06_body);
    else if (emitter == 0x0069FAECu && b == 0x16) mob_run(ctx, bucket, opd, seq, frame, seq_rec, m16_body);
    else return false;
    return true;
}