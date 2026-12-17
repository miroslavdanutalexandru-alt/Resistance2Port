// Resistance 2: community RPCS3 patches (patch.yml), ported as guest-memory
// data patches applied once at boot, after the EBOOT is loaded and before the
// game's entry runs -- the moment RPCS3 applies them.
//
// Only the EU/NA disc EBOOT 1.00 (BCES00226 / BCUS98120, PPU hash
// 08da3b601b335c5b09e6425b27fe00eacdad6e78) is supported. Every write checks
// the original value first and is skipped (logged) on a mismatch, so another
// EBOOT never gets patched at the wrong place.
//
// Code patches (instruction nops) cannot be byte-patched: the PPU code is
// recompiled. Those live as hooks in tools/hooks/r2.json (see README,
// "RPCS3 patches").
//
//   R2_PATCH_FPS_FLOORS  "Unlock FPS" (Whatcookie) frame-time floors. Always
//                        on when R2_FPS != 30 (the limiter hook depends on
//                        them); =1 also applies them at 30 fps.
//   R2_PATCH_FOV=1       "Extended FOV" (illusion), off by default.
//                        R2_PATCH_FOV_VALUE=<float> overrides the 0.7 (and,
//                        set alone, turns the patch on: the launcher's and the
//                        in-game PC menu's Field of view).
//   R2_PATCH_TIMING_FRAMECOUNT  30 Hz frame-count constants scaled to the
//                        frame rate (hooks in r2.json); on by default.
//   R2_MOVE_START_FIX    walk-start step above 60 fps (hook in r2.json,
//                        r2_movestart.h); on by default, =0 = the game's.
//
// Graphics quality (all off by default, see README "Graphics enhancements"):
//   R2_PATCH_FULLRES=1      no dynamic resolution: the scene stays at the
//                           game's native 1280x704 (never drops to 1152x640).
//   R2_PATCH_NO_LOADSHED    no GPU-time load shedding at all (resolution,
//                           LOD distance x0.75, effect budgets). Default on
//                           (host GPU times tripped the PS3 budget: viewport
//                           drops inside the DLSS input, LOD pops); =0 = game.
//   R2_PATCH_LOD_SCALE=<x>  LOD distance multiplier 1.0..4.0 (hook in r2.json).
//   R2_GOVERNOR_MS=<ms>|off CPU-time detail cut threshold (game: 36.6 ms).
//   R2_FOV_SAFE=0           old FOV patch (constant poke, misaligned shadows);
//                           default: FOV widened on the scene camera only.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "ps3emu/ps3types.h"
#include "ppu_recomp.h"
#include "r2_movestart.h"
#include "r2_physstep.h"

extern "C" double r2_fps_target(void);   /* stubs.cpp: 30 = the game's own limiter */
extern "C" double r2_lod_scale(void);
static bool r2_fov_boot(float k);   /* R2_FOV_SAFE, below */

namespace {

/* -1 unset, 0 off, 1 on */
int env_flag(const char* name)
{
    const char* e = getenv(name);
    if (!e || !*e) return -1;
    if (*e == '0' || !_stricmp(e, "off") || !_stricmp(e, "false") || !_stricmp(e, "no")) return 0;
    return 1;
}

uint32_t f2u(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
float u2f(uint32_t u) { float f; memcpy(&f, &u, 4); return f; }

/* Write `val` at `ea` if it still holds `orig`. */
bool poke32(const char* patch, uint32_t ea, uint32_t orig, uint32_t val)
{
    const uint32_t cur = vm_read32(ea);
    if (cur == val) return true;
    if (cur != orig) {
        fprintf(stderr, "[patch] %s: 0x%08X holds %08X, expected %08X -- skipped (not EBOOT 1.00?)\n",
                patch, ea, cur, orig);
        return false;
    }
    vm_write32(ea, val);
    return true;
}

} // namespace

extern "C" void r2_patches_apply(void)
{
    /* Unlock FPS (Whatcookie), PPU-08da3b60...:
     *   bef32 0x00D529D8 0.0001   1/30: the clock's initial minimum frame time
     *                             (func_002C8268 copies it to clock+0x4)
     *   bef32 0x00D69EB8 0.0001   1/75: lower clamp of that minimum
     *                             (func_006BFB08 / func_006BFCA0)
     *   be32  0x00635D7C/88 nop   the limiter's wait: the r2_frame_period hook
     *                             in func_00635D28 (tools/hooks/r2.json).
     * The floors used to be written on the first limiter call; writing them
     * here guarantees the clock's minimum is never initialised from 1/30. */
    {
        if (r2_fps_target() != 30.0 || env_flag("R2_PATCH_FPS_FLOORS") == 1) {
            const uint32_t w = f2u(0.0001f);
            const bool a = poke32("fps_floors", 0x00D529D8u, 0x3D088889u, w);
            const bool b = poke32("fps_floors", 0x00D69EB8u, 0x3C5A740Eu, w);
            fprintf(stderr, "[patch] Unlock FPS frame-time floors: %s\n", a && b ? "on" : "partial");
        }
        if (r2_fps_target() != 30.0)
            fprintf(stderr, "[patch] walk-start fix (R2_MOVE_START_FIX): %s\n", env_flag("R2_MOVE_START_FIX") != 0 ? "on" : "off");
    }

    /* Extended FOV (illusion), PPU-08da3b60...: bef32 0x00DE67E4 0.7.
     * The constant term (1.0) of the tangent approximation in func_00788068,
     * shared by the camera and shadow projections; RPCS3's note: "Breaks
     * shadows, causing them to be misaligned as well as making them jump
     * around when the player moves." */
    const char* fov_value = getenv("R2_PATCH_FOV_VALUE");
    if (env_flag("R2_PATCH_FOV") == 1 || (fov_value && *fov_value && env_flag("R2_PATCH_FOV") != 0)) {
        float v = 0.7f;
        if (const char* e = fov_value) {
            const float x = (float)atof(e);
            if (x >= 0.3f && x <= 1.0f) v = x;
            else fprintf(stderr, "[patch] R2_PATCH_FOV_VALUE=%s out of range 0.3..1.0, using 0.7\n", e);
        }
        if (r2_fov_boot(v)) {}
        else if (poke32("fov", 0x00DE67E4u, 0x3F800000u, f2u(v)))
            fprintf(stderr, "[patch] Extended FOV: on (%.3f)\n", u2f(vm_read32(0x00DE67E4u)));
    }

    /* Dynamic resolution. The scene render targets are 1280x704 (the
     * display config built in func_002C76D8). Each frame, the GPU-time
     * governor func_002C3780 measures the previous frame's RSX time (report
     * timestamps, func_0064BAB0 -> 0x012CF9B0+0xF10) and, when over budget
     * (or when the byte at 0x00DFA000 is > 1, a mode setting), renders that frame at
     * 1152x640 inside the same targets (0x012CEA18 = {w, h}, then restores
     * it); the final pass stretches the 1152x640 viewport to the display.
     * The word at 0x00DF7FDC gates the resolution drop; the game's own debug
     * switch "-no_dynares" (argument parser func_002EB404) clears it, and
     * nothing else reads it. Clearing it keeps every frame at 1280x704; no
     * buffer is resized, so nothing can be cut off. */
    const int noshed = env_flag("R2_PATCH_NO_LOADSHED") != 0 ? 1 : 0;   /* default on; =0 restores the governor */
    const int fullres = env_flag("R2_PATCH_FULLRES");
    if (fullres == 1 || noshed == 1) {
        if (poke32("fullres", 0x00DF7FDCu, 1u, 0u))
            fprintf(stderr, "[patch] native resolution (no dynamic resolution, 1280x704): on\n");
    } else {
        fprintf(stderr, "[patch] native resolution (R2_PATCH_FULLRES): off\n");
    }

    /* GPU-time load shedding, same governor: budget = (0x012CEA18+0x20) *
     * 2000.0; above 1.125x / 1.33x / 2x budget the frame also gets LOD
     * distances x0.75 (0x00FC3954+0x48, see r2_lod_scale), effect budget
     * scales x0.5/x0.25/x0.05 and the resolution drop. The 2000.0 constant
     * (pool 0x00D5A510-0x7F0C) is read only by func_002C3780; making it huge
     * means no frame ever counts as over budget. The CPU-time path
     * (0.0366 s) is left alone (R2_GOVERNOR_MS, below). Implies R2_PATCH_FULLRES. */
    if (noshed == 1) {
        if (poke32("no_loadshed", 0x00D52604u, f2u(2000.0f), f2u(1.0e20f)))
            fprintf(stderr, "[patch] no GPU load shedding: on\n");
    } else {
        fprintf(stderr, "[patch] no GPU load shedding (R2_PATCH_NO_LOADSHED=0): off (game governor)\n");
    }

    /* CPU-time detail cut, same governor (func_002C3780, 0x002C3B58..): the
     * previous frame's CPU time (ticks * k) above 0.0366 s (bef32 0x00D525F0,
     * pool -0x7F20) sets bit 0x8 of the flags word at [pool-0x7FF0]+0x44,
     * which cuts detail; it is cleared again below 0.03 s (0x00D525F8,
     * -0x7F18). Both constants are read only there (checked over every
     * function that loads this pool). R2_GOVERNOR_MS=<ms> (opt-in, 20..200)
     * moves the threshold; the clear level keeps the game's 0.03/0.0366 ratio.
     * R2_GOVERNOR_MS=off never cuts; =orig keeps the game's 36.6 ms. Unset =
     * off (Alex 2026-12-08): on PC the cut only fires on transient spikes and
     * makes dynamic lights (med bay caustics) flicker on and off. */
    const char* g = getenv("R2_GOVERNOR_MS");
    if (!g || !*g) g = "off";
    if (!_stricmp(g, "orig")) {
        fprintf(stderr, "[patch] CPU-time detail governor: game (36.6 ms)\n");
    } else {
        const bool off = !_stricmp(g, "off") || !strcmp(g, "0");
        const double ms = off ? 0.0 : atof(g);
        if (!off && (ms < 20.0 || ms > 200.0)) {
            fprintf(stderr, "[patch] R2_GOVERNOR_MS=%s out of range 20..200 (or off), CPU governor left at 36.6 ms\n", g);
        } else {
            const float on_s  = off ? 1.0e20f : (float)(ms / 1000.0);
            const float clr_s = off ? 1.0e20f : (float)(ms / 1000.0 * (0.03 / 0.0366));
            if (poke32("governor_ms", 0x00D525F0u, 0x3D15E9E2u, f2u(on_s)) &&
                poke32("governor_ms", 0x00D525F8u, 0x3CF5C28Fu, f2u(clr_s)))
                fprintf(stderr, off ? "[patch] CPU-time detail governor: off\n"
                                    : "[patch] CPU-time detail governor: cut above %.1f ms, restore below %.1f ms\n",
                        ms, ms * (0.03 / 0.0366));
        }
    }

    const double lod = r2_lod_scale();
    if (lod != 1.0) fprintf(stderr, "[patch] LOD distance scale: %.2f\n", lod);
    else            fprintf(stderr, "[patch] LOD distance scale (R2_PATCH_LOD_SCALE): off\n");
}

/* R2_PATCH_LOD_SCALE=<1.0..4.0>, default 1.0 (off).
 *
 * func_001721C8 (the frame renderer) computes the LOD projection scale as
 * func_00652A60(view width, fov) * (0x00FC3954+0x48) and hands it to
 * func_00652F40 (its only caller), which rebuilds every LOD class's
 * transition/fade distances as authored distance * scale. The game itself
 * trims the multiplier to 0.75 on over-budget frames, so it is a designed
 * tuning knob; values above 1 push LOD switches and fade-outs further out.
 * The hook in tools/hooks/r2.json multiplies that product here. */
extern "C" double r2_lod_scale(void)
{
    static double s = -1.0;
    if (s < 0.0) {
        s = 1.0;
        if (const char* e = getenv("R2_PATCH_LOD_SCALE")) {
            const double x = atof(e);
            if (x >= 1.0 && x <= 4.0) s = x;
            else if (*e && x != 0.0)
                fprintf(stderr, "[patch] R2_PATCH_LOD_SCALE=%s out of range 1.0..4.0, using 1.0\n", e);
        }
    }
    return s;
}

/* R2_PATCH_TIMING_FRAMECOUNT (default on): frame counts authored for 30 Hz.
 *
 * The game clock (0x012F7308) counts frames at +0xD0 (func_006BFD50, +1 per
 * unpaused frame). A few systems use it as a 30 Hz tick, so above 30 fps
 * they run early or more often. Hooks in tools/hooks/r2.json pass those
 * constants through here, scaled by fps/30:
 *   func_0017F8EC  deadline = frame + 150         (+0x40, 5 s at 30 fps)
 *   func_005140A8  frame % 30 == phase            (once a second)
 *   func_0052BE60  frame % 60 == phase            (every 2 s, radius query)
 *   func_0057CDEC  (frame + id) % 60 == 0         (every 2 s)
 *   func_00599620  frame % 60 == phase            (every 2 s, radius query)
 * A larger modulus still hits each phase once per period, so the stagger
 * holds. At 30 fps the constants are unchanged. With R2_FPS=uncapped the
 * scale follows the real frame time (clock timer 0, +0x14), smoothed and
 * quantised to 1/4 so the modulus doesn't change every frame. */
extern "C" uint32_t r2_timing_frames(uint32_t n, uint32_t maxv)
{
    static int on = -1;
    static double fixed = 0.0;
    if (on < 0) {
        on = env_flag("R2_PATCH_TIMING_FRAMECOUNT") != 0;
        const double t = r2_fps_target();
        fixed = t > 0.0 ? t / 30.0 : 0.0;
        fprintf(stderr, "[patch] timing frame counts: %s (%s)\n", on ? "on" : "off",
                fixed > 0.0 ? "fixed fps" : "measured fps");
    }
    if (!on) return n;

    double scale = fixed;
    if (scale <= 0.0) {
        static uint32_t last_frame = 0xFFFFFFFFu;
        static double ema = 1.0 / 30.0, q = 1.0;
        const uint32_t clock = 0x012F7308u;
        const uint32_t frame = vm_read32(clock + 0xD0);
        if (frame != last_frame) {
            last_frame = frame;
            const float dt = u2f(vm_read32(clock + 0x14));
            if (dt > 0.0001f && dt < 0.5f) ema += (dt - ema) * 0.05;
            double s = (1.0 / 30.0) / ema;
            s = s < 1.0 ? 1.0 : s > 32.0 ? 32.0 : s;
            s = (double)(int)(s * 4.0 + 0.5) / 4.0;
            if (s > q * 1.1 || s < q / 1.1) q = s;
        }
        scale = q;
    }
    if (scale <= 1.0) return n;
    const double v = n * scale + 0.5;
    return v >= (double)maxv ? maxv : (uint32_t)v;
}

/* R2_ASPECT: ultrawide / arbitrary aspect, Hor+ (hooks at the entry of the
 * game's two frustum setters in r2.json: func_0067E8B0 takes the horizontal
 * FOV in degrees, func_0067E6F4 the vertical one; f4 is the aspect w/h).
 * Only 16:9 frustums (the scene cameras) are touched; shadow and cube-map
 * frustums (aspect ~1) are not. Wider than 16:9 keeps the vertical FOV and
 * widens the horizontal one; narrower (16:10, 4:3) keeps the horizontal FOV
 * and grows the vertical one. Culling uses the same frustum object, so it
 * follows. The renderer stretches the 16:9 render target over the window
 * (r2rsx_bridge.cpp, stretch_to_display_area), which undoes the anamorphic
 * squeeze; the 2D HUD is stretched with it (R2_HUD_MODE=stretch).
 *   R2_ASPECT=off|16:9 (default: 16:9 picture, pillarboxed by the renderer)
 *            =auto       follow the game window's client area (live)
 *            =21:9 | 32:9 | <w>:<h> | <w>x<h> | <float>   fixed */
#include <cmath>
#include <mutex>
#include <chrono>
extern "C" void* g_kbm_hwnd;   /* the game window (rsx backends) */
extern "C" __declspec(dllimport) int __stdcall GetClientRect(void* hwnd, long* rect);
extern "C" __declspec(dllimport) unsigned long long __stdcall GetTickCount64(void);

extern "C" double r2_target_aspect(void)
{
    static int mode = -1;   /* 0 off, 1 window, 2 fixed */
    static double fixed = 0.0, live = 16.0 / 9.0;
    static unsigned long long next = 0;
    if (mode < 0) {
        mode = 0;
        const char* e = getenv("R2_ASPECT");
        if (e && *e && _stricmp(e, "off") && strcmp(e, "0") && _stricmp(e, "16:9")) {
            if (!_stricmp(e, "auto") || !_stricmp(e, "window") || !_stricmp(e, "on") || !strcmp(e, "1")) mode = 1;
            else {
                double a = 0.0, b = 0.0;
                if (!_stricmp(e, "21:9")) a = 64.0 / 27.0, b = 1.0;   /* 2560x1080; 3440x1440 is 43:18 */
                else if (sscanf(e, "%lf:%lf", &a, &b) == 2 || sscanf(e, "%lfx%lf", &a, &b) == 2) {}
                else { a = atof(e); b = 1.0; }
                if (a > 0.0 && b > 0.0 && a / b >= 1.0 && a / b <= 5.0) { mode = 2; fixed = a / b; }
            }
        }
        fprintf(stderr, "[aspect] R2_ASPECT=%s: %s\n", e ? e : "(unset)",
                mode == 0 ? "off (16:9)" : mode == 1 ? "Hor+, follows the window" : "Hor+, fixed");
        if (mode == 2) fprintf(stderr, "[aspect] target %.4f\n", fixed);
    }
    if (mode == 0) return 0.0;
    if (mode == 2) return fixed;
    const unsigned long long now = GetTickCount64();
    if (now >= next && g_kbm_hwnd) {
        next = now + 250;
        long r[4] = {0, 0, 0, 0};
        if (GetClientRect(g_kbm_hwnd, r) && r[2] > 64 && r[3] > 64) {
            const double a = (double)r[2] / (double)r[3];
            if (fabs(a - live) > 0.002) {
                live = a;
                fprintf(stderr, "[aspect] window %ldx%ld: aspect %.4f\n", r[2], r[3], a);
            }
        }
    }
    return live;
}

/* R2_FOV_SAFE (default on whenever a FOV is chosen): wider FOV without the
 * misaligned shadows. The "Extended FOV" patch lowers the constant term K of
 * the game's tan() approximation (func_00788068). Every tan() call in the game
 * shares that constant, not only the camera's: the shadow cascade fitting, the
 * light (spot / cube) frustums and other projection maths get the
 * distorted tangent too, so shadow maps no longer cover what the widened
 * camera sees and jump as the view moves. Safe mode leaves K at 1.0 and
 * applies the very same widening only to the 16:9 scene camera frustums, at
 * the two frustum setters (the hooks below). The culling frustum is that
 * frustum, so it follows, and everything else keeps the original maths.
 *
 * K is still the interface: at boot the chosen value is remembered and the
 * constant is set to a sentinel (just below 1.0); the PC menu's live FOV
 * (r2_pcport.cpp) keeps poking the constant, and each poke is picked up here
 * and replaced by the sentinel again (1.0 = Original). R2_FOV_SAFE=0 restores
 * the plain constant patch. */
static const uint32_t kFovConst = 0x00DE67E4u, kFovSentinel = 0x3F7FFFFFu;
static float g_fov_k = 1.0f;     /* K the player chose */
static int g_fov_safe = -1;

static int fov_safe_mode(void)
{
    if (g_fov_safe < 0) {
        g_fov_safe = env_flag("R2_FOV_SAFE") != 0;
        fprintf(stderr, "[patch] FOV safe mode (R2_FOV_SAFE): %s\n", g_fov_safe ? "on" : "off");
    }
    return g_fov_safe;
}

/* Boot: in safe mode the chosen K is remembered and the constant gets the
 * sentinel instead; false = plain constant patch. */
static bool r2_fov_boot(float k)
{
    if (!fov_safe_mode()) return false;
    if (!poke32("fov", kFovConst, 0x3F800000u, kFovSentinel)) return true;
    g_fov_k = k;
    fprintf(stderr, "[patch] Extended FOV: on (%.3f, safe: scene camera only)\n", k);
    return true;
}

/* func_00788068 with constant term K (float maths as the game; the range
 * reduction is irrelevant for the half-angles of a camera, < 85 deg). */
static double game_tan(double x, double k)
{
    const double q = floor(x * (2.0 / 3.14159265358979323846) + 0.5);
    const double r = x - q * (3.14159265358979323846 / 2.0);
    const double r2 = r * r;
    const double num = r + r * r2 * -0.0957823;
    const double den = k + r2 * (-0.42911619 + r2 * 0.0097099366);
    if (((long long)q) & 1) return num != 0.0 ? -den / num : 0.0;
    return den != 0.0 ? num / den : 0.0;
}

static void fov_track(void)
{
    const uint32_t cur = vm_read32(kFovConst);
    if (cur == kFovSentinel) return;
    if (cur == 0x3F800000u) {                /* original constant */
        if (g_fov_k != 1.0f) {               /* menu: back to Original */
            g_fov_k = 1.0f;
            fprintf(stderr, "[patch] FOV (safe): original\n");
        }
        return;
    }
    const float v = u2f(cur);
    if (v >= 0.3f && v < 1.0f) {             /* a live poke from the PC menu */
        g_fov_k = v;
        vm_write32(kFovConst, kFovSentinel);
        fprintf(stderr, "[patch] FOV (safe): %.3f\n", v);
    }
}

/* R2_FOV_VIEWMODEL (default 0): the first-person arms/weapon keep the game's
 * own FOV. The player camera builds two 16:9 frustums back to back
 * (func_00712F84 at spawn, func_007129A0 / func_00712A50 per frame): the scene
 * one at +0xD00 with the FOV at +0x2140 and a second one at +0x1100 with its
 * own FOV (+0x2144) and a nearer near plane -- the viewmodel projection.
 * Widened like the scene, the arm shrinks away from the screen edge and its
 * cut-off end (the shoulder) comes into view. =1 widens it as well (old). */
static bool viewmodel_frustum(const ppu_context* ctx)
{
    static int widen = -1;
    if (widen < 0) {
        widen = env_flag("R2_FOV_VIEWMODEL") == 1;
        fprintf(stderr, "[patch] FOV viewmodel (R2_FOV_VIEWMODEL): %s\n", widen ? "widened" : "original FOV");
    }
    if (widen) return false;
    const uint32_t lr = (uint32_t)ctx->lr;
    return lr == 0x00712A28u || lr == 0x00712B4Cu || lr == 0x007132B8u;
}

/* R2_FOV_LOD_FIX (default on; 0 = old): widening a scene frustum (Hor+ ultrawide,
 * safe-mode Extended FOV) must not move the LOD switches nearer. The setters store
 * the full horizontal FOV at frustum+0x10, and the LOD projection scale
 * func_00652A60(view+0x30 width, view+0x10 FOV) reads it from the same struct
 * (func_001721C8, func_0064E02C, func_0065EA4C x2). The culling reads that frustum
 * too, so the stored FOV stays widened; only those four LOD calls get the FOV the
 * game asked for (hooks in tools/hooks/r2.json), as PORT_FOV's port_fov_lod_fix
 * does in R1. Each record keeps the horizontal tangent ratio of one widened
 * frustum; it is used when the struct still holds that frustum (near plane and
 * aspect unchanged), or when a copy of it does (same near, aspect and widened FOV). */
struct fov_lod_rec { uint32_t ptr, near_bits, aspect_bits; double ratio, fov_w; };
static fov_lod_rec g_fov_lod[16];
static std::mutex g_fov_lod_mx;

static bool fov_lod_on(void)
{
    static int on = -1;
    if (on < 0) {
        on = env_flag("R2_FOV_LOD_FIX") != 0;
        fprintf(stderr, "[patch] LOD distances ignore the port's FOV widening (R2_FOV_LOD_FIX): %s\n", on ? "on" : "off");
    }
    return on != 0;
}

static void fov_lod_record(uint32_t ptr, double near_, double ratio, double aspect, double fov_w)
{
    std::lock_guard<std::mutex> lk(g_fov_lod_mx);
    fov_lod_rec* slot = nullptr;
    for (auto& r : g_fov_lod) if (r.ptr == ptr) { slot = &r; break; }
    if (fabs(ratio - 1.0) < 1e-5) { if (slot) slot->ptr = 0; return; }
    if (!slot) for (auto& r : g_fov_lod) if (!r.ptr) { slot = &r; break; }
    if (!slot) { static unsigned rr; slot = &g_fov_lod[rr++ & 15]; }
    *slot = { ptr, f2u((float)near_), f2u((float)aspect), ratio, fov_w };
}

extern "C" double r2_lod_fov(uint32_t view, double fov)
{
    if (!fov_lod_on() || !(fov > 0.0 && fov < 3.1)) return fov;
    double ratio = 0.0;
    {
        std::lock_guard<std::mutex> lk(g_fov_lod_mx);
        const uint32_t nb = vm_read32(view), ab = vm_read32(view + 0x0Cu);
        for (const auto& r : g_fov_lod)
            if (r.ptr && r.ptr == view) {
                if (nb == r.near_bits && ab == r.aspect_bits) ratio = r.ratio;
                break;
            }
        if (ratio == 0.0)
            for (const auto& r : g_fov_lod)
                if (r.ptr && nb == r.near_bits && ab == r.aspect_bits && fabs(fov - r.fov_w) < 2e-3) { ratio = r.ratio; break; }
    }
    if (!(ratio > 1.0 / 20.0 && ratio < 20.0)) return fov;
    return (double)(float)(2.0 * atan(tan(fov * 0.5) / ratio));
}

static void frustum_aspect_body(ppu_context* ctx, int hfov);

/* R2_FOV_SCRIPTED_ORIG (default on; 0 = old): scripted camera shots get the
 * game's own FOV (GitHub R2 #34). Some shots tilt and roll the camera over
 * places the level only builds for that framing -- e.g. Chicago, the Leviathan
 * grab at the skyscraper edge (s16_cp_leviathan_2) -- and a wider FOV shows the
 * empty space next to it as grey/white wedges. The player camera never rolls:
 * its right axis (camera manager +0x20D0, read in func_00712A50 where r28 = the
 * manager) is level, x.y = 0.000, in normal play; scripted shots roll it
 * (|x.y| 0.04..0.6). While it is rolled the FOV widening fades out (~0.15 s)
 * and fades back in (~0.4 s) when the shot ends. */
static double g_fov_scripted = 0.0;          /* 0 = widened, 1 = original FOV */

static void fov_scripted_update(const ppu_context* ctx)
{
    static int on = -1;
    if (on < 0) {
        on = env_flag("R2_FOV_SCRIPTED_ORIG") != 0;
        fprintf(stderr, "[patch] scripted camera shots keep the original FOV (R2_FOV_SCRIPTED_ORIG): %s\n", on ? "on" : "off");
    }
    if (!on || (uint32_t)ctx->lr != 0x00712B28u) return;
    const uint32_t mgr = (uint32_t)ctx->gpr[28];
    if (!mgr) return;
    const double xy = fabs((double)u2f(vm_read32(mgr + 0x20D4u)));
    const double target = xy > 0.02 ? 1.0 : 0.0;
    static std::chrono::steady_clock::time_point last;
    static bool have_last;
    const auto now = std::chrono::steady_clock::now();
    double dt = have_last ? std::chrono::duration<double>(now - last).count() : 0.0;
    last = now; have_last = true;
    if (dt > 0.1) dt = 0.1;
    const double prev = g_fov_scripted;
    if (target > g_fov_scripted) g_fov_scripted = (g_fov_scripted + dt / 0.15 > 1.0 ? 1.0 : g_fov_scripted + dt / 0.15);
    else if (target < g_fov_scripted) g_fov_scripted = (g_fov_scripted - dt / 0.4 < 0.0 ? 0.0 : g_fov_scripted - dt / 0.4);
    if ((prev == 0.0) != (g_fov_scripted == 0.0))
        fprintf(stderr, "[patch] FOV: scripted camera shot %s\n", g_fov_scripted > 0.0 ? "(original FOV)" : "ended");
}
extern "C" void r2_frustum_aspect(ppu_context* ctx, int hfov)
{
    const double fov0 = ctx->fpr[3], a0 = ctx->fpr[4];
    frustum_aspect_body(ctx, hfov);
    if (!fov_lod_on()) return;
    double ratio = 1.0, fov_w = 0.0;
    const double fov1 = ctx->fpr[3], a1 = ctx->fpr[4];
    if ((fov1 != fov0 || a1 != a0) && fov0 > 1.0 && fov0 < 170.0 && fov1 > 1.0 && fov1 < 170.0) {
        /* tan of the horizontal half-FOV: hfov setter tan(f/2), vfov setter tan(f/2) * aspect */
        const double d2r = 3.14159265358979323846 / 360.0;
        const double t0 = tan(fov0 * d2r) * (hfov ? 1.0 : a0), t1 = tan(fov1 * d2r) * (hfov ? 1.0 : a1);
        if (t0 > 0.0 && t1 > 0.0) { ratio = t1 / t0; fov_w = 2.0 * atan(t1); }
    }
    fov_lod_record((uint32_t)ctx->gpr[3], ctx->fpr[1], ratio, a1, fov_w);
}

static void frustum_aspect_body(ppu_context* ctx, int hfov)
{
    const double a = ctx->fpr[4];
    if (!(a > 1.70 && a < 1.86)) return;   /* only the 16:9 scene frustums */
    if (fov_safe_mode() == 1) {
        fov_track();
        const double fov = ctx->fpr[3];
        if (g_fov_k != 1.0f && fov > 1.0 && fov < 170.0 && !viewmodel_frustum(ctx)) {
            const double h = fov * (3.14159265358979323846 / 360.0);
            fov_scripted_update(ctx);
            const double ratio = 1.0 + (game_tan(h, g_fov_k) / game_tan(h, 1.0) - 1.0) * (1.0 - g_fov_scripted);
            if (ratio > 1.0 && ratio < 20.0)
                ctx->fpr[3] = (double)(float)(atan(tan(h) * ratio) * (360.0 / 3.14159265358979323846));
        }
    }
    const double t = r2_target_aspect();
    if (t <= 0.0) return;
    const double k = t / a;
    if (fabs(k - 1.0) < 0.005) return;
    const double fov = ctx->fpr[3];
    if (!(fov > 1.0 && fov < 170.0)) return;
    const double h = fov * (3.14159265358979323846 / 360.0);
    if (hfov && k > 1.0)       ctx->fpr[3] = (double)(float)(atan(tan(h) * k) * (360.0 / 3.14159265358979323846));
    else if (!hfov && k < 1.0) ctx->fpr[3] = (double)(float)(atan(tan(h) / k) * (360.0 / 3.14159265358979323846));
    ctx->fpr[4] = (double)(float)(a * k);
}

/* R2_MOVE_START_FIX (default on; 0 = the game's original step). Hero ground update
 * func_001270C8, before its func_000F0E30 steering call at 0x001278C8 (tools/hooks/r2.json):
 * while the measured velocity is ~zero (still = f27, its largest component), the steering
 * rates f2/f3 are scaled so the first step from a standstill is as large as at 60 fps;
 * otherwise the 0.3 m/s test at 0x001279B0 zeroes it above ~75 fps and the hero cannot
 * walk until a jump (GitHub R2 #21). See r2_movestart.h. */
extern "C" void r2_move_start_hook(ppu_context* ctx, double still)
{
    static int on = -1;
    if (on < 0) on = env_flag("R2_MOVE_START_FIX") != 0;
    if (!on || !(still < R2_MOVE_STILL_EPS)) return;
    const double k = r2_move_start_boost((double)u2f(vm_read32(0x012F73ACu)), (double)u2f(vm_read32(0x012F73A8u)));
    if (k == 1.0) return;
    ctx->fpr[2] = (double)(float)(ctx->fpr[2] * k);
    ctx->fpr[3] = (double)(float)(ctx->fpr[3] * k);
}

/* R2_PHYS_STEP_LOG=1 (opt-in diagnostic, GitHub R2 #34 elevator bounce): every 5 s, how many physics steps the
 * frames ran (0 / topped up to 1 by R2_PHYS_STEP_FILL / 1 / 2 / 3+), how often the count changed from one frame to
 * the next, and the game dt range. A platform moved by the physics steps while characters follow it once per frame
 * lurches when the step count changes (on PS3 every 30 fps frame ran exactly two). */
static void r2_phys_step_log(double dt0, double dt, double acc, double step)
{
    static unsigned long long t0 = 0;
    static long long n[5], frames, changes;
    static int last = -1;
    static double dmin = 1e9, dmax = 0.0, dsum = 0.0;
    if (!(step > 0.0)) return;
    const int s0 = (int)((acc + dt0) / step), s = (int)((acc + dt) / step);
    n[s == 0 ? 0 : (s0 == 0 && s == 1) ? 1 : s == 1 ? 2 : s == 2 ? 3 : 4]++;
    if (last >= 0 && s != last) changes++;
    last = s; frames++;
    if (dt0 < dmin) dmin = dt0;
    if (dt0 > dmax) dmax = dt0;
    dsum += dt0;
    const unsigned long long now = GetTickCount64();
    if (!t0) t0 = now;
    if (now - t0 < 5000) return;
    fprintf(stderr, "[phys] 5 s: %lld frames, physics steps per frame: 0 %lld, filled to 1 %lld, 1 %lld, 2 %lld, 3+ %lld; "
                    "step count changed %lld times; game dt %.2f / %.2f / %.2f ms (min/avg/max), step %.2f ms\n",
            frames, n[0], n[1], n[2], n[3], n[4], changes, dmin * 1e3, frames ? dsum * 1e3 / (double)frames : 0.0,
            dmax * 1e3, step * 1e3);
    t0 = now; frames = changes = 0; memset(n, 0, sizeof n);
    dmin = 1e9; dmax = dsum = 0.0;
}

/* R2_PHYS_STEP_FILL: on by default when the frame limit is above 30 fps or unlocked
 * (0 = off, 1 = also at 30 fps). Entry of the physics frame func_006F3C64
 * (tools/hooks/r2.json): f1 = physics dt. See r2_physstep.h. */
extern "C" volatile int g_r2_freecam = 0;   /* photo mode free camera (r2_pcextra.cpp); see r2_freecam_hook */
extern "C" void r2_phys_dt_hook(ppu_context* ctx)
{
    static int on = -1, log = 0;
    static double debt = 0.0;
    if (on < 0) {
        const char* e = getenv("R2_PHYS_STEP_FILL");
        const double t = r2_fps_target();
        if (e && *e == '0') on = 0;
        else if (e && *e == '1') on = 1;
        else on = (t == 0.0 || t > 30.0) ? 1 : 0;
        log = env_flag("R2_PHYS_STEP_LOG") != 0;
        fprintf(stderr, "[patch] R2_PHYS_STEP_FILL: %s\n",
                on ? "on (physics frames always run at least one step)" : "off");
    }
    if (!on && !log) return;
    if (g_r2_freecam) return;   /* photo mode free camera: the world stays frozen (no topped-up step) */
    const double scale = (double)u2f(vm_read32(0x012F7308u + 0xA0u));
    double acc = -1.0;
    for (uint32_t g = 0x0134E100u; g <= 0x0134E108u; g += 4) {
        const uint32_t w = vm_read32(g);
        if (w < 0x00010000u || w >= 0xC0000000u) continue;
        const double a = (double)u2f(vm_read32(w + 0x54u));
        if (a >= 0.0 && (acc < 0.0 || a < acc)) acc = a;
    }
    if (acc < 0.0) return;
    const double dt0 = ctx->fpr[1];
    if (on) ctx->fpr[1] = (double)(float)r2_phys_fill_dt(ctx->fpr[1], acc, R2_PHYS_STEP_S * scale, &debt);
    if (log) r2_phys_step_log(dt0, ctx->fpr[1], acc, R2_PHYS_STEP_S * scale);
}

/* R2_FREECAM (opt-in, photo mode): a free camera. While on (g_r2_freecam, set by r2_pcextra.cpp's photo
 * mode) the game keeps running with the game clock's step held at 0.1 ms (r2_freecam_clock), so the scene
 * keeps being drawn but nothing moves, and the player camera's view matrix is replaced here.
 * func_0067E5E0 (r3 = frustum, r4 = 4x4 view matrix, row vectors) copies the view to frustum+0xC0,
 * derives the camera (+0x100), view x projection (+0x180) and the culling planes from it, so culling,
 * LOD and lighting follow the new camera. The player camera calls it per frame from func_00712A50:
 * at 0x00712B5C for the scene frustum (camera + 0xD00, view + 0xDC0) and at 0x00712B70 for the
 * first-person viewmodel frustum (+0x1100, view +0x11C0), which gets the same change, so the gun
 * stays where the player stands. */
namespace {
std::mutex g_fc_mu;
struct FreeCam {
    bool have = false;
    double p[3] = { 0, 0, 0 }, ax[3][3] = {};          /* position, rows right / up / axis (camera = view^-1) */
    double mv[3] = { 0, 0, 0 }, dyaw = 0, dpitch = 0;   /* pending input */
    double w0[16] = {}, v1[16] = {};                    /* this frame: the game's camera, our view */
    bool frame = false; uint32_t scene_m = 0;
    float clk_min = 0.0f, clk_max = 0.0f; bool clk_saved = false;
} g_fc;
bool fc_inv4(const double* m, double* o)
{
    double a[4][8];
    for (int r = 0; r < 4; r++) for (int c = 0; c < 8; c++) a[r][c] = c < 4 ? m[r * 4 + c] : (c - 4 == r ? 1.0 : 0.0);
    for (int c = 0; c < 4; c++) {
        int pv = c;
        for (int r = c + 1; r < 4; r++) if (std::fabs(a[r][c]) > std::fabs(a[pv][c])) pv = r;
        if (std::fabs(a[pv][c]) < 1e-12) return false;
        if (pv != c) for (int k = 0; k < 8; k++) std::swap(a[c][k], a[pv][k]);
        const double d = a[c][c];
        for (int k = 0; k < 8; k++) a[c][k] /= d;
        for (int r = 0; r < 4; r++) if (r != c) { const double f = a[r][c]; for (int k = 0; k < 8; k++) a[r][k] -= f * a[c][k]; }
    }
    for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) o[r * 4 + c] = a[r][c + 4];
    return true;
}
void fc_mul4(const double* x, const double* y, double* o)
{
    for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) {
        double t = 0; for (int k = 0; k < 4; k++) t += x[r * 4 + k] * y[k * 4 + c]; o[r * 4 + c] = t;
    }
}
void fc_rot(double v[3], const double k[3], double a)
{
    const double c = std::cos(a), s = std::sin(a), d = k[0] * v[0] + k[1] * v[1] + k[2] * v[2];
    const double cr[3] = { k[1] * v[2] - k[2] * v[1], k[2] * v[0] - k[0] * v[2], k[0] * v[1] - k[1] * v[0] };
    for (int i = 0; i < 3; i++) v[i] = v[i] * c + cr[i] * s + k[i] * d * (1.0 - c);
}
void fc_norm(double v[3])
{
    const double l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (l > 1e-9) for (int i = 0; i < 3; i++) v[i] /= l;
}
void fc_read(uint32_t m, double* o) { for (int i = 0; i < 16; i++) o[i] = (double)u2f(vm_read32(m + 4u * (uint32_t)i)); }
void fc_write(uint32_t m, const double* v) { for (int i = 0; i < 16; i++) vm_write32(m + 4u * (uint32_t)i, f2u((float)v[i])); }
}
extern "C" void r2_freecam_input(double right, double up, double fwd, double dyaw, double dpitch)
{
    std::lock_guard<std::mutex> lk(g_fc_mu);
    g_fc.mv[0] += right; g_fc.mv[1] += up; g_fc.mv[2] += fwd; g_fc.dyaw += dyaw; g_fc.dpitch += dpitch;
}
/* func_0067E4CC entry (tools/hooks/r2.json): sets a frustum (r3) from a camera WORLD matrix (r4: rows right, up,
 * axis, position): +0x100 = world, +0xC0 = its inverse, then planes. The player camera calls it in pairs, scene
 * frustum (view+0xD00) then viewmodel (view+0x1100) with the same matrix: from func_00175FD4 (LR 0x0017606C /
 * 0x00176080) and func_0071ADC0 (LR 0x0071B228 / 0x0071B238). While the free camera is on the scene matrix is
 * replaced by ours; the viewmodel gets the same change (W_vm' = W_vm * W_game^-1 * W_ours), so the gun stays
 * where the player stands. Culling, LOD and lighting use these frusta, so they follow the free camera. */
extern "C" void r2_freecam_hook(ppu_context* ctx)
{
    std::lock_guard<std::mutex> lk(g_fc_mu);
    if (!g_r2_freecam) {
        g_fc.have = g_fc.frame = false; g_fc.mv[0] = g_fc.mv[1] = g_fc.mv[2] = g_fc.dyaw = g_fc.dpitch = 0.0;
        return;
    }
    const uint32_t lr = (uint32_t)ctx->lr, m = (uint32_t)ctx->gpr[4];
    if (!m) return;
    if (lr == 0x00176080u || lr == 0x0071B238u) {   /* viewmodel */
        if (!g_fc.frame) return;
        if (m == g_fc.scene_m) { g_fc.frame = false; return; }   /* the same buffer: already ours */
        double w[16], t[16], o[16];
        fc_read(m, w); fc_mul4(w, g_fc.v1, t); fc_mul4(t, g_fc.w0, o); fc_write(m, o);
        g_fc.frame = false;
        return;
    }
    if (lr != 0x0017606Cu && lr != 0x0071B228u) return;
    double w[16];
    fc_read(m, w);
    if (!g_fc.have) {
        for (int j = 0; j < 3; j++) { for (int i = 0; i < 3; i++) g_fc.ax[j][i] = w[4 * j + i]; fc_norm(g_fc.ax[j]); }
        g_fc.p[0] = w[12]; g_fc.p[1] = w[13]; g_fc.p[2] = w[14];
        g_fc.have = true;
        fprintf(stderr, "[freecam] on at (%.2f, %.2f, %.2f) axis (%.3f, %.3f, %.3f) up (%.3f, %.3f, %.3f)\n", g_fc.p[0], g_fc.p[1], g_fc.p[2],
                g_fc.ax[2][0], g_fc.ax[2][1], g_fc.ax[2][2], g_fc.ax[1][0], g_fc.ax[1][1], g_fc.ax[1][2]);
    }
    double (*ax)[3] = g_fc.ax;
    if (g_fc.dyaw != 0.0) { const double wy[3] = { 0, 1, 0 }; for (int j = 0; j < 3; j++) fc_rot(ax[j], wy, g_fc.dyaw); }
    if (g_fc.dpitch != 0.0) {
        double y2[3] = { ax[1][0], ax[1][1], ax[1][2] }, z2[3] = { ax[2][0], ax[2][1], ax[2][2] };
        fc_rot(y2, ax[0], g_fc.dpitch); fc_rot(z2, ax[0], g_fc.dpitch);
        if (std::fabs(z2[1]) < 0.995 && y2[1] * ax[1][1] > 0.0)
            for (int i = 0; i < 3; i++) { ax[1][i] = y2[i]; ax[2][i] = z2[i]; }
    }
    {
        fc_norm(ax[2]);
        double d = ax[0][0] * ax[2][0] + ax[0][1] * ax[2][1] + ax[0][2] * ax[2][2];
        for (int i = 0; i < 3; i++) ax[0][i] -= d * ax[2][i];
        fc_norm(ax[0]);
        d = ax[1][0] * ax[2][0] + ax[1][1] * ax[2][1] + ax[1][2] * ax[2][2];
        const double e = ax[1][0] * ax[0][0] + ax[1][1] * ax[0][1] + ax[1][2] * ax[0][2];
        for (int i = 0; i < 3; i++) ax[1][i] -= d * ax[2][i] + e * ax[0][i];
        fc_norm(ax[1]);
    }
    for (int i = 0; i < 3; i++) g_fc.p[i] += ax[0][i] * g_fc.mv[0] + ax[1][i] * g_fc.mv[1] + ax[2][i] * g_fc.mv[2];
    g_fc.mv[0] = g_fc.mv[1] = g_fc.mv[2] = g_fc.dyaw = g_fc.dpitch = 0.0;
    double w1[16] = { ax[0][0], ax[0][1], ax[0][2], w[3], ax[1][0], ax[1][1], ax[1][2], w[7],
                      ax[2][0], ax[2][1], ax[2][2], w[11], g_fc.p[0], g_fc.p[1], g_fc.p[2], w[15] };
    double v0[16];
    if (!fc_inv4(w, v0)) return;
    for (int i = 0; i < 16; i++) { g_fc.v1[i] = v0[i]; g_fc.w0[i] = w1[i]; }   /* viewmodel: W_vm * W_game^-1 * W_ours */
    g_fc.frame = true; g_fc.scene_m = m;
    fc_write(m, w1);
}
/* func_006BFD50 entry (tools/hooks/r2.json): the game clock's update clamps each frame's step to
 * [+4, +8] (seconds). While the free camera is on both are 0.1 ms, so the world stays still while
 * it is drawn; the game's own limits come back when it is turned off. */
extern "C" void r2_freecam_clock(ppu_context* ctx)
{
    const uint32_t c = (uint32_t)ctx->gpr[3];
    if (c != 0x012F7308u) return;   /* the game clock */
    const uint32_t tiny = f2u(0.0001f);
    std::lock_guard<std::mutex> lk(g_fc_mu);
    if (g_r2_freecam) {
        if (!g_fc.clk_saved) { g_fc.clk_min = u2f(vm_read32(c + 4u)); g_fc.clk_max = u2f(vm_read32(c + 8u)); g_fc.clk_saved = true; }
        vm_write32(c + 4u, tiny); vm_write32(c + 8u, tiny);
    } else if (g_fc.clk_saved) {
        if (vm_read32(c + 4u) == tiny) vm_write32(c + 4u, f2u(g_fc.clk_min));
        if (vm_read32(c + 8u) == tiny) vm_write32(c + 8u, f2u(g_fc.clk_max));
        g_fc.clk_saved = false;
    }
}

/* R2_DECALS=<2..8> (opt-in remaster): longer-lasting bullet holes / scorch marks. The level start creates the decal
 * pool with 512 decals and a 384 KB decal geometry heap (func_005F82E8: li r6,0x200; lis r7,6; bl func_0061A57C;
 * r4 = level allocator for the 0x80-byte records, r5 = allocator for the heap; allocators are {base, size, used}).
 * The oldest decal is reused when the pool is full, so marks vanish after a few hundred shots. This multiplies the
 * count and the heap (at most 4096 decals), only when both allocators have room for the extra memory plus 1 MB;
 * otherwise the original sizes are kept. */
static int r2_decals_k(void)
{
    static int k = -1;
    if (k < 0) { const char* e = getenv("R2_DECALS"); k = e && *e ? atoi(e) : 1; if (k < 1) k = 1; if (k > 8) k = 8; }
    return k;
}
extern "C" void r2_decal_pool(ppu_context* ctx, uint64_t* count, uint64_t* bytes)
{
    const int k = r2_decals_k();
    if (k <= 1) return;
    const uint32_t n = (uint32_t)*count, b = (uint32_t)*bytes;
    if (n == 0 || n > 4096 || b == 0) return;
    uint32_t n2 = n * (uint32_t)k; if (n2 > 4096) n2 = 4096;
    const uint32_t b2 = (uint32_t)((uint64_t)b * n2 / n);
    const uint32_t ar = (uint32_t)ctx->gpr[4], ah = (uint32_t)ctx->gpr[5];
    auto room = [](uint32_t a) -> int64_t {
        if (!a) return -1;
        const uint32_t size = vm_read32(a + 4), used = vm_read32(a + 8);
        if (size == 0 || size > 0x20000000u || used > size) return -1;
        return (int64_t)size - (int64_t)used;
    };
    const int64_t rr = room(ar), rh = room(ah);
    const int64_t needr = (int64_t)(n2 - n) * 0x84 + (n2 >> 3) + 0x100000;
    const int64_t needh = (int64_t)(b2 - b) + (int64_t)(n2 - n) * 24 + 0x100000;
    static int said = 0;
    bool ok = ar == ah ? (rr >= needr + needh) : (rr >= needr && rh >= needh);
    if (!ok) {
        if (said++ < 4) fprintf(stderr, "[decals] kept %u decals: level memory free %lld / %lld KB, needed %lld / %lld KB\n", n,
                                (long long)(rr >> 10), (long long)(rh >> 10), (long long)(needr >> 10), (long long)(needh >> 10));
        return;
    }
    *count = n2; *bytes = b2;
    if (said++ < 4) fprintf(stderr, "[decals] pool %u -> %u decals, heap %u -> %u KB (level memory free %lld / %lld KB)\n",
                            n, n2, b >> 10, b2 >> 10, (long long)(rr >> 10), (long long)(rh >> 10));
}

/* R2_DECALS also slows decal ageing by the same factor (marks fade N times later). func_0061BB58 (decal update) reads
 * the ticks since its last update from obj+0x1E, adds them to each decal's age (+0x30) and fades / frees the decal once
 * the age passes its lifetime (+0x38 << 12). The ticks are divided by N here; the remainder is carried per object. */
extern "C" uint64_t r2_decal_age(uint32_t obj, uint64_t delta)
{
    const int k = r2_decals_k();
    if (k <= 1) return delta;
    static uint32_t key[8]; static uint32_t rem[8];
    int i = 0;
    while (i < 8 && key[i] && key[i] != obj) i++;
    if (i == 8) i = (int)(obj >> 7) & 7;
    if (key[i] != obj) { key[i] = obj; rem[i] = 0; }
    const uint32_t t = (uint32_t)(delta & 0xFFFF) + rem[i];
    rem[i] = t % (uint32_t)k;
    return t / (uint32_t)k;
}
