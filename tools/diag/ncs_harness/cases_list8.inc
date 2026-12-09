/* ncs_harness cases for NATIVE_RE §19: bucket 8, the list-8 depth pre-pass 00628A68 (00627C88, 006B6E04, 00626BA0),
 * frames 460-479. Included by ncs_harness.cpp after cases_overlay.inc. T = [r2 - 0x6EF8]: a synthetic table whose
 * float / double constants (the ones 00626BA0 and 00627C88 read) are copied from the EBOOT's own T (0xD6FFB8). */

enum : uint32_t {
    L8T = 0x4A8000, L8G = 0x4A9000, L8VA = 0x4A9100, L8VP = 0x4A9200, L8FP = 0x4A9400, L8MP = 0x4A9600, L8R = 0x4A9700,
    L8F = 0x4A9800, L8C = 0x4A9900, L8E = 0x4AA000, L8MAT = 0x4AB000, L8OBJ = 0x4AC000, L8D = 0x4B0000, L8CACHE = 0x4B8000,
};

/* gate: byte [[T-0x7F28]]+0xC80; end / put: the room words ([T-0x7FD4]+4, the fake context's +8: constant, unlike the
   live FIFO put, so the room the model tracks through 00627C88's allocations is exact) */
static void l8_common(uint32_t gate, uint32_t end, uint32_t put)
{
    common(0x00628A68u, false);
    elf_data();
    W32(R2 - 0x6EF8, L8T);
    static const uint32_t cf[] = {0x7FB8, 0x7FB0, 0x7FA8, 0x7FA0, 0x7F9C, 0x7F98, 0x7F90, 0x7F3C};
    for (uint32_t o : cf) W32(L8T - o, R32(0xD6FFB8u - o));
    W32(L8T - 0x7F40, GCTXP);
    W32(L8T - 0x7F28, L8G); W32(L8G, L8G + 0x10); W8(L8G + 0x10 + 0xC80, gate);
    /* 006B6E04 entries {i, b1, b2, b3, b4, b5}: 0, 1, 3 (freq bits), 0x24 (bit 0: skipped, so the old mask's bit 4 is still disabled), 16 (freq bit 16 dropped by
       & 0xFFFF), 0x4F (bit 15, register 0x1740 + 4*0x4F unmasked) */
    static const uint8_t va[6][6] = {{0, 2, 3, 0x10, 0x01, 1}, {1, 2, 2, 0x0C, 0x00, 0}, {3, 7, 4, 0x20, 0x02, 3},
                                     {0x24, 5, 5, 5, 5, 1}, {16, 2, 3, 0x10, 0x00, 1}, {0x4F, 1, 1, 4, 0x00, 1}};
    W32(L8T - 0x7F34, L8VA); W32(L8VA, 6); W32(L8VA + 4, L8VA + 0x10);
    for (uint32_t j = 0; j < 6; j++) for (uint32_t b = 0; b < 6; b++) W8(L8VA + 0x10 + 6 * j + b, va[j][b]);
    static const uint32_t ids[2] = {7, 33};
    W32(L8T - 0x7F30, L8VP); W32(L8VP + 0x1E8, vpobj(20, 5, 2, ids));
    W32(L8T - 0x7F68, L8FP); W32(L8FP + 0x940, fpobj(3, 0));
    W32(L8T - 0x7F4C, L8MP); W32(L8MP, L8MAT);
    /* materials: tex 0 / tex 1, 1FF8 byte +0x1C, b +0x1D: 0x7F, 0x80 (fixed rows), 5, 0xC8, 0x7E, 0x81 (computed) */
    static const uint8_t bs[6] = {0x7F, 0x80, 5, 0xC8, 0x7E, 0x81};
    for (uint32_t m = 0; m < 6; m++) {
        const uint32_t a = L8MAT + 0x80 * m;
        W32(a, texd(90 + m)); W32(a + 4, texd(m == 1 ? 100 : 100 + m)); W8(a + 0x1C, 0x10 + m); W8(a + 0x1D, bs[m]);
    }
    W32(L8T - 0x7FD4, L8R); W32(L8R + 4, end); W32(L8R + 8, 0x00340000u);
    W32(L8T - 0x7FC8, L8R + 4);
    W32(L8T - 0x7FCC, L8F); W32(L8F + 0x70, 1); W32(L8F + 0x6C, 0x1234);
    W32(L8T - 0x7FD0, L8R + 0x100); W32(L8R + 0x104, L8C); W32(L8C + 8, put);
    W32(L8T - 0x7FE0, L8E); put_d(L8E + 0x50, 0.75);
    for (uint32_t w = 0; w < 0xC0; w++) put_f(L8E + 0x70 + 4 * w, 0.0625f * w - 3.0f);
    for (uint32_t w = 0; w < 0xC0; w++) put_f(L8CACHE + 4 * w, 2.0f - 0.03125f * w);
}

/* obj i: mat, frame word +0xB4 (0x1234: cached rows at L8CACHE) */
static uint32_t l8_obj(uint32_t i, uint32_t mat, uint32_t frame)
{
    const uint32_t o = L8OBJ + 0x100 * i;
    for (uint32_t w = 0; w < 12; w++) put_f(o + 4 * w, 0.5f * w + i);
    W16(o + 0x32, mat); W32(o + 0x58, 0x00500000u + 0x1000 * i); W32(o + 0x5C, 0x40 + i);
    W32(o + 0xB0, L8CACHE); W32(o + 0xB4, frame);
    return o;
}

static uint32_t l8_d(uint32_t i, uint32_t d0, uint32_t len)
{
    const uint32_t d = L8D + 0x100 * i;
    W32(d, d0); W32(d + 4, d0 + len);
    for (uint32_t w = 0; w < 20; w++) put_f(d + 0x60 + 4 * w, 0.25f * w - i);
    return d;
}

static void l8_recs(const std::vector<std::pair<uint32_t, uint32_t>>& v)   /* {obj, d} */
{
    for (size_t i = 0; i < v.size(); i++) { const uint32_t a = RECS + 0x10 * (uint32_t)i; W32(a, 8); W32(a + 4, v[i].first); W32(a + 8, v[i].second); }
}

static bool l8_cases()
{
    bool ok = true;
    uint32_t k = 460;
    /* formats over an old mask 0xF3; obj A (b 0x7F) twice (no second 00627C88), B (b 0x80, tex 1 = A's: hit), C (b 5,
       cached), D (b 0xC8, computed), C, D again (the guest's own cache now); lengths 0x24 (remainder only), 0x200 (full
       only), 0x1F3, 0 (no words), 0x280 from 0xFFFF80 (the full words wrap unmasked), 0x101 from 0x01FFFFFF */
    {
        vm_reset(); l8_common(1, FIFO_END, 0); W16(GCTX + 0x18, 0x00F3);
        const uint32_t A = l8_obj(0, 0, 0), B = l8_obj(1, 1, 0x1234), C = l8_obj(2, 2, 0x1234), D = l8_obj(3, 3, 0x1233);
        l8_recs({{A, l8_d(0, 0x10, 0x24)}, {A, l8_d(1, 0x1000, 0x200)}, {B, l8_d(2, 0x20, 0x1F3)}, {C, l8_d(3, 0x30, 0)},
                 {D, l8_d(4, 0xFFFF80, 0x280)}, {C, l8_d(5, 0x01FFFFFF, 0x101)}, {D, l8_d(6, 0x40, 0x10)}});
        ok &= run(k++, 0x00628A68u, 0x08, 7);
    }
    /* the end the allocations leave: room 0x8610, D computed (-0x300), C cached, D (no second allocation), E computed
       (-0x300: 0x8010), C, F computed (0x7D10): the 7th record fails the room check */
    {
        vm_reset(); l8_common(1, 0x8610, 0);
        const uint32_t C = l8_obj(2, 2, 0x1234), D = l8_obj(3, 3, 0), E = l8_obj(4, 4, 0x1235), F = l8_obj(5, 5, 7);
        l8_recs({{D, l8_d(0, 0x10, 4)}, {C, l8_d(1, 0x20, 4)}, {D, l8_d(2, 0x30, 4)}, {E, l8_d(3, 0x40, 4)},
                 {C, l8_d(4, 0x50, 4)}, {F, l8_d(5, 0x60, 4)}, {C, l8_d(6, 0x70, 4)}});
        ok &= run(k++, 0x00628A68u, 0x08, 7);
    }
    /* an allocation that returns 0 (end 0x30F): the end word becomes 0, room 0x7F00 at the 2nd record */
    {
        vm_reset(); l8_common(1, 0x30F, 0xFFFF8100u);
        const uint32_t D = l8_obj(3, 3, 0), C = l8_obj(2, 2, 0x1234);
        l8_recs({{D, l8_d(0, 0x10, 0x33)}, {C, l8_d(1, 0x20, 4)}});
        ok &= run(k++, 0x00628A68u, 0x08, 2);
    }
    /* gate off: nothing */
    {
        vm_reset(); l8_common(0, FIFO_END, 0);
        const uint32_t A = l8_obj(0, 0, 0);
        l8_recs({{A, l8_d(0, 0x10, 0x24)}});
        ok &= run(k++, 0x00628A68u, 0x08, 1);
    }
    /* room 0x7FF0 at the first record: the prologue only */
    {
        vm_reset(); l8_common(1, 0x8000, 1);
        const uint32_t A = l8_obj(0, 0, 0);
        l8_recs({{A, l8_d(0, 0x10, 0x24)}});
        ok &= run(k++, 0x00628A68u, 0x08, 1);
    }
    /* VP / FP current, obj 0 first (no 00627C88, tex 0 / 1 as they were), then A with tex 0 already bound (tex 1 alone misses) */
    {
        vm_reset(); l8_common(1, FIFO_END, 0);
        W32(GCTX + 0x60, R32(L8VP + 0x1E8)); W32(GCTX + 0x5C, R32(L8FP + 0x940));
        W32(GCTX + 0x1C, R32(L8MAT));
        const uint32_t A = l8_obj(0, 0, 0);
        l8_recs({{0, l8_d(0, 0x10, 0x100)}, {A, l8_d(1, 0x20, 0x101)}});
        ok &= run(k++, 0x00628A68u, 0x08, 2);
    }
    /* n = 0 */
    {
        vm_reset(); l8_common(1, FIFO_END, 0);
        ok &= run(k++, 0x00628A68u, 0x08, 0);
    }
    return ok;
}
