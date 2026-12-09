/* Offline NCS harness (NATIVE_RE §9.13): runs a tie-bucket emitter's LIFTED guest code (gen\lifted.cpp, extracted by
 * extract_lifted.py) on synthetic guest memory, and r2_native.cpp's token model on the same memory, then writes what
 * word_oracle.py reads: fifodiff_f<k>.bin (the words the guest wrote to its FIFO, JUMP/CALL targets as follow records)
 * and ncs_f<k>.txt (the tokens). No game boot, no RSX: it proves the emitter model against the game's own code paths on
 * data shaped like the game's. One scenario per "frame" k. Run with R2_NATIVE=shadow (run_harness.ps1 does). */
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include "ppu_recomp.h"
#include "r2_native_rec.h"

/* ------------------------------------------------------------------ guest memory: 4 GB reserved, committed on touch */
extern "C" {
uint8_t* vm_base = nullptr;
PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*) = nullptr;
int g_r2fd_on = 1;
int ppu_fp_fmadds_interp = 0, ppu_fp_fmas_exact = 1, ppu_fp_farith_exact = 1;   /* the runtime's defaults */
unsigned char* g_spu_coh_bitmap_p = nullptr;
volatile int g_spu_coh_armed = 0;
}
static const size_t VM_SIZE = 0x100000000ull;

static LONG CALLBACK commit_on_touch(EXCEPTION_POINTERS* ep)
{
    if (ep->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION) return EXCEPTION_CONTINUE_SEARCH;
    const uintptr_t a = (uintptr_t)ep->ExceptionRecord->ExceptionInformation[1];
    if (a < (uintptr_t)vm_base || a >= (uintptr_t)vm_base + VM_SIZE) return EXCEPTION_CONTINUE_SEARCH;
    if (!VirtualAlloc((void*)(a & ~(uintptr_t)0xFFFF), 0x10000, MEM_COMMIT, PAGE_READWRITE)) return EXCEPTION_CONTINUE_SEARCH;
    return EXCEPTION_CONTINUE_EXECUTION;
}
static void vm_reset() { VirtualFree(vm_base, VM_SIZE, MEM_DECOMMIT); }

extern "C" {
uint8_t vm_read8(uint64_t a) { return vm_base[(uint32_t)a]; }
uint16_t vm_read16(uint64_t a) { uint16_t v; memcpy(&v, vm_base + (uint32_t)a, 2); return _byteswap_ushort(v); }
uint32_t vm_read32(uint64_t a) { uint32_t v; memcpy(&v, vm_base + (uint32_t)a, 4); return _byteswap_ulong(v); }
uint64_t vm_read64(uint64_t a) { uint64_t v; memcpy(&v, vm_base + (uint32_t)a, 8); return _byteswap_uint64(v); }
void vm_write8(uint64_t a, uint8_t v) { vm_base[(uint32_t)a] = v; }
void vm_write16(uint64_t a, uint16_t v) { v = _byteswap_ushort(v); memcpy(vm_base + (uint32_t)a, &v, 2); }
void vm_write32(uint64_t a, uint32_t v) { v = _byteswap_ulong(v); memcpy(vm_base + (uint32_t)a, &v, 4); }
void vm_write64(uint64_t a, uint64_t v) { v = _byteswap_uint64(v); memcpy(vm_base + (uint32_t)a, &v, 8); }
int ppu_stwcx32(uint64_t a, uint32_t e, uint32_t v) { if (vm_read32(a) != e) return 0; vm_write32(a, v); return 1; }
int ppu_stdcx64(uint64_t a, uint64_t e, uint64_t v) { if (vm_read64(a) != e) return 0; vm_write64(a, v); return 1; }
uint64_t ppu_timebase_now(void) { return 0; }

static int g_bad = 0;
void ps3_indirect_call(ppu_context* c) { fprintf(stderr, "harness: indirect call to %08llX (ctr)\n", (unsigned long long)c->ctr); g_bad++; }
void ps3_indirect_call_to(ppu_context*, uint32_t t) { fprintf(stderr, "harness: indirect call to %08X\n", t); g_bad++; }
void ps3_hle_call(unsigned nid, ppu_context*) { fprintf(stderr, "harness: HLE call %08X\n", nid); g_bad++; }
void lv2_syscall(ppu_context* c) { fprintf(stderr, "harness: syscall %llu\n", (unsigned long long)c->gpr[11]); g_bad++; }

/* hooks of the port build: off (the guest's own code runs) */
int r2_hot_gcmtex(ppu_context*) { return 0; }
int r2_hot_gcmvpc(ppu_context*) { return 0; }
void r2fd_cb(ppu_context*, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t) {}
void r2fd_cb_end(ppu_context*, uint32_t, uint32_t) {}
void r2fd_emit(ppu_context*, uint32_t) {}
void r2fd_job_param(ppu_context*, uint32_t, uint32_t, uint32_t) {}
void r2fd_job_cmd(ppu_context*, uint32_t, uint32_t) {}

/* r2_native.cpp's view of the FIFO-diff capture */
static uint32_t g_frame = 0;
static char g_dir[512];
uint32_t r2fd_cur_seq(uint32_t* frame) { *frame = g_frame; return 1; }
const char* r2fd_dir(void) { return g_dir; }
static uint32_t g_nrec = 0;
void r2nv_push_run(uint32_t, const struct r2nv_ndraw*, uint32_t n) { g_nrec += n; }
void r2nv_run(ppu_context* ctx, uint32_t begin, uint32_t bucket, uint32_t opd, uint32_t r30);
}

/* ------------------------------------------------------------------ synthetic guest data */
static void W8(uint32_t a, uint32_t v) { vm_write8(a, (uint8_t)v); }
static void W16(uint32_t a, uint32_t v) { vm_write16(a, (uint16_t)v); }
static void W32(uint32_t a, uint32_t v) { vm_write32(a, v); }
static uint32_t R32(uint32_t a) { return vm_read32(a); }
static uint32_t hdr(uint32_t m, uint32_t n) { return n << 18 | m; }
static uint32_t fbits(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }

enum : uint32_t {
    OPD = 0x10000, R2 = 0x26E88, TOC = 0x40000, TOCP = 0x50000, TOC2 = 0x58000, TOC3 = 0xC8000, RING = 0x5A000, ROOM = 0x5B000, RINGBUF = 0x02000000,
    CALLTAB = 0x52000, PCACHE = 0x53000, IOB = 0x53100, BLK = 0x54000,
    GCTXP = 0x60000, GCTX = 0x61000, CFG = 0x63000, PL = 0x63800, PLBUF = 0x63900, MATS = 0x64000,
    FPTAB = 0x65000, VPTAB = 0x66000, VACFG = 0x67000, CNT = 0x68000, A70 = 0x68100, K14 = 0x68400, FPS14 = 0x68800,
    SRC14 = 0x68C00, MAT = 0x70000, TEX4 = 0x74000, LM = 0x75000, TEXD = 0x78000,
    FPOBJ = 0x80000, VPOBJ = 0x90000, MESH = 0xA0000, POOL = 0x100000, RECS = 0x200000, IB = 0x300000,
    FIFO = 0x01000000, FIFO_END = 0x01800000, STACK = 0x0F000000,
};

/* texture descriptor tex k (what 00A92CDC reads): 8 words of plausible gcm CellGcmTexture */
static uint32_t texd(uint32_t k)
{
    const uint32_t t = TEXD + k * 0x40;
    if (!R32(t)) {
        W32(t + 0x00, 0x00000000u | 0x81 << 8 | 0x0A);   /* format / mipmap / dimension words: arbitrary but fixed */
        W32(t + 0x04, 0x00010000u + k);
        W32(t + 0x08, 0x0000AAE4u);
        W32(t + 0x0C, 0x87F87FFFu ^ (k * 0x01010101u));
        W32(t + 0x10, 0x01000100u);
        W32(t + 0x14, 0x00000001u);
        W32(t + 0x18, 0x00100000u + k * 0x1000);
        W32(t + 0x1C, 0x00000002u + k);
    }
    return t;
}

/* FP object: len 0x100 (16 rows) of ucode at +0x80, slot tables +0x18 + 4*slot, lists from +0x60 */
static uint32_t fpobj(uint32_t k, uint32_t nslots)
{
    const uint32_t fp = FPOBJ + k * 0x400;
    W32(fp + 0x00, 0x100);
    W16(fp + 0x04, 0x0155 + k); W16(fp + 0x06, 0x02A3 ^ k);
    W32(fp + 0x08, 0x00010000u + k);         /* 1D60 */
    W32(fp + 0x0C, 0x00200000u + k * 0x400 | 1); /* 08E4 */
    W32(fp + 0x10, 0x80);
    W32(fp + 0x14, nslots);
    uint32_t list = fp + 0x200;
    for (uint32_t s = 0; s < 16; s++) {
        W32(fp + 0x18 + 4 * s, list - fp);
        const uint32_t cnt = 1 + (s + k) % 2;
        W16(list, cnt);
        for (uint32_t q = 0; q < cnt; q++) W16(list + 2 + 2 * q, (s * 3 + q * 7 + k) % 16);
        list += 8;
    }
    for (uint32_t w = 0; w < 0x40; w++) W32(fp + 0x80 + 4 * w, 0x10000001u * (w + 1) ^ (k << 8));
    return fp;
}

/* VP object for 00A927D8: ni instructions, slot, 1FF0/1FF4/1EF8, nc constants */
static uint32_t vpobj(uint32_t k, uint32_t ni, uint32_t nc, const uint32_t* ids)
{
    const uint32_t vp = VPOBJ + k * 0x800;
    W16(vp, ni); W16(vp + 2, 0x40 + k * 0x20);
    W32(vp + 4, 0x0000FF0Fu ^ k); W32(vp + 8, 0x00003FE1u ^ k); W32(vp + 0xC, 0);
    W16(vp + 0x12, 0x400); W16(vp + 0x16, nc);
    for (uint32_t j = 0; j < nc; j++) W32(vp + 0x18 + 4 * j, ids[j]);
    const uint32_t vals = vp + ((nc * 4 + 0x27) & ~0xFu);
    for (uint32_t j = 0; j < nc * 4; j++) W32(vals + 4 * j, fbits(0.5f + j + k));
    for (uint32_t w = 0; w < ni * 4; w++) W32(vp + 0x400 + 4 * w, 0x40001C6Cu + w * 0x01010101u + k);
    return vp;
}

/* prebuilt block p (006B7E4C CALL target, 006B7EBC packets) */
static void block(uint32_t p, bool shrub = false)
{
    const uint32_t base = BLK + p * 0x1000;
    W32(CALLTAB + 8 * p, base); W16(CALLTAB + 8 * p + 4, 0x100);
    for (uint32_t sel = 0; sel < 16; sel++) {
        const uint32_t a = base + sel * 0x20;
        /* shrub packets leave 0304-030C to the callbacks (their prologue / blend writes stay observable) */
        const uint32_t w[7] = {hdr(0x0304, 3), 0x1000u + sel + p * 0x100, 0x2000u + sel, 0x3000u + p,
                               hdr(0x0A60, 2), 0x4000u + sel, 0x5000u + p};
        const uint32_t ws[7] = {hdr(0x0A60, 2), 0x1000u + sel + p * 0x100, 0x2000u + sel, hdr(0x0A6C, 1), 0x0200u + (sel & 7),
                                hdr(0x0A64, 1), 0x4000u + sel};
        for (int i = 0; i < 7; i++) W32(a + 4 * i, shrub ? ws[i] : w[i]);
    }
    uint32_t a = base + 0x400;
    auto put = [&](uint32_t v) { W32(a, v); a += 4; };
    put(hdr(0x0A78, 2)); put(fbits(1.0f + p)); put(fbits(2.0f));
    put(hdr(0x1EFC, 5)); put(5 + p); for (int i = 0; i < 4; i++) put(fbits(0.25f * i + p));
    put(hdr(0x1D78, 1)); put(p);
    put(0x00020000u);   /* RETURN */
}

struct Rec { uint32_t f, mesh, lod, inst, rep, sel, mask; };

static void common(uint32_t emitter, bool deferral)
{
    W32(OPD, emitter); W32(OPD + 4, R2);
    W32(R2 - 0x6E88, TOC); W32(R2 - 0x6DC0, TOCP); W32(R2 - 0x6EB4, TOC3); W32(R2 - 0x7A08, TOC2);
    /* 00A92F98's FP ring {_, base, size, cursor} and the io base it subtracts (0: io offset == EA) */
    W32(TOC2 - 0x7FD0, RING); W32(RING + 4, RINGBUF); W32(RING + 8, 0x100000); W32(RING + 0xC, 0);
    W32(TOC2 - 0x7FCC, IOB); W32(TOC2 - 0x7FC8, IOB); W32(TOC2 - 0x7FF8, IOB + 0x40);
    W32(TOC - 0x8000, GCTXP); W32(GCTXP, GCTX);
    W32(TOCP - 0x7FFC, GCTXP); W32(TOCP - 0x7FF4, PCACHE); W32(PCACHE, 0xFFFFFFFFu);
    W32(TOCP - 0x7FF8, IOB); W32(IOB + 4, 0);
    W32(TOCP - 0x8000, CALLTAB);
    for (uint32_t p = 0; p < 3; p++) block(p);
    /* gcm context: begin / end / current, the callback never needed (8 MB) */
    W32(GCTX + 0, FIFO); W32(GCTX + 4, FIFO_END); W32(GCTX + 8, FIFO); W32(GCTX + 0xC, 0);
    W16(GCTX + 0x18, 0x0003);
    for (uint32_t u = 0; u < 15; u++) W32(GCTX + 0x1C + 4 * u, u == 7 ? texd(40) : 0);
    W32(GCTX + 0x5C, 0); W32(GCTX + 0x60, 0);
    W32(TOC - 0x7FF8, CFG); W32(CFG + 0x60, POOL); W32(CFG + 0x68, 4); W32(CFG + 0x6C, 0x50);
    W32(TOC - 0x7FFC, PL); W32(PL + 0x18, PLBUF); W32(PL + 0x1C, deferral ? PLBUF + 8 : PLBUF);
    W32(TOC - 0x7F90, MATS); W32(MATS, MAT); W32(MATS + 0x48, TEX4); W32(MATS + 0x70, LM);
    W32(TOC - 0x7F0C, FPTAB); W32(TOC - 0x7F10, VPTAB); W32(TOC - 0x7F08, VACFG);
    W32(TOC - 0x7EF0, CNT); W32(TOC - 0x7EEC, texd(30));
    W32(TOC - 0x7EE0, A70); W32(A70, A70 + 0x10); W8(A70 + 0x10 + 0xC80, 0);
    /* the per-record FIFO room check (00670A78 @ 00670B14 ..): end [[TOC-0x7FD8]+4] - put [[[TOC-0x7FD4] + 4*[[TOC-0x7FD0]+0x70]]+8] >= 0x8000 */
    W32(TOC - 0x7FD8, ROOM); W32(ROOM + 4, FIFO_END);
    W32(TOC - 0x7FD0, ROOM + 0x10); W32(ROOM + 0x10 + 0x70, 0);
    W32(TOC - 0x7FD4, ROOM + 0x100); W32(ROOM + 0x100, ROOM + 0x200); W32(ROOM + 0x200 + 8, FIFO);
    /* vertex-format tables: (tab, n) at +0x38/0x3C .. +0x48/0x4C; entries {index, type, size, stride} */
    for (uint32_t t = 0; t < 3; t++) {
        const uint32_t tab = VACFG + 0x100 + t * 0x40, n = 3 + t;
        W32(VACFG + 0x38 + 8 * t + 4, tab); W32(VACFG + 0x38 + 8 * t, n);
        for (uint32_t j = 0; j < n; j++) { W8(tab + 4 * j, j * 2 + t % 2); W8(tab + 4 * j + 1, 2 + j); W8(tab + 4 * j + 2, 3); W8(tab + 4 * j + 3, 0x10 + 4 * j + t); }
    }
    for (uint32_t s = 0; s < 32; s++) W8(CNT + s, 1 + s % 3);
    /* FP tables: every slot the emitters index, a few distinct programs; one with no patch slots (08E4 fixed) */
    for (uint32_t i = 0; i < 0x240; i++) W32(FPTAB + 4 * i, fpobj(i % 5, (i % 5) == 3 ? 0 : 12 + i % 3));
    static const uint32_t ids_a[3] = {5, 20, 44}, ids_b[2] = {48, 49};
    for (uint32_t i = 0; i < 0x40; i++) W32(VPTAB + 4 * i, vpobj(i % 4, 4 + i % 3, (i & 1) ? 3 : 2, (i & 1) ? ids_a : ids_b));
    /* materials: 4 texture refs, +0x13 flags, +0x30.. patch source, +0x3C 1AEC bits, +0x68 c21 */
    for (uint32_t m = 0; m < 8; m++) {
        const uint32_t a = MAT + m * 0x80;
        for (uint32_t u = 0; u < 4; u++) W32(a + 4 * u, texd(m * 4 + u));
        W8(a + 0x13, m & 3);
        for (uint32_t w = 0; w < 12; w++) W32(a + 0x30 + 4 * w, fbits(m + 0.125f * w));
        W32(a + 0x3C, m & 1);
        W32(a + 0x68, fbits(3.0f + m));
    }
    for (uint32_t i = 0; i < 0x200; i++) W32(TEX4 + 4 * i, 0x01000000u + i);
    for (uint32_t i = 0; i < 0x200; i++) W32(LM + 4 * i, 0x02000000u + i);
}

/* mesh k: n consecutive 0x40 entries (the mask walks them) */
static uint32_t mesh(uint32_t k, uint32_t mat1, uint32_t mat2, uint32_t lm, uint32_t cnt0)
{
    const uint32_t m = MESH + k * 0x400;
    for (uint32_t j = 0; j < 4; j++) {
        const uint32_t e = m + 0x40 * j;
        W32(e, IB + k * 0x10000 + j * 0x2000);
        W16(e + 4, 0x30 + k * 4 + j); W16(e + 6, 0x10 + j);
        W16(e + 0xA, lm); W8(e + 0xE, (k + j) & 1);
        for (uint32_t l = 0; l < 4; l++) { W16(e + 0x10 + 4 * l, 0x20 * l + j * 2); W16(e + 0x12 + 4 * l, (j == 0 ? cnt0 : 0x30) + 3 * l); }
        W16(e + 0x28, mat1 + (j & 1)); W16(e + 0x2A, mat2);
        W32(e + 0x30, fbits(1.5f + k)); W32(e + 0x34, fbits(-2.0f)); W32(e + 0x38, fbits(0.75f * (j + 1)));
    }
    return m;
}

static uint32_t inst(uint32_t k, bool deferred, uint32_t e8)
{
    const uint32_t a = POOL + k * 0x100;
    for (uint32_t w = 0; w < 44; w++) W32(a + 4 * w, fbits(0.01f * w + k));
    W32(a + 0xB4, deferred ? 1 : 0);
    for (uint32_t w = 0; w < 4; w++) W32(a + 0xC0 + 4 * w, fbits(10.0f + w + k));
    W32(a + 0xD0, 0x00400000u + k * 0x100); W32(a + 0xD4, 0x00500000u + k * 0x40); W32(a + 0xD8, 0x00600000u + k * 0x80);
    W32(a + 0xDC, (k & 1 ? 0x80000000u : 0u) | (0x00300000u + k * 0x1000));
    W32(a + 0xE0, texd(50 + k));
    W16(a + 0xE8, e8); W16(a + 0xEA, k);
    W32(a + 0xF0, k == 2 ? 0x00000123u : fbits(0.5f + k)); W32(a + 0xF4, fbits(-1.25f - k));
    W32(a + 0xF8, fbits(100.0f * (k + 1)));
    return a;
}

static void recs(const std::vector<Rec>& v)
{
    for (size_t i = 0; i < v.size(); i++) {
        const uint32_t r = RECS + (uint32_t)i * 0x10;
        W16(r + 2, v[i].f << 12 | 0x123);
        W32(r + 4, v[i].mesh | v[i].lod);
        W16(r + 8, v[i].inst); W16(r + 0xA, v[i].rep);
        W32(r + 0xC, v[i].mask << 16 | v[i].sel);
    }
}

/* ------------------------------------------------------------------ shrubs / foliage (NATIVE_RE §12) */
enum : uint32_t {
    STOC = 0xB8000, TOCX = 0xBC000, TX = 0xB5000, TEX652 = 0xB6000, SMASK = 0xB7000, SREP = 0xB7100, SK = 0xB7200,
    SFPS = 0xB7400, SSRC = 0xB7800, SC25 = 0xB7A00, TOC6 = 0xD8000, T6C = 0xD1000, T3A = 0xC2000, T3B = 0xC3000,
    T3C = 0xC4000, SINST = 0xE0000,
};

/* the shrub TOC ([r2-0x6E84], NCS_MAP_SHRUB.md) on top of common(); a70: the byte [[[STOC-0x7EEC]]+0xC80] */
static void shrub_common(uint32_t emitter, uint32_t a70)
{
    common(emitter, false);
    W32(R2 - 0x6E84, STOC);
    W32(STOC - 0x7F7C, GCTXP);
    W32(STOC - 0x8000, SMASK);
    static const uint32_t masks[8] = {0x7, 0xF, 0x3, 0x1F, 0xB, 0x5, 0x1, 0xFF};
    for (uint32_t j = 0; j < 8; j++) W32(SMASK + 0x10 + 4 * j, masks[j]);
    W32(STOC - 0x7FAC, MATS);
    W32(STOC - 0x7FD4, SREP); W32(SREP + 0x50, 5); W32(SREP + 0x54, 0x40);
    W32(STOC - 0x7F20, FPTAB); W32(STOC - 0x7F18, VPTAB); W32(STOC - 0x7F1C, VACFG);
    for (uint32_t i = 0; i < 0x260; i++) W32(FPTAB + 4 * i, fpobj(i % 5, (i % 5) == 3 ? 0 : 12 + i % 3));
    W32(STOC - 0x7EFC, fbits(0.0625f));
    W32(STOC - 0x7EF4, CNT); W32(STOC - 0x7EF0, texd(31));
    W32(STOC - 0x7EEC, A70); W8(A70 + 0x10 + 0xC80, a70);
    W32(STOC - 0x7EE8, fbits(0.375f)); W32(STOC - 0x7F48, fbits(0.8125f)); W32(STOC - 0x7F04, fbits(1.0f / 256.0f));
    /* wind (006745A8): c24 / c25 words, 128 FPs (rows 6-10 patched), the patch source */
    W32(STOC - 0x7F0C, SK); for (uint32_t w = 0; w < 8; w++) W32(SK + 4 * w, fbits(7.0f + w));
    W32(STOC - 0x7F10, SFPS); for (uint32_t e = 0; e < 128; e++) W32(SFPS + 4 * e, e < 6 ? fpobj(e % 5, 12) : 0);
    W32(STOC - 0x7F14, SSRC); for (uint32_t w = 0; w < 20; w++) W32(SSRC + 4 * w, 0x11110000u + w);
    /* room check */
    W32(STOC - 0x7FE8, ROOM); W32(STOC - 0x7FE4, ROOM + 0x100); W32(STOC - 0x7FE0, ROOM + 0x10);
    /* 00652FBC table */
    W32(R2 - 0x6EA8, TOCX); W32(TOCX - 0x8000, TX); W32(TX + 0x90, TEX652);
    for (uint32_t b = 0; b < 16; b++) for (uint32_t w = 0; w < 8; w++) W32(TEX652 + b * 0x20 + 4 * w, 0x0C000000u + b * 0x100 + w * 0x11111);
    /* 0064D8F0 */
    W32(TOC3 - 0x7F34, GCTXP); W32(TOC3 - 0x7F38, T3A); W32(T3A, T3B); W8(T3B + 0xC80, 1);
    W32(TOC3 - 0x7F30, texd(61)); W32(TOC3 - 0x7F24, texd(62)); W32(TOC3 - 0x7F28, T3C); W32(T3C + 0x9BC, texd(63));
    /* 00636000 */
    W32(R2 - 0x6EE0, TOC6); W32(TOC6 - 0x7FF8, T6C); W32(T6C + 0x340, GCTX);
    W32(TOC6 - 0x7FCC, fbits(0.5f)); W32(TOC6 - 0x7FBC, fbits(1.0f)); W32(TOC6 - 0x7FC4, fbits(8.0f));
    W32(TOC6 - 0x7FA4, fbits(1.5f)); W32(TOC6 - 0x7FB4, fbits(3.0f)); W32(TOC6 - 0x7FAC, fbits(4.0f));
    block(3, true); block(4, true);
    static const uint32_t ids_a[3] = {5, 20, 44}, ids_b[2] = {48, 49};
    for (uint32_t i = 0x40; i < 0x80; i++) W32(VPTAB + 4 * i, vpobj(4 + i % 4, 4 + i % 3, (i & 1) ? 3 : 2, (i & 1) ? ids_a : ids_b));
    for (uint32_t m = 0; m < 8; m++) W32(MAT + m * 0x80 + 0x38, fbits(1.75f + 3.0f * m));   /* the 3 / 5 c24.z factor */
    for (uint32_t m = 0; m < 8; m++) W32(MAT + m * 0x80 + 0x34, fbits(-0.5f * m));
    for (uint32_t w = 0; w < 12; w++) W32(SC25 + 4 * w, fbits(20.0f + w));
}

struct SI { uint32_t mat, mat2, blend, b56, lm, t59, cnt, t4; };
static uint32_t sinst(uint32_t k, const SI& v)
{
    const uint32_t a = SINST + k * 0x100;
    W32(a + 0x40, (k & 1 ? 0x80000000u : 0u) | (0x00300000u + k * 0x1000));
    W32(a + 0x44, 0x80400000u + k * 0x100);
    W16(a + 0x48, v.cnt); W16(a + 0x4E, v.t4); W16(a + 0x50, v.mat); W16(a + 0x52, v.mat2);
    W8(a + 0x55, v.blend); W8(a + 0x56, v.b56); W8(a + 0x58, v.lm); W8(a + 0x59, v.t59);
    for (uint32_t w = 0; w < 8; w++) W32(a + 0x60 + 4 * w, fbits(0.25f * w + k));
    W16(a + 0x7C, 3 + k * 7); W16(a + 0x7E, 11 + k);
    return a;
}

struct SR { uint32_t f, inst, rep, c20, sel; float dist; };
static void srecs(const std::vector<SR>& v)
{
    for (size_t i = 0; i < v.size(); i++) {
        const uint32_t r = RECS + (uint32_t)i * 0x10;
        W16(r, i == 0 ? 0 : 0x55); W16(r + 2, v[i].f << 12 | 0x321);
        W32(r + 4, SINST + v[i].inst * 0x100);
        W16(r + 8, v[i].rep); W8(r + 0xA, v[i].c20); W8(r + 0xB, v[i].sel);
        W32(r + 0xC, fbits(v[i].dist));
    }
}

/* ------------------------------------------------------------------ output for word_oracle.py */
static std::string g_bin;
static void put32(std::string& s, uint32_t v) { s.append((const char*)&v, 4); }
static void rec_out(uint32_t t, const std::vector<uint32_t>& head, const std::string& tail)
{
    put32(g_bin, t); put32(g_bin, (uint32_t)(head.size() * 4 + tail.size()));
    for (uint32_t h : head) put32(g_bin, h);
    g_bin += tail;
}

static bool run(uint32_t k, uint32_t emitter, uint32_t bucket, uint32_t n)
{
    g_frame = k;
    ppu_context ctx;
    memset(&ctx, 0, sizeof ctx);
    ctx.gpr[1] = STACK; ctx.gpr[2] = R2; ctx.gpr[3] = RECS; ctx.gpr[4] = n; ctx.gpr[13] = 0x0E000000;
    r2nv_run(&ctx, 1, bucket, OPD, 0);
    const uint32_t put0 = R32(GCTX + 8);
    ppu_context g = ctx;
    if (emitter == 0x00670A78u) func_00670A78(&g);
    else if (emitter == 0x00671B88u) func_00671B88(&g);
    else if (emitter == 0x0066D830u) func_0066D830(&g);
    else if (emitter == 0x00668E18u) func_00668E18(&g);
    else if (emitter == 0x0066F764u) func_0066F764(&g);
    else if (emitter == 0x0066CD88u) func_0066CD88(&g);
    else if (emitter == 0x0066B024u) func_0066B024(&g);
    else if (emitter == 0x006703D0u) func_006703D0(&g);
    else if (emitter == 0x0066DD88u) func_0066DD88(&g);
    else if (emitter == 0x006688ACu) func_006688AC(&g);
    else if (emitter == 0x00675F70u) func_00675F70(&g);
    else if (emitter == 0x00679760u) func_00679760(&g);
    else if (emitter == 0x0067BB94u) func_0067BB94(&g);
    else if (emitter == 0x00677A6Cu) func_00677A6C(&g);
    else if (emitter == 0x0067B5C4u) func_0067B5C4(&g);
    else if (emitter == 0x00674D98u) func_00674D98(&g);
    else if (emitter == 0x00675228u) func_00675228(&g);
    else if (emitter == 0x006773B4u) func_006773B4(&g);
    else if (emitter == 0x0067AFC0u) func_0067AFC0(&g);
    else if (emitter == 0x0067472Cu) func_0067472C(&g);
    else if (emitter == 0x00678F18u) func_00678F18(&g);
    else if (emitter == 0x0067AA3Cu) func_0067AA3C(&g);
    else func_0066E324(&g);
    while (g_trampoline_fn) { auto f = g_trampoline_fn; g_trampoline_fn = nullptr; f(&g); }
    const uint32_t put1 = R32(GCTX + 8);
    if (put1 < put0 || put1 > FIFO_END) { fprintf(stderr, "harness: frame %u: bad put %08X\n", k, put1); return false; }
    std::string data((const char*)vm_base + put0, put1 - put0), late = data;
    /* deferred draws: the guest leaves {EA, 13} in the patch list and 13 zero words for the SPU job to fill after the
       callback; stand in for it in the late copy (a draw of its own, 181C/1820 included, as the trim patch writes) */
    uint32_t ndef = 0;
    for (uint32_t e = PLBUF; e < R32(PL + 0x18); e += 8, ndef++) {
        const uint32_t ea = R32(e), nw = R32(e + 4);
        if (nw != 13 || ea < put0 || ea + 4 * nw > put1) { fprintf(stderr, "harness: odd patch-list entry %08X %08X\n", ea, nw); return false; }
        const uint32_t w[13] = {hdr(0x181C, 2), 0x00377000u + ndef * 0x100, 0x11, hdr(0x1808, 1), 5, hdr(0x1824, 1),
                                0x0B000000u | ndef * 0x30, hdr(0x1808, 1), 0, 0x40000000u | hdr(0x0100, 3), 0, 0, 0};
        for (uint32_t i = 0; i < 13; i++) { const uint32_t be = _byteswap_ulong(w[i]); memcpy(&late[ea - put0 + 4 * i], &be, 4); }
    }
    g_bin.clear();
    const uint32_t hd[5] = {0x44463252u, 1, k, 0, 0};
    g_bin.append((const char*)hd, 20);
    rec_out(1, {2, bucket, OPD, emitter, RECS, n, put0, 1}, "");
    uint32_t nfollow = 0;
    for (uint32_t fl = 1; fl <= 2; fl++) {
        const std::string& cp = fl == 1 ? data : late;
        rec_out(4, {put0, put1, fl, bucket, 1, 0}, cp);
        auto word = [&](uint32_t a) { uint32_t v; memcpy(&v, &cp[a - put0], 4); return _byteswap_ulong(v); };
        for (uint32_t a = put0; a < put1;) {
            const uint32_t w = word(a);
            const bool call = (w & 3) == 2, jump = (w & 0xE0000003u) == 0x20000000u || (w & 3) == 1;
            if (!call && !jump) { a += 4 + 4 * ((w & 0xA0000003u) || (w & 0xFFFF0003u) == 0x00020000u ? 0 : (w >> 18) & 0x7FF); continue; }
            /* io offset == EA here (IOB+4 = 0); copy to RETURN / JUMP, as r2_fifodiff.cpp walk() */
            const uint32_t t = (w & 0xE0000003u) == 0x20000000u ? (w & 0x1FFFFFFCu) : (w & ~3u);
            std::string tw;
            for (uint32_t i = 0; i < 0x4000;) {
                const uint32_t v = R32(t + 4 * i);
                const bool ctl = (v & 0xFFFF0003u) == 0x00020000u || (v & 0xE0000003u) == 0x20000000u || (v & 3);
                const uint32_t n = ctl ? 1 : 1 + ((v >> 18) & 0x7FF);
                tw.append((const char*)vm_base + t + 4 * i, 4 * n);
                i += n;
                if (ctl && (v & 3) != 2) break;
            }
            rec_out(7, {a, t, t, fl, bucket, 1}, tw);
            nfollow += fl == 1;
            a += 4;
        }
    }
    char path[600];
    snprintf(path, sizeof path, "%s\\fifodiff_f%06u.bin", g_dir, k);
    FILE* f = fopen(path, "wb");
    if (!f) return false;
    fwrite(g_bin.data(), 1, g_bin.size(), f);
    fclose(f);
    printf("frame %u: emitter %08X bucket 0x%02X records %u -> %u FIFO words, %u follow\n", k, emitter, bucket, n,
           (put1 - put0) / 4, nfollow);
    return true;
}

/* ------------------------------------------------------------------ slice 3 (tie shadow buckets 0x45 / 0x46 / 0x47) */
/* the c20.w fade constants (K, lo, hi), the epilogue's c5 source, and per mesh the fade distance u16 +0x20 and the
   alpha-test byte +0x2D; per instance the fade offset +0xFC (interior, clamped high / low, and 0/0 through d = 0) */
static void shadow_common()
{
    W32(TOC - 0x7EF8, fbits(0.25f)); W32(TOC - 0x7F6C, fbits(0.0f)); W32(TOC - 0x7F74, fbits(1.0f));
    W32(TOC - 0x7EFC, A70 + 0x200);
    static const float fo[4] = {250.0f, 100.0f, 400.0f, 290.0f};
    for (uint32_t k = 0; k < 4; k++) W32(POOL + k * 0x100 + 0xFC, fbits(fo[k]));
}
static void shadow_mesh(uint32_t m, uint32_t alpha, uint32_t d)
{
    for (uint32_t j = 0; j < 4; j++) { W16(m + 0x40 * j + 0x20, d); W8(m + 0x40 * j + 0x2D, alpha); }
}
/* the CALL blocks' tail with depth state: POLY_OFFSET_FILL_ENABLE (0A68) = 1, DEPTH_MASK (0A70) = 1 (over the
   0x46/0x47 prologue's 0), DEPTH_TEST_ENABLE (0A74) = 1, POLYGON_OFFSET_SCALE_FACTOR (0A78) / BIAS (0A7C) non-zero */
static void bias_blocks()
{
    for (uint32_t p = 0; p < 3; p++) {
        uint32_t a = BLK + p * 0x1000 + 0x400;
        auto put = [&](uint32_t v) { W32(a, v); a += 4; };
        put(hdr(0x0A68, 1)); put(1);
        put(hdr(0x0A70, 4)); put(1); put(1); put(fbits(1.5f + p)); put(fbits(-4.0f * (p + 1)));
        put(hdr(0x1EFC, 5)); put(5 + p); for (int i = 0; i < 4; i++) put(fbits(0.25f * i + p));
        put(hdr(0x1D78, 1)); put(p);
        put(0x00020000u);   /* RETURN */
    }
}
static void k14_tables()
{
    W32(TOC - 0x7F14, K14); for (uint32_t w = 0; w < 8; w++) W32(K14 + 4 * w, fbits(7.0f + w));
    W32(TOC - 0x7F18, FPS14); for (uint32_t e = 0; e < 128; e++) W32(FPS14 + 4 * e, e < 6 ? fpobj(e % 5, 12) : 0);
    W32(TOC - 0x7F1C, SRC14); for (uint32_t w = 0; w < 20; w++) W32(SRC14 + 4 * w, 0x11110000u + w);
}

int main(int argc, char** argv)
{
    if (argc < 2) { fprintf(stderr, "usage: ncs_harness <out dir>\n"); return 2; }
    snprintf(g_dir, sizeof g_dir, "%s", argv[1]);
    vm_base = (uint8_t*)VirtualAlloc(nullptr, VM_SIZE, MEM_RESERVE, PAGE_NOACCESS);
    if (!vm_base) { fprintf(stderr, "reserve failed\n"); return 1; }
    AddVectoredExceptionHandler(1, commit_on_touch);
    bool ok = true;
    uint32_t k = 0;

    /* 0x13: plain, 1AEC on/off, two meshes + deferral, two-material (mat2 -1 / set, lightmap -1 / set), a >256-index
       mesh, rep index past rep_n, then the flags&8 handoff (phase 1 with flags&1, phase 2) */
    {
        vm_reset(); common(0x00670A78u, true);
        const uint32_t A = mesh(0, 1, 0xFFFF, 2, 0x24), B = mesh(1, 2, 0xFFFF, 0xFFFF, 0x40), C = mesh(2, 3, 0xFFFF, 3, 0x18);
        const uint32_t D = mesh(3, 4, 5, 0xFFFF, 600), E = mesh(4, 5, 6, 7, 0x60);
        inst(0, false, 0xFFFF); inst(1, true, 3); inst(2, false, 4); inst(3, false, 0xFFFF);
        recs({{0, A, 0, 0, 0, 1, 0}, {0, A, 1, 3, 1, 2, 0}, {0, B, 1, 1, 2, 6, 1}, {2, C, 0, 2, 5, 4, 0},
              {2, D, 2, 0, 3, 0x11, 0}, {2, E, 0, 3, 1, 0x13, 2}, {3, E, 1, 2, 0, 0x0A, 0},
              {0xB, D, 0, 0, 0, 1, 0}, {0xB, E, 1, 2, 1, 2, 1}, {0xA, A, 0, 3, 2, 3, 0},
              {0xC, B, 0, 1, 3, 0, 0}, {0xD, E, 2, 0, 0, 1, 1}, {0xF, D, 0, 2, 9, 2, 0}});
        ok &= run(k++, 0x00670A78u, 0x13, 13);
    }
    /* 0x13 starting directly in the handoff */
    {
        vm_reset(); common(0x00670A78u, false);
        const uint32_t A = mesh(0, 1, 2, 4, 0x24), B = mesh(1, 2, 3, 0xFFFF, 0x140);
        inst(0, false, 0xFFFF); inst(1, false, 2);
        recs({{0x8, A, 0, 0, 0, 1, 1}, {0x9, B, 1, 1, 1, 0, 0}, {0x9, B, 0, 0, 2, 0, 0}, {0xE, A, 0, 1, 0, 0, 1}});
        ok &= run(k++, 0x00670A78u, 0x13, 4);
    }
    /* 0x14: mat2 -1 (sel & 0x1F, packets 0-7) and set (packets 8+), FP fallback (sel & ~0x10), deferral */
    {
        vm_reset(); common(0x0066E324u, true);
        W32(TOC - 0x7F14, K14); for (uint32_t w = 0; w < 8; w++) W32(K14 + 4 * w, fbits(7.0f + w));
        W32(TOC - 0x7F18, FPS14); for (uint32_t e = 0; e < 128; e++) W32(FPS14 + 4 * e, e < 6 ? fpobj(e % 5, 12) : 0);
        W32(TOC - 0x7F1C, SRC14); for (uint32_t w = 0; w < 20; w++) W32(SRC14 + 4 * w, 0x11110000u + w);
        for (uint32_t i = 0x6DC / 4; i < 0x6DC / 4 + 0x80; i++) if ((i - 0x6DC / 4) & 0x10) W32(FPTAB + 4 * i, (i & 1) ? 0 : fpobj(4, 13));
        const uint32_t A = mesh(0, 1, 0xFFFF, 2, 0x24), B = mesh(1, 2, 3, 0xFFFF, 0x80), C = mesh(2, 4, 5, 6, 0x110);
        inst(0, false, 0xFFFF); inst(1, true, 3); inst(2, false, 4);
        recs({{0, A, 0, 0, 0, 0x11, 0}, {0, A, 1, 2, 1, 0x05, 1}, {0, B, 0, 1, 2, 0x13, 0}, {0, B, 1, 0, 3, 0x0A, 1},
              {0, C, 0, 2, 7, 0x1F, 0}, {0, C, 2, 1, 0, 0x02, 0}});
        ok &= run(k++, 0x0066E324u, 0x14, 6);
    }
    /* 0x45: depth-only records (183C / 1834 changes, deferral), the one-way alpha switch mid-run (tex 0 per material,
       again after a non-alpha record), masks walking 2-3 meshes */
    {
        vm_reset(); common(0x00668E18u, true);
        const uint32_t A = mesh(0, 1, 0xFFFF, 2, 0x24), B = mesh(1, 2, 0xFFFF, 0xFFFF, 0x40), C = mesh(2, 3, 0xFFFF, 3, 0x18);
        const uint32_t D = mesh(3, 0, 0xFFFF, 0xFFFF, 600);
        shadow_mesh(A, 0, 300); shadow_mesh(B, 0, 300); shadow_mesh(C, 1, 300); shadow_mesh(D, 2, 300);
        inst(0, false, 0xFFFF); inst(1, true, 3); inst(2, false, 4); inst(3, false, 0xFFFF);
        shadow_common();
        recs({{0, A, 0, 0, 0, 1, 0}, {0, B, 1, 1, 1, 2, 1}, {0, A, 2, 3, 2, 3, 0}, {0, C, 0, 2, 3, 4, 2},
              {0, C, 1, 0, 0, 5, 0}, {0, D, 0, 1, 1, 6, 1}, {0, A, 0, 3, 2, 7, 3}, {0, D, 1, 1, 0, 0, 0}});
        ok &= run(k++, 0x00668E18u, 0x45, 8);
    }
    /* 0x45 switching on its first record */
    {
        vm_reset(); common(0x00668E18u, false);
        const uint32_t A = mesh(0, 2, 0xFFFF, 2, 0x24), B = mesh(1, 5, 0xFFFF, 0xFFFF, 0x140);
        shadow_mesh(A, 1, 300); shadow_mesh(B, 0, 300);
        inst(0, false, 0xFFFF); inst(1, false, 2);
        shadow_common();
        recs({{0, A, 0, 0, 0, 1, 1}, {0, B, 1, 1, 1, 0, 0}, {0, B, 0, 0, 2, 0, 0}});
        ok &= run(k++, 0x00668E18u, 0x45, 3);
    }
    /* 0x47: mat2 -1 / set, FP fallback (sel & ~0x10), fade interior / clamped / 0/0, alpha on / off, deferral */
    {
        vm_reset(); common(0x0066CD88u, true);
        k14_tables();
        for (uint32_t i = 0x6DC / 4; i < 0x6DC / 4 + 0x80; i++) if ((i - 0x6DC / 4) & 0x10) W32(FPTAB + 4 * i, (i & 1) ? 0 : fpobj(4, 13));
        const uint32_t A = mesh(0, 1, 0xFFFF, 2, 0x24), B = mesh(1, 2, 3, 0xFFFF, 0x80), C = mesh(2, 4, 5, 6, 0x110);
        shadow_mesh(A, 0, 300); shadow_mesh(B, 1, 0); shadow_mesh(C, 3, 333);
        inst(0, false, 0xFFFF); inst(1, true, 3); inst(2, false, 4); inst(3, false, 1);
        shadow_common();
        recs({{0, A, 0, 0, 0, 0x11, 0}, {0, A, 1, 2, 1, 0x05, 1}, {0, B, 0, 1, 2, 0x13, 0}, {0, B, 1, 0, 3, 0x0A, 1},
              {0, C, 0, 2, 7, 0x1F, 0}, {0, C, 2, 3, 0, 0x02, 0}, {0, A, 0, 3, 1, 0x16, 2}, {0, A, 1, 1, 2, 0x07, 0}});
        ok &= run(k++, 0x0066CD88u, 0x47, 8);
    }
    /* 0x46: !(flags&2) (0066F3A4 param_4 1) and flags&2 (006692E8 param_5 1, mat2 -1 / set), flag changes, then the
       flags&8 handoff 0066E7E4: phase 1 (flags 8 / 9 / 0xB / 0xA, mat2 changes) and phase 2 (flags 0xC / 0xE) */
    {
        vm_reset(); common(0x0066F764u, true);
        const uint32_t A = mesh(0, 1, 0xFFFF, 2, 0x24), B = mesh(1, 2, 0xFFFF, 0xFFFF, 0x40), C = mesh(2, 3, 0xFFFF, 3, 0x18);
        const uint32_t D = mesh(3, 4, 5, 0xFFFF, 600), E = mesh(4, 5, 6, 7, 0x60);
        shadow_mesh(A, 0, 300); shadow_mesh(B, 1, 0); shadow_mesh(C, 2, 333); shadow_mesh(D, 0, 1000); shadow_mesh(E, 1, 300);
        inst(0, false, 0xFFFF); inst(1, true, 3); inst(2, false, 4); inst(3, false, 0xFFFF);
        shadow_common();
        recs({{0, A, 0, 0, 0, 1, 0}, {0, A, 1, 3, 1, 2, 0}, {0, B, 1, 1, 2, 6, 1}, {2, C, 0, 2, 5, 4, 0},
              {2, D, 2, 0, 3, 0x11, 0}, {2, E, 0, 3, 1, 0x13, 2}, {3, E, 1, 2, 0, 0x0A, 0}, {0, C, 0, 1, 0, 0x1E, 0},
              {0x8, D, 0, 0, 0, 1, 0}, {0x9, E, 1, 2, 1, 2, 1}, {0x9, D, 0, 3, 1, 2, 0}, {0xB, D, 0, 1, 2, 3, 0},
              {0xA, A, 0, 3, 2, 3, 0}, {0xC, B, 0, 1, 3, 0, 0}, {0xC, C, 1, 2, 3, 0, 1}, {0xE, E, 2, 0, 0, 1, 1},
              {0xF, D, 0, 2, 9, 2, 0}});
        ok &= run(k++, 0x0066F764u, 0x46, 17);
    }
    /* 0x46 starting directly in the handoff phase 2 */
    {
        vm_reset(); common(0x0066F764u, false);
        const uint32_t A = mesh(0, 1, 2, 4, 0x24), B = mesh(1, 2, 3, 0xFFFF, 0x140);
        shadow_mesh(A, 1, 300); shadow_mesh(B, 0, 300);
        inst(0, false, 0xFFFF); inst(1, false, 2);
        shadow_common();
        recs({{0xC, A, 0, 0, 0, 1, 1}, {0xE, B, 1, 1, 1, 0, 0}, {0xE, B, 0, 0, 2, 0, 0}, {0xC, A, 0, 1, 0, 0, 1}});
        ok &= run(k++, 0x0066F764u, 0x46, 4);
    }
    /* Q37: depth bias on the shadow casters. The CALL blocks enable POLY_OFFSET_FILL (0A68) and set non-zero
       0A70..0A7C (depth mask / test / offset scale / bias) after the 0x47 / 0x46 prologue's 0A70 = 0 */
    {
        vm_reset(); common(0x0066CD88u, false);
        bias_blocks(); k14_tables();
        const uint32_t A = mesh(0, 1, 0xFFFF, 2, 0x24), B = mesh(1, 2, 3, 0xFFFF, 0x80);
        shadow_mesh(A, 0, 300); shadow_mesh(B, 1, 333);
        inst(0, false, 0xFFFF); inst(1, true, 3); inst(2, false, 4);
        shadow_common();
        recs({{0, A, 0, 0, 0, 0x11, 0}, {0, B, 1, 2, 1, 0x05, 1}, {0, A, 1, 1, 2, 0x13, 0}, {0, B, 0, 0, 3, 0x0A, 1}});
        ok &= run(k++, 0x0066CD88u, 0x47, 4);
    }
    {
        vm_reset(); common(0x0066F764u, false);
        bias_blocks();
        const uint32_t A = mesh(0, 1, 0xFFFF, 2, 0x24), B = mesh(1, 2, 0xFFFF, 0xFFFF, 0x40), C = mesh(2, 3, 4, 0xFFFF, 0x60);
        shadow_mesh(A, 0, 300); shadow_mesh(B, 1, 0); shadow_mesh(C, 2, 333);
        inst(0, false, 0xFFFF); inst(1, true, 3); inst(2, false, 4);
        shadow_common();
        recs({{0, A, 0, 0, 0, 1, 0}, {2, B, 1, 1, 2, 0x11, 0}, {2, C, 0, 2, 1, 0x13, 1}, {0x9, C, 1, 0, 1, 2, 0},
              {0xC, A, 0, 1, 3, 0, 1}});
        ok &= run(k++, 0x0066F764u, 0x46, 5);
    }
    k = 10;   /* frames 3-9: the shadow buckets (wip/r2-native-s3-shadow) */
    /* 0x34: alpha-test 0x13 (FP +0x80, 006692E8 with mat2 -1), then the 00671000 handoff: phase 1 with flags&1
       (tex 8/10 from mat2), phase 2 with a flags&1-only change (no re-setup: tracker is flags&0xE) */
    {
        vm_reset(); common(0x00671B88u, true);
        const uint32_t A = mesh(0, 1, 0xFFFF, 2, 0x24), B = mesh(1, 2, 3, 0xFFFF, 0x40), C = mesh(2, 3, 4, 5, 0x18);
        const uint32_t D = mesh(3, 4, 5, 0xFFFF, 600);
        inst(0, false, 0xFFFF); inst(1, true, 3); inst(2, false, 4); inst(3, false, 0xFFFF);
        recs({{0, A, 0, 0, 0, 1, 0}, {0, B, 1, 1, 2, 6, 1}, {2, C, 0, 2, 5, 4, 0}, {3, D, 2, 3, 3, 0x11, 0},
              {0xB, C, 0, 0, 0, 1, 0}, {0xB, D, 1, 2, 1, 2, 1}, {0xA, B, 0, 3, 2, 3, 0},
              {0xC, B, 0, 1, 3, 0, 0}, {0xD, C, 2, 0, 0, 1, 1}, {0xE, D, 0, 2, 9, 2, 0}, {0xF, C, 1, 3, 1, 0, 0}});
        ok &= run(k++, 0x00671B88u, 0x34, 11);
    }
    /* 0x34 starting in the handoff, phase 2 straight away */
    {
        vm_reset(); common(0x00671B88u, false);
        const uint32_t A = mesh(0, 1, 2, 4, 0x24), B = mesh(1, 2, 3, 0xFFFF, 0x140);
        inst(0, false, 0xFFFF); inst(1, false, 2);
        recs({{0xC, A, 0, 0, 0, 1, 1}, {0xD, B, 1, 1, 1, 0, 0}, {0xE, B, 0, 0, 2, 0, 0}, {0xF, A, 0, 1, 0, 0, 1}});
        ok &= run(k++, 0x00671B88u, 0x34, 4);
    }
    /* 0x35: alpha-test 0x14 (formats once, sel & 0x1F always, FP +0x80 with fallback, 006686E0 for every record) */
    {
        vm_reset(); common(0x0066D830u, true);
        W32(TOC - 0x7F14, K14); for (uint32_t w = 0; w < 8; w++) W32(K14 + 4 * w, fbits(7.0f + w));
        W32(TOC - 0x7F18, FPS14); for (uint32_t e = 0; e < 128; e++) W32(FPS14 + 4 * e, e < 6 ? fpobj(e % 5, 12) : 0);
        W32(TOC - 0x7F1C, SRC14); for (uint32_t w = 0; w < 20; w++) W32(SRC14 + 4 * w, 0x11110000u + w);
        for (uint32_t i = 0x75C / 4; i < 0x75C / 4 + 0x80; i++) if ((i - 0x75C / 4) & 0x10) W32(FPTAB + 4 * i, (i & 1) ? 0 : fpobj(4, 13));
        const uint32_t A = mesh(0, 1, 0xFFFF, 2, 0x24), B = mesh(1, 2, 3, 0xFFFF, 0x80), C = mesh(2, 4, 5, 6, 0x110);
        inst(0, false, 0xFFFF); inst(1, true, 3); inst(2, false, 4);
        recs({{0, A, 0, 0, 0, 0x11, 0}, {0, A, 1, 2, 1, 0x05, 1}, {0, B, 0, 1, 2, 0x13, 0}, {0, B, 1, 0, 3, 0x1A, 1},
              {0, C, 0, 2, 7, 0x1F, 0}, {0, C, 2, 1, 0, 0x02, 0}});
        ok &= run(k++, 0x0066D830u, 0x35, 6);
    }
#include "ncs_harness_ties.inc"   /* native-re2: tie buckets 2/4 (+ 0x22/0x23/0x27), frames 40+ */
    k = 300;   /* frames 300-399: shrubs (wip/r2-native-shrub) */
    /* shrubs (§12): instances shared by the scenarios */
    auto sh_insts = [] {
        sinst(0, {1, 0xFFFF, 0, 2, 3, 2, 0x24, 1});
        sinst(1, {2, 3, 2, 0, 0xFF, 5, 0x140, 2});
        sinst(2, {2, 4, 0, 3, 7, 0, 0, 3});
        sinst(3, {0, 0xFFFF, 4, 1, 1, 9, 600, 0});
        sinst(4, {5, 6, 1, 2, 0xFF, 1, 0x18, 4});
        sinst(5, {5, 2, 2, 2, 4, 3, 0x100, 5});
        sinst(6, {5, 0xFFFF, 0, 0, 2, 4, 0x30, 6});
    };
    /* 3 / 5 pre-pass: f changes (f&8 tex0, f&2 / f&4 skips, f&1 lightmap + mat2 tex 9 / 11), rep in / out of range */
    {
        vm_reset(); shrub_common(0x00675F70u, 1); sh_insts();
        srecs({{0, 0, 1, 0, 0, 0}, {0, 0, 7, 0, 0, 0}, {1, 1, 2, 0, 0, 0}, {9, 2, 0, 0, 0, 0}, {9, 4, 4, 0, 0, 0},
               {6, 3, 3, 0, 0, 0}, {0xF, 5, 0, 0, 0, 0}, {0xF, 1, 2, 0, 0, 0}, {3, 1, 6, 0, 0, 0}});
        W32(RECS + 0xC, SC25);
        ok &= run(k++, 0x00675F70u, 3, 9);
    }
    /* 3 / 5 gate off (byte 0): no draws */
    {
        vm_reset(); shrub_common(0x00675F70u, 0); sh_insts();
        srecs({{0, 0, 1, 0, 0, 0}, {1, 1, 2, 0, 0, 0}});
        W32(RECS + 0xC, SC25);
        ok &= run(k++, 0x00675F70u, 5, 2);
    }
    /* 0x11: f&2 off / on, mat2 none / set, sel&6, then the f&8 handoff (phase 1 f&2 / f&1, phase 2 after f&4) */
    {
        vm_reset(); shrub_common(0x00679760u, 0); sh_insts();
        srecs({{0, 0, 1, 0, 0x01, 0}, {0, 2, 2, 0, 0x06, 0}, {2, 0, 0, 0, 0x13, 0}, {3, 1, 4, 0, 0x0A, 0},
               {2, 4, 9, 0, 0x02, 0}, {2, 5, 3, 0, 0x1C, 0}, {1, 3, 1, 0, 0x05, 0},
               {8, 0, 0, 0, 1, 0}, {0xA, 1, 1, 0, 2, 0}, {0xB, 5, 2, 0, 3, 0}, {0xB, 4, 0, 0, 0, 0},
               {0xC, 6, 3, 0, 0, 0}, {0xE, 1, 1, 0, 1, 0}, {0xF, 5, 0, 0, 0, 0}, {0xF, 4, 7, 0, 2, 0}, {0xD, 0, 2, 0, 0, 0}});
        ok &= run(k++, 0x00679760u, 0x11, 16);
    }
    /* 0x11 starting in the handoff, phase 2 straight away; a70 byte set */
    {
        vm_reset(); shrub_common(0x00679760u, 1); sh_insts();
        srecs({{0xC, 0, 0, 0, 1, 0}, {0xF, 1, 1, 0, 0, 0}, {0xF, 5, 2, 0, 0, 0}, {0xE, 2, 0, 0, 0, 0}});
        ok &= run(k++, 0x00679760u, 0x11, 4);
    }
    /* 0x12: mat2 none (packets 0-7) / set (sel & 0xEF, packets 8+), wind */
    {
        vm_reset(); shrub_common(0x0067BB94u, 0); sh_insts();
        srecs({{0, 0, 1, 0, 0x11, 0}, {0, 0, 2, 0, 0x05, 0}, {0, 1, 0, 0, 0x13, 0}, {0, 4, 3, 0, 0x0A, 0},
               {0, 3, 7, 0, 0x1F, 0}, {0, 5, 0, 0, 0x02, 0}, {0, 5, 1, 0, 0x02, 0}});
        ok &= run(k++, 0x0067BB94u, 0x12, 7);
    }
    /* 0x20 / 0x21: blend 2 / other, c20 byte 0 / set / 0 / 0, distance below / inside / above the clamp */
    for (uint32_t e : {0x00677A6Cu, 0x0067B5C4u}) {
        vm_reset(); shrub_common(e, 0); sh_insts();
        srecs({{0, 0, 1, 0, 0x01, 0.5f}, {0, 1, 2, 0x40, 0x06, 6.0f}, {2, 4, 0, 0x80, 0x13, 40.0f}, {2, 5, 3, 0, 0x0A, 9.0f},
               {2, 3, 4, 0, 0x02, 3.0f}, {0, 2, 1, 0x10, 0x1C, 12.0f}, {3, 0, 2, 0, 0x05, 1.0f}});
        ok &= run(k++, e, e == 0x00677A6Cu ? 0x20 : 0x21, 7);
    }
    /* 0x26 */
    {
        vm_reset(); shrub_common(0x00674D98u, 0); sh_insts();
        srecs({{0, 0, 1, 0, 0, 0.5f}, {0, 0, 2, 0x40, 0, 6.0f}, {0, 1, 0, 0x80, 0, 40.0f}, {0, 3, 3, 0, 0, 9.0f},
               {0, 3, 4, 0, 0, 3.0f}, {0, 2, 1, 0x10, 0, 12.0f}});
        ok &= run(k++, 0x00674D98u, 0x26, 6);
    }
    /* 0x2E: first record's u16 +0 == 0xE (VP +4), then != 0xE */
    for (uint32_t first : {0xEu, 0x5u}) {
        vm_reset(); shrub_common(0x00675228u, 0); sh_insts();
        srecs({{0, 0, 1, 0, 0, 0}, {0, 0, 2, 0, 0, 0}, {0, 1, 7, 0, 0, 0}, {0, 3, 3, 0, 0, 0}, {0, 2, 4, 0, 0, 0}});
        W16(RECS, first);
        ok &= run(k++, 0x00675228u, 0x2E, 5);
    }
    /* 0x32 / 0x33: blend 4 / other, f&2 on / off */
    for (uint32_t e : {0x006773B4u, 0x0067AFC0u}) {
        vm_reset(); shrub_common(e, 0); sh_insts();
        srecs({{0, 3, 1, 0, 0x01, 0}, {0, 0, 2, 0, 0x06, 0}, {2, 3, 0, 0, 0x13, 0}, {2, 5, 3, 0, 0x0A, 0},
               {2, 1, 4, 0, 0x02, 0}, {0, 3, 1, 0, 0x1C, 0}});
        ok &= run(k++, e, e == 0x006773B4u ? 0x32 : 0x33, 6);
    }
    /* 0x42: first records blend 0, then the first nonzero switches the setup; 183C changes */
    {
        vm_reset(); shrub_common(0x0067472Cu, 0); sh_insts();
        srecs({{0, 0, 1, 0, 0, 0}, {0, 2, 2, 0, 0, 0}, {0, 3, 0, 0, 0, 0}, {0, 1, 3, 0, 0, 0}, {0, 4, 4, 0, 0, 0},
               {0, 0, 9, 0, 0, 0}, {0, 5, 1, 0, 0, 0}});
        ok &= run(k++, 0x0067472Cu, 0x42, 7);
    }
    /* 0x43 / 0x44: f&2 on / off, mat2 none / set, c20 from the byte */
    for (uint32_t e : {0x00678F18u, 0x0067AA3Cu}) {
        vm_reset(); shrub_common(e, 0); sh_insts();
        srecs({{0, 0, 1, 0, 0x01, 0}, {0, 2, 2, 0x40, 0x06, 0}, {2, 0, 0, 0x80, 0x13, 0}, {3, 1, 4, 0xFF, 0x0A, 0},
               {2, 4, 9, 0, 0x02, 0}, {2, 5, 3, 0x20, 0x1C, 0}, {1, 3, 1, 0, 0x05, 0}});
        ok &= run(k++, e, e == 0x00678F18u ? 0x43 : 0x44, 7);
    }
    printf("records handed to the RSX side: %u; harness faults: %d\n", g_nrec, g_bad);
    return ok && !g_bad ? 0 : 1;
}
