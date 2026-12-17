// Resistance 2 -- PC port launcher.
//
// One window: a sidebar (Display / Graphics / Upscaling & Frame Gen / Performance /
// Controls / Audio / Interface & Notifications / Advanced / Trophies / Saves & tools /
// About + Play) and a page of settings drawn by hand with GDI+ (no stock controls, so it looks the
// same everywhere and scales with the Windows DPI setting).
//
// Everything is saved the moment it changes:
//   settings.ini  -- the launcher's own choices
//   settings.bat  -- the same choices as `set` lines; run.bat calls it
//   controls.txt  -- keyboard & mouse bindings, read by the game at start
// so run.bat keeps working with or without the launcher.
//
// Build (build.bat does this):
//   clang-cl /nologo /O2 /EHsc project\launcher.cpp /Fe:Launcher.exe /link /SUBSYSTEM:WINDOWS
//            user32.lib gdi32.lib shell32.lib gdiplus.lib dwmapi.lib

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <dwmapi.h>
#include <dxgi.h>
#include <algorithm>
namespace Gdiplus { using std::min; using std::max; }
#include <gdiplus.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <math.h>
#include <string>
#include <vector>
#include <functional>

#include "port_ini_migrate.h"
#include "port_gamefiles.h"
#include "r2_autoconfig.h"
#include "r2_trophy_data.h"
#include <shlobj.h>
#include <shlwapi.h>
#pragma comment(lib, "shlwapi.lib")
#include <tlhelp32.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <intrin.h>
#include <immintrin.h>
#pragma comment(lib, "ole32.lib")

#ifdef _MSC_VER
#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#endif

using namespace Gdiplus;

// ===========================================================================
// Settings (settings.ini / settings.bat)
// ===========================================================================
struct Choice { const char* label; const char* value; };
// Where a data-driven option (add_option) is listed. The built-in settings are placed by layout() itself.
enum Section { SEC_NONE, SEC_GAME_QUALITY, SEC_RENDER_QUALITY, SEC_PC, SEC_INPUT, SEC_X_DISPLAY, SEC_X_FX, SEC_X_PAD, SEC_SHADERS };
struct Setting {
    const char* key;      // settings.ini key
    const char* title;
    const char* help;     // shown in the help strip while hovered
    std::vector<Choice> choices;
    int def;
    int sel = 0;
    // data-driven options only (add_option): settings.bat writes `set "env=value"` (nothing for ""),
    const char* env = nullptr;
    int section = SEC_NONE;
    const char* only_renderer = nullptr;      // greyed out unless this renderer is selected ("rpcs3" / "vulkan" / "rpcs3|d3d12")
    const char* tier_val[4] = {};            // recommended value for the Low/Medium/High/Ultra tier (nullptr = def)
    // not on any page (testing / diagnostic / experimental rows, launcher_cats.inc cat_mark_hidden): settings.ini
    // values are ignored, the default is written, and log / diagnostic switches write nothing to settings.bat
    bool hidden = false;
};

enum { S_DISPLAY, S_WINDOW, S_FPS, S_VSYNC, S_RES, S_FSR, S_UPSCALE, S_ANISO, S_FILTER, S_SHARPEN, S_RENDERER, S_CPU,
       S_SHADER, S_COUNT };

// Environment switches that only log, trace, profile, validate or dump: a hidden option with one of these names
// never reaches settings.bat, whatever its default or an old settings.ini says.
static bool env_is_debug(const char* env)
{
    static const char* const pat[] = { "DIAG", "_LOG", "LOG_", "PROF", "STATS", "TRACE", "DEBUG", "DUMP", "VERIFY",
                                       "VALIDATE", "_CHECK", "BENCH", "FRAMETIME", "HITCH", "_AB", "GPU_TIME",
                                       "PGO", "RECORD", "FIFODIFF", "FIFO_DIFF", "CENSUS", "CAPTURE", "GPU_PASS",
                                       "OFFCPU", "FT_EXCLUDE" };
    for (const char* p : pat) if (strstr(env, p)) return true;
    return false;
}
static std::vector<Setting> g_set = {
    { "display", "Display mode",
      "Borderless fills the screen and switches with Alt+Tab instantly. Exclusive fullscreen has the "
      "lowest latency. Windowed uses the window size below.",
      { {"Borderless fullscreen", "borderless"}, {"Exclusive fullscreen", "exclusive"}, {"Windowed", "windowed"} }, 0 },
    { "window", "Window size",
      "Size of the game window in Windowed mode.",
      { {"1280 x 720", "1280x720"}, {"1600 x 900", "1600x900"}, {"1920 x 1080", "1920x1080"},
        {"2560 x 1440", "2560x1440"}, {"3840 x 2160", "3840x2160"} }, 2 },
    { "fps", "Frame rate",
      "60 fps is recommended. 30 fps is the PS3 original; 40 or 45 suit handhelds and 90/120 Hz "
      "screens. Higher rates need a fast PC.",
      { {"30 fps  (PS3 original)", "30"}, {"40 fps  (Steam Deck / 120 Hz screens)", "40"}, {"45 fps  (90 Hz screens)", "45"},
        {"60 fps", "60"}, {"72 fps  (144 Hz screens)", "72"}, {"90 fps  (experimental)", "90"},
        {"120 fps  (experimental)", "120"}, {"144 fps  (experimental)", "144"}, {"165 fps  (experimental)", "165"},
        {"240 fps  (experimental)", "240"}, {"Match display refresh", "refresh"}, {"Just under refresh  (G-Sync / FreeSync)", "vrr"},
        {"Uncapped", "0"} }, 3 },
    { "vsync", "VSync",
      "Removes screen tearing. Use Off with a G-Sync or FreeSync monitor for the lowest input lag; "
      "Auto suits other screens.",
      { {"Off", "0"}, {"On", "1"}, {"Adaptive", "adaptive"}, {"Auto", "auto"} }, 0 },
    { "res", "Render resolution",
      "The resolution the game draws at. Higher is sharper but costs GPU time.",
      { {"1280 x 720  (PS3 original)", "1"}, {"1920 x 1080", "1.5"}, {"2560 x 1440", "2"},
        {"3200 x 1800", "2.5"}, {"3840 x 2160", "3"} }, 4 },
    { "fsr", "Anti-aliasing",
      "Smooths jagged edges. NVIDIA DLSS is best on GeForce RTX cards; AMD FSR 3.1 works on any GPU.",
      { {"Off  (PS3 original)", "0"}, {"AMD FSR 3.1", "1"}, {"NVIDIA DLSS", "2"},
        {"Intel XeSS  (experimental)", "4"} }, 2 },
    { "upscale", "Upscaling",
      "Draws the scene at a lower resolution and upscales it, which is much faster. Native (DLAA) gives "
      "the best quality.",
      { {"Native  (DLAA)", "1"}, {"Quality  (67%)", "0.667"}, {"Balanced  (58%)", "0.58"},
        {"Performance  (50%)", "0.5"} }, 3 },
    { "aniso", "Texture filtering",
      "Keeps floors and walls sharp at an angle. 16x is recommended on modern GPUs.",
      { {"Trilinear  (PS3 original)", "0"}, {"Anisotropic 2x", "2"}, {"Anisotropic 4x", "4"},
        {"Anisotropic 8x", "8"}, {"Anisotropic 16x", "16"} }, 0 },
    { "filter", "Scaling",
      "How the picture is resized to fit your screen. Smooth suits most people.",
      { {"Smooth", "linear"}, {"Sharp pixels", "point"}, {"AMD FSR 1", "fsr"} }, 0 },
    { "sharpen", "Sharpening",
      "Adds sharpness to counter the softness of upscaling and anti-aliasing.",
      { {"Off", "0"}, {"Low", "0.25"}, {"Medium", "0.5"}, {"High", "0.8"} }, 1 },
    { "renderer", "Renderer",
      "Compatible draws through RPCS3's PS3 graphics emulation - use this one. Direct3D 12 is NOT WORKING YET: "
      "an early work-in-progress renderer with many graphics bugs and much lower performance, included only for "
      "testing. Upscaling, frame generation and some effects are not available there. If your PC can't run "
      "Direct3D 12 the game uses Compatible instead.",
      // More renderers are added as further choices here (and in recomplauncher.json "renderer"). The native
      // Vulkan renderer is hidden (still built): register_options() adds it back with R2_RENDERER_FORCE_NATIVE=1.
      { {"Compatible  (RPCS3)", "rpcs3"}, {"Direct3D 12  (not working yet - testing only)", "d3d12"} }, 0 },
    { "cpu", "CPU profile",
      "How the game uses your processor. Auto is recommended.",
      { {"Auto", "auto"}, {"Low  (4 cores)", "low"}, {"Mid  (6 cores)", "mid"}, {"High  (8+ cores)", "high"} }, 0 },
    { "shaders", "Shader compilation",
      "Synchronous (recommended) may hitch briefly the first time an effect appears. Asynchronous "
      "avoids the hitch, but objects can be missing for a moment.",
      { {"Synchronous", "sync"}, {"Asynchronous", "async"}, {"Asynchronous + interpreter  (experimental)", "interp"} }, 0 },
};

// ---------------------------------------------------------------------------
// Data-driven options: one call per environment switch, shown on the page launcher_cats.inc puts them on
// and written to settings.bat as `set "ENV=value"` (a "" value writes nothing: the game's default).
// tiers: the recommended value for Low / Medium / High / Ultra PCs (nullptr = the default choice).
//
//   add_option(SEC_GAME_QUALITY, "lod", "Level of detail", "Help text.", "R2_LOD",
//              { {"Original", ""}, {"High", "1"}, {"Ultra", "2"} }, 0, { "", "", "1", "2" });
//   add_option(SEC_RENDER_QUALITY, "shadowres", "Shadow resolution", "...", "RSX_SHADOW_SCALE",
//              { {"Original", ""}, {"2x", "2"} }, 0, {}, "rpcs3");
// ---------------------------------------------------------------------------
[[maybe_unused]] static void add_option(int section, const char* key, const char* title, const char* help, const char* env,
                       std::vector<Choice> choices, int def, std::vector<const char*> tiers = {},
                       const char* only_renderer = nullptr)
{
    Setting s{ key, title, help, std::move(choices), def };
    s.env = env; s.section = section; s.only_renderer = only_renderer;
    for (size_t i = 0; i < tiers.size() && i < 4; i++) s.tier_val[i] = tiers[i];
    g_set.push_back(std::move(s));
}
static void register_options()
{
    // Dev override: the hidden native Vulkan renderer (main.cpp r2_renderer_migrate). Without it an old
    // renderer=vulkan in settings.ini matches no choice, so it loads (and is resaved) as Compatible.
    if (const char* f = getenv("R2_RENDERER_FORCE_NATIVE"); f && *f && atoi(f) != 0)
        g_set[S_RENDERER].choices.push_back({ "Native Vulkan  (experimental, dev)", "vulkan" });
    // GRAPHICS QUALITY (game-side quality patches: LOD, shadows, FOV, post effects) and
    // RENDERER QUALITY (renderer switches) are added here as they land.
    add_option(SEC_GAME_QUALITY, "fullres", "Native scene resolution",
               "Keeps the 3D scene at full resolution instead of lowering it when the GPU is busy. Sharper, "
               "costs a little GPU time.",
               "R2_PATCH_FULLRES", { {"Off  (PS3 original)", ""}, {"On", "1"} }, 0);
    add_option(SEC_GAME_QUALITY, "noloadshed", "Never reduce quality under load",
               "Keeps full detail and resolution every frame instead of lowering them when the game thinks "
               "it is slow. Recommended: On.",
               "R2_PATCH_NO_LOADSHED", { {"On  (full detail)", ""}, {"Off  (PS3 original)", "0"} }, 0);
    add_option(SEC_GAME_QUALITY, "lodscale", "Level of detail distance",
               "How far away objects keep their detailed models. Higher looks better but costs CPU time; "
               "lower it first if big fights slow down.",
               "R2_PATCH_LOD_SCALE", { {"Original", ""}, {"1.25x", "1.25"}, {"1.5x", "1.5"}, {"2x", "2"}, {"3x", "3"}, {"4x", "4"} }, 0);
    // r2_patches.cpp R2_GOVERNOR_MS (CPU-time path of func_002C3780; 20..200 or off)
    add_option(SEC_GAME_QUALITY, "governor", "Reduce detail when the CPU is slow",
               "Lets the game lower some detail when the CPU is too slow. Never keeps full detail; Earlier "
               "helps 4-core CPUs stay smooth.",
               "R2_GOVERNOR_MS", { {"Never", ""}, {"Original  (36.6 ms)", "orig"}, {"Earlier  (30 ms, weak CPUs)", "30"} }, 0);
    add_option(SEC_GAME_QUALITY, "fov", "Field of view",
               "Widens the camera view. Your arms and weapon keep the original view. Above +43% the edges "
               "stretch noticeably.",
               // r2_patches.cpp FOV-safe: any K in 0.3..1 (view width ~ 1/K); the values of the old Wider / Widest
               // presets (0.85 / 0.7) are kept so saved settings still match. r2_pcport.cpp lists the same steps.
               "R2_PATCH_FOV_VALUE", { {"Original", ""}, {"+5%", "0.95"}, {"+11%", "0.9"}, {"+18%  (Wider)", "0.85"},
                                       {"+25%", "0.8"}, {"+33%", "0.75"}, {"+43%  (Widest)", "0.7"},
                                       {"+54%  (experimental)", "0.65"}, {"+67%  (experimental)", "0.6"} }, 0);
    add_option(SEC_RENDER_QUALITY, "shadowscale", "Shadow resolution",
               "Draws shadows at a higher resolution for sharper, steadier edges. Costs GPU time and video "
               "memory.",
               "RSX_SHADOW_SCALE", { {"Original", ""}, {"2x", "2"}, {"4x", "4"} }, 0, {}, "rpcs3");
    // VKPresent.cpp (patch) VKGSRender::r2_dynres_tick: render scale follows the GPU load against the Frame rate setting
    add_option(SEC_RENDER_QUALITY, "dynres", "Dynamic resolution  (experimental)",
               "Lowers the render resolution in heavy scenes to hold your Frame rate setting, and raises it "
               "again when the GPU has room. Each change causes a short hitch.",
               "RSX_DYN_RES", { {"Off", ""}, {"On", "2"} }, 0, {}, "rpcs3");
    add_option(SEC_RENDER_QUALITY, "dynresfloor", "Dynamic resolution: lowest",
               "How far Dynamic resolution may go below your Render resolution.",
               "RSX_DYN_RES_FLOOR", { {"50%", "0.5"}, {"67%", "0.67"}, {"75%", "0.75"} }, 0, {}, "rpcs3");
    add_option(SEC_RENDER_QUALITY, "fxfullres", "Effects resolution",
               "Draws smoke, particles and glow at full resolution instead of half or quarter. Sharper "
               "effects, costs GPU time.",
               "RSX_FX_FULLRES", { {"Original", ""}, {"Full", "1"}, {"Full (all)", "2"} }, 0, {}, "rpcs3");
    add_option(SEC_RENDER_QUALITY, "ssao", "Ambient occlusion",
               "Adds soft shadows in corners and creases. Resistance 2 has none of its own, so Game is the "
               "original look. Costs GPU time.",
               "R2_AO_MODE", { {"Game  (none of its own)", ""}, {"Port SSAO  (extra, experimental)", "1"},
                                 {"CACAO  (experimental)", "cacao"}, {"Off  (no AO)", "off"} }, 0, {}, "rpcs3");
    add_option(SEC_RENDER_QUALITY, "aoquality", "Ambient occlusion quality",
               "Quality of the CACAO ambient occlusion. Higher is smoother but costs more GPU time.",
               "R2_AO_QUALITY", { {"Medium", ""}, {"Low", "low"}, {"High", "high"} }, 0, {}, "rpcs3");
    // FragmentProgramDecompiler.cpp (patch): R2_WATER_SSR, see VKR2Gfx.h water_ssr_level
    add_option(SEC_RENDER_QUALITY, "waterssr", "Water reflections (SSR)",
               "Adds real reflections of the scene on water. High reflects further away. Costs GPU time only "
               "where there is water.",
               "R2_WATER_SSR", { {"Off  (PS3 original)", ""}, {"Low", "low"}, {"High", "high"} }, 0, {}, "rpcs3");
    // VKFragmentProgram.cpp / RSXFragmentTextureOps.glsl (patch): R2_SHADOW_PCF, see VKR2Gfx.h shadow_pcf_level
    add_option(SEC_RENDER_QUALITY, "shadowpcf", "Soft shadows",
               "Smooths the blocky edges of shadows. High is softer. Costs a little GPU time.",
               "R2_SHADOW_PCF", { {"Off  (PS3 original)", ""}, {"Low", "low"}, {"High", "high"} }, 0, {}, "rpcs3");
    // VKR2Upscaler.cpp (patch) r2aa_run: PORT_MBLUR, remaster motion blur from the upscaler's motion vectors
    add_option(SEC_RENDER_QUALITY, "mblur", "Motion blur (remaster)",
               "Blurs moving parts of the picture. Needs DLSS, DLAA, FSR 3.1 or XeSS anti-aliasing. Off is "
               "the PS3 look.",
               "PORT_MBLUR", { {"Off  (PS3 original)", ""}, {"Low  (25%)", "25"}, {"Medium  (50%)", "50"},
                               {"High  (75%)", "75"}, {"Full  (100%)", "100"} }, 0, {}, "rpcs3");
    add_option(SEC_RENDER_QUALITY, "hudfix", "Ultrawide HUD",
               "On ultrawide screens, keeps the HUD and menus in a centred 16:9 area instead of stretching "
               "them.",
               "RSX_HUD_FIX", { {"Stretched", ""}, {"Centred 16:9  (experimental)", "1"} }, 0, {}, "rpcs3");
    add_option(SEC_RENDER_QUALITY, "texpack", "Texture pack",
               "Loads replacement textures from the mods\\textures folder.",
               "RSX_TEXPACK", { {"Off", ""}, {"On  (mods\\textures)", "1"} }, 0, {}, "rpcs3");
    add_option(SEC_RENDER_QUALITY, "texdump", "Dump textures",
               "Writes every texture the game uploads to texdump\\ (DDS / PNG) for making a texture pack. Slow; "
               "leave off for play.",
               "RSX_TEXDUMP", { {"Off", ""}, {"On", "1"}, {"Menus / HUD only  (for HD UI pack)", "ui"},
                               {"Hashes only  (fast, for textures_hd)", "hashes"} }, 0, {}, "rpcs3");
    add_option(SEC_RENDER_QUALITY, "texhd", "HD texture pack (textures_hd)",
               "Loads HD replacement textures from the textures_hd folder. Textures switch to HD a moment "
               "after they appear. Off is the PS3 look.",
               "RSX_TEXTURES_HD", { {"Off  (PS3 original)", ""}, {"On  (textures_hd)", "1"} }, 0, {}, "rpcs3");
    add_option(SEC_RENDER_QUALITY, "decals", "Longer-lasting bullet holes",
               "Bullet holes and scorch marks stay longer and more of them are kept (the PS3 keeps 512). "
               "Off is the PS3 look.",
               "R2_DECALS", { {"Off  (PS3 original)", ""}, {"x2", "2"}, {"x4", "4"}, {"x8", "8"} }, 0);
    add_option(SEC_RENDER_QUALITY, "hdui", "HD UI pack",
               "Uses the HD menu and HUD textures made with Saves & tools > Create HD UI pack.",
               "RSX_HD_UI", { {"Off", ""}, {"On  (mods\\hd_ui)", "1"} }, 0, {}, "rpcs3");
    add_option(SEC_RENDER_QUALITY, "objmv", "Object motion vectors",
               "Gives moving characters their own motion data for DLSS and FSR: less ghosting, but costs CPU "
               "time. Turn off if big fights slow down.",
               "RSX_DLSS_OBJMV", { {"Off", "0"}, {"On", "1"} }, 0, {}, "rpcs3");
    // VKR2Upscaler.cpp RSX_FSR_FX_REACTIVE: effect-draw coverage as FSR 3.1's reactive mask (remaster, opt-in)
    add_option(SEC_RENDER_QUALITY, "fsr_fxreactive", "FSR: steadier smoke and sparks (reactive mask)",
               "FSR only: reduces smearing on smoke, fire and sparks. Recommended: On.",
               "RSX_FSR_FX_REACTIVE", { {"Off", ""}, {"On", "1"} }, 0, {}, "rpcs3");
    // VKR2Upscaler.cpp r2cfg RSX_DLSS_PRESET (NVSDK_NGX_DLSS_Hint_Render_Preset, DLSS 310.x)
    add_option(SEC_RENDER_QUALITY, "dlsspreset", "DLSS preset",
               "Which DLSS model to use. Auto picks the best one for your GPU. K is sharpest; E and F are "
               "fastest on RTX 20 and 30 cards.",
               "RSX_DLSS_PRESET", { {"Auto", ""}, {"NVIDIA default", "default"}, {"K  (transformer)", "K"},
                                    {"M  (transformer 2, Performance)", "M"}, {"L  (transformer 2, Ultra Performance)", "L"},
                                    {"J  (transformer)", "J"}, {"E  (CNN, fast on RTX 20/30)", "E"}, {"F  (CNN)", "F"} },
               0, {}, "rpcs3");
    // r2rsx_bridge.cpp: g_cfg.video.texture_lod_bias, added to every texture's own bias (on top of the upscaler's)
    add_option(SEC_RENDER_QUALITY, "lodbias", "Texture detail (LOD bias)",
               "Makes distant textures sharper or softer. Sharper settings can shimmer in motion.",
               "R2_LOD_BIAS", { {"As the game", ""}, {"-0.5  (sharper)", "-0.5"}, {"-1  (sharpest)", "-1"},
                                {"+0.5  (softer)", "0.5"} }, 0, {}, "rpcs3");
    // SHADER CACHE (Performance page): VKGSRender.cpp preload_shaders. Not part of the recommendation.
    add_option(SEC_SHADERS, "precompile", "Compile shaders before playing",
               "Builds the shaders you have already seen before play starts, so they never stutter. Turn off "
               "only if your GPU driver crashes while compiling.",
               "PORT_SHADER_PRELOAD", { {"On", "1"}, {"Off", "0"} }, 0, {}, "rpcs3");
    add_option(SEC_SHADERS, "shaderthreads", "Shader compile threads",
               "How many CPU threads compile shaders at start-up. Auto is best for most PCs.",
               "R2_PRELOAD_BOOT_THREADS", { {"Auto", ""}, {"2", "2"}, {"4", "4"}, {"6", "6"}, {"8", "8"},
                                            {"12", "12"}, {"16", "16"} }, 0, {}, "rpcs3");
    // r2rsx_bridge.cpp apply_shader_defaults: RPCS3 "Async with Shader Interpreter"
    add_option(SEC_SHADERS, "shaderinterp", "Shader interpreter while compiling",
               "Draws objects whose shaders are still compiling with a slower method so nothing goes "
               "invisible. Rarely needed; Off is recommended.",
               "R2_SHADER_INTERP", { {"Off", ""}, {"On", "1"} }, 0, {}, "rpcs3");
    // VKRecordThread.cpp / VKSplit2.h / VKR2Upscaler.cpp pipe_split_mode: RSX_RECORD_THREAD, RSX_SPLIT2, RSX_PIPE_SPLIT
    // default to RSX_HELPER_THREADS (unset = on); each of them still wins when set in settings.bat by hand
    add_option(SEC_SHADERS, "helperthreads", "Renderer helper threads",
               "Spreads graphics work over more CPU cores for faster busy scenes. Turn off if you see "
               "flicker, missing objects or crashes.",
               "RSX_HELPER_THREADS", { {"On", ""}, {"Off", "0"} }, 0, {}, "rpcs3");
}

// PC-port behaviour (Display / Audio / Interface / Advanced pages, see launcher_cats.inc). Kept apart from register_options() (graphics).
static BOOL CALLBACK pc_mon_enum(HMONITOR m, HDC, LPRECT, LPARAM lp)
{
    auto* out = (std::vector<Choice>*)lp;
    MONITORINFOEXA mi; mi.cbSize = sizeof mi;
    char label[96];
    const int n = (int)out->size();               // 1-based: choice 0 is "Primary"
    if (GetMonitorInfoA(m, &mi))
        snprintf(label, sizeof label, "Monitor %d  (%ldx%ld%s)", n, mi.rcMonitor.right - mi.rcMonitor.left,
                 mi.rcMonitor.bottom - mi.rcMonitor.top, (mi.dwFlags & MONITORINFOF_PRIMARY) ? ", primary" : "");
    else snprintf(label, sizeof label, "Monitor %d", n);
    char num[8]; snprintf(num, sizeof num, "%d", n);
    out->push_back({ _strdup(label), _strdup(num) });
    return TRUE;
}
// Channels of the default playback device's shared-mode mix format (0 = unknown), so the speaker layout
// default follows the real output: Stereo on headphones / stereo speakers instead of always 5.1.
static int default_speaker_channels()
{
    const HRESULT ci = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    int ch = 0;
    IMMDeviceEnumerator* en = NULL;
    if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), NULL, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator), (void**)&en)) && en) {
        IMMDevice* dev = NULL;
        if (SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eConsole, &dev)) && dev) {
            IAudioClient* ac = NULL;
            if (SUCCEEDED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, NULL, (void**)&ac)) && ac) {
                WAVEFORMATEX* wf = NULL;
                if (SUCCEEDED(ac->GetMixFormat(&wf)) && wf) { ch = wf->nChannels; CoTaskMemFree(wf); }
                ac->Release();
            }
            dev->Release();
        }
        en->Release();
    }
    if (SUCCEEDED(ci)) CoUninitialize();
    return ch;
}
// Advanced page, TESTING groups (launcher_cats.inc): the switches of the fixes being tested in this build, so they
// can be turned off one by one without test .bat files, and the diagnostic logs (off by default). Fixes default to On.
static void register_testing_options()
{
    const std::vector<Choice> on_off0 = { {"On  (new fix)", ""}, {"Off  (old behaviour)", "0"} };
    // VKGSRender.cpp release_GCM_label RSX_HOSTLABEL_SYNC (drain the offloader before the host-label submit)
    add_option(SEC_PC, "t_waitflush", "Freeze fix: GPU helper-thread deadlock",
               "With Multithreaded RSX and Host GPU Labels on, the game could freeze for good (sound may go on). "
               "A host-label update was handed to the GPU helper thread behind a memory copy that hit renderer-"
               "watched memory; the renderer then waited for the label while the helper thread waited for the "
               "renderer. On: the renderer lets the helper thread finish its queue before handing over the label, "
               "as it already does for every other GPU submit. Off: the old behaviour (as RPCS3).",
               "RSX_HOSTLABEL_SYNC", on_off0, 0, {}, "rpcs3");
    // VKTextureCache.cpp texpool_lock RSX_TEXPOOL_LOCK (cached image pool changed only under m_cached_pool_lock)
    add_option(SEC_PC, "t_texpool_lock", "Crash fix: texture pool when video memory is full",
               "The game could crash (in the \"Vulkan Driver Manager\" thread) when video memory ran low. The renderer "
               "keeps a pool of spare texture images that the GPU helper thread refills whenever the GPU finishes a "
               "frame, while the renderer empties it when video memory is short; emptying it skipped the pool's lock, "
               "so both could change it at once and corrupt it. On: every change to the pool takes its lock. "
               "Off: the old behaviour (as RPCS3).",
               "RSX_TEXPOOL_LOCK", on_off0, 0, {}, "rpcs3");
    // VKR2Upscaler.cpp caustic_bias R2_CAUSTIC_BIAS (draws sampling the 256x256 caustic texture go into the DLSS bias mask)
    add_option(SEC_PC, "t_caustic_bias", "DLSS: underwater caustics flicker test  (test switch)",
               "Test switch for the flickering light pattern under water (medical bay). The pattern is re-drawn every "
               "frame; if DLSS blending it with earlier frames is the cause, On fixes it: draws that use the caustic "
               "texture also go into DLSS's effect mask (PORT_DLSS_BIAS_MASK, on by default), so DLSS uses the current "
               "frame there (the caustic projector passes, R2_CAUSTIC_BIAS_VALUE 1.0; opaque surfaces only with "
               "R2_CAUSTIC_BIAS_OPAQUE > 0, off by default since characters drawn over them later would keep the "
               "mark). Off: the old behaviour (default until tested).",
               "R2_CAUSTIC_BIAS", { {"Off  (old behaviour)", ""}, {"On  (test)", "1"} }, 0, {}, "rpcs3");
    // vkutils/device.cpp + memory.cpp RSX_MEM_PRIORITY (VK_EXT_memory_priority: render targets in high-priority VRAM blocks)
    add_option(SEC_PC, "t_mem_priority", "Fewer hitches when video memory is full",
               "When the game needs more video memory than the graphics card has (8 GB cards at high render scales), "
               "Windows moves some of it to system memory. It could pick the render targets the GPU draws into every "
               "frame, and the frame then stalled while they were moved back. On: render targets and depth buffers are "
               "marked high priority (VK_EXT_memory_priority), so Windows moves textures and other data first. Changes "
               "nothing in the picture; no effect on GPUs or drivers without the extension. Off: the old behaviour (as RPCS3).",
               "RSX_MEM_PRIORITY", on_off0, 0, {}, "rpcs3");
    // stubs.cpp r2_gov_hostwait R2_GOV_HOSTWAIT (governor's limiter-sleep pool entry -> host pacing wait)
    add_option(SEC_PC, "t_gov_hostwait", "Lights stay on at 30 fps  (prison lights popping)",
               "The game switches off its smaller dynamic lights while a frame takes more than 30 ms of processor "
               "time. On the PS3 the time the frame limiter waits is not counted; on PC the frame-rate pacing wait "
               "was, so at 30 fps (or any pace under about 33 fps) every frame looked slow and lamps in the Bay "
               "prison switched off and on. On: the pacing wait is not counted, as on the PS3. Off: the old "
               "behaviour.",
               "R2_GOV_HOSTWAIT", on_off0, 0);
    // r2_patches.cpp r2_lod_fov R2_FOV_LOD_FIX (LOD scale uses the unwidened FOV)
    add_option(SEC_PC, "t_fov_lod", "Ultrawide / wider FOV: objects keep their detail distance",
               "With an ultrawide screen (21:9, 32:9) or a wider field of view the port widens the camera, and the "
               "game's detail levels read that wider angle, so objects switched to their simpler versions and faded "
               "out nearer than at 16:9 (about 25 % nearer at 21:9). On: the detail-level distances use the game's "
               "own field of view, as at 16:9; what is drawn and culled is unchanged. No effect at 16:9 with the "
               "original field of view. Off: the old behaviour.",
               "R2_FOV_LOD_FIX", on_off0, 0);
    // stubs.cpp r2_pace_lock_div R2_PACE_LOCK (steady 30 fps cadence while a higher target is missed)
    // VKR2Upscaler.cpp om_lane_kick: RSX_LANE_PRIO (the objmv helper lane raised to rsx::thread's priority while it has work)
    add_option(SEC_PC, "t_lane_prio", "Faster busy scenes: graphics helper priority",
               "The graphics thread hands each object's motion-vector work to a helper thread and waits for it. The helper "
               "ran at normal priority, below the game's own threads, so in busy scenes (Bay area, 7000+ draws a frame) "
               "it was often pushed off its core and the graphics thread sat waiting for it. On: the helper is "
               "raised to the graphics thread's priority (above normal) while it has work, on processors with 8 or more threads. Off: normal priority, as before.",
               "RSX_LANE_PRIO", on_off0, 0, {}, "rpcs3");
    // VKR2Upscaler.cpp om_lane_join_slow: RSX_LANE_STEAL (a join runs a lane job the helper has not started)
    add_option(SEC_PC, "t_lane_steal", "Faster busy scenes: graphics thread does not wait for an idle helper",
               "Before each draw the graphics thread waits for the helper thread's motion-vector work on it. When the "
               "helper had not even started (asleep, waking up, or pushed off its core), the graphics thread spun "
               "until it did: in the Bay area that was up to 40% of the graphics thread's time. On: it does the work "
               "itself in that case (the same work, the same result). Off: it always waits, as before.",
               "RSX_LANE_STEAL", on_off0, 0, {}, "rpcs3");
    // VKR2Upscaler.cpp om_lane_kick / om_lane_join_slow: R2_OMLANE_INLINE_FALLBACK (test: per-frame inline fallback)
    add_option(SEC_PC, "t_omlane_inline", "Busy-scene test: stop waiting for a late graphics helper",
               "Test switch for busy scenes with DLSS object motion vectors. The graphics thread hands each object's "
               "motion-vector work to a helper thread and waits for it before the draw. When the helper is slow or "
               "pushed off its core, that wait can cost more than the helper saves. On: once the graphics thread has "
               "waited more than 0.5 ms in a frame (R2_OMLANE_INLINE_US), it does the rest of that frame's work itself "
               "(the same work, the same result); the next frame tries the helper again. Off: the old behaviour (default until tested).",
               "R2_OMLANE_INLINE_FALLBACK", { {"Off  (old behaviour)", ""}, {"On  (test)", "1"} }, 0, {}, "rpcs3");
    // VKR2Upscaler.cpp om_lane_main: R2_OMLANE_SPIN (test: the helper spins up to 2 ms mid-frame before it parks)
    add_option(SEC_PC, "t_omlane_spin", "Busy-scene test: keep the graphics helper awake during a frame",
               "Test switch for busy scenes with DLSS object motion vectors. The helper thread that does the "
               "motion-vector work goes to sleep after 0.2 ms without work, also in the middle of a frame, and then "
               "needs time to wake up for the next draw. On: during a frame it keeps waiting for work for up to 2 ms "
               "before it sleeps (it sleeps as before after the frame is shown). Uses a bit more processor time; the "
               "picture is unchanged. Off: the old behaviour (default until tested).",
               "R2_OMLANE_SPIN", { {"Off  (old behaviour)", ""}, {"On  (test)", "1"} }, 0, {}, "rpcs3");
    // VKSplit2.h join_slow: RSX_SPLIT2_STEAL (a join copies the transform-constant jobs the stage-2 worker has not started)
    add_option(SEC_PC, "t_split2steal", "No waiting for the constants helper",
               "The renderer hands each draw's shader constants to a helper thread to copy, but the game changes them "
               "again right after almost every draw, so the renderer often sat waiting for the helper to wake up and "
               "copy. On: the renderer copies whatever the helper has not started yet itself and only waits for the "
               "one copy already under way. Same data, same picture. Off: always wait for the helper, as before. "
               "Does nothing with Renderer helper threads Off.",
               "RSX_SPLIT2_STEAL", on_off0, 0, {}, "rpcs3");
    // RSXDrawCommands.cpp analyse_inputs_interleaved: RSX_VTX_LAYOUT_MEMO (keep the vertex stream grouping while its registers are unchanged)
    add_option(SEC_PC, "t_vtxlayoutmemo", "Reuse the vertex stream layout between draws  (performance, test)",
               "Before every draw the renderer works out again how the game's vertex streams are packed together, "
               "even when the game draws with exactly the same streams as the draw before. On: it keeps the previous "
               "answer while every setting it is worked out from is unchanged. Same data, same picture. Validate: also "
               "works it out again and reports any difference (for testing). Off: worked out at every draw, as before.",
               "RSX_VTX_LAYOUT_MEMO", { {"Off  (old behaviour)", ""}, {"On  (faster)", "1"}, {"Validate (test)", "2"} }, 0, {}, "rpcs3");
    // stubs.cpp r2_frame_period: R2_PACE_LATE (no wait for the next slot after a frame later than the locked step)
    add_option(SEC_PC, "t_pace_late", "Steady frame pacing: no extra wait after a very slow frame",
               "With steady frame pacing locked (30 fps at a 60 target), a late frame waited for the next 1/60 s slot. "
               "When a frame is later than a whole locked step (over 33 ms late at 60) the cadence is lost anyway, and "
               "that wait only added up to 16.7 ms (8 ms on average) to an already slow frame. On: such a frame goes "
               "straight on. Off: it waits for the slot, as before.",
               "R2_PACE_LATE", on_off0, 0);
    add_option(SEC_PC, "t_pace_lock", "Steady frame pacing when the PC can't hold the frame rate",
               "With the frame rate set above 30 (for example 60) and a scene that needs more than the frame time, "
               "frames used to come out unevenly (17 to 80 ms apart) and the game's physics ran 1, 2 or 3 steps a frame: "
               "microstutter, with or without frame generation. On: after a few missed frames the pace locks to half "
               "the target (30 fps at 60), every frame two refreshes and two physics steps as on the PS3, and goes back "
               "to the full rate after 2 seconds with room to spare. Off: the old behaviour.",
               "R2_PACE_LOCK", on_off0, 0);
    // stubs.cpp r2_pace_lock_div: R2_PACE_LOCK_FG (the lock stands aside while frame generation paces the base rate)
    add_option(SEC_PC, "t_pace_lock_fg", "Frame Generation: no 25 ms hitch from steady frame pacing",
               "With frame generation on, its own frame cap sets the game rate (about 0.95 x refresh / 2: 35 ms at 60 Hz). "
               "Steady frame pacing (R2_PACE_LOCK) then rounded every frame that cap delayed up to its 16.7 ms grid, so "
               "every ~10th game frame took 50 ms instead of 33 ms: a periodic hitch in the generated frames. On: the "
               "steady pacing stands aside while frame generation runs (it still works with frame generation off). "
               "Off: old behaviour.",
               "R2_PACE_LOCK_FG", { {"On  (fix)", ""}, {"Off  (old)", "0"} }, 0, {}, "rpcs3");
    // stubs.cpp r2_pace_lock_div: R2_PACE_LOCK_AVG (lock / release by the average frame work)
    add_option(SEC_PC, "t_pace_lock_avg", "Steady frame pacing: stay at 60 when the PC is just under it  (performance)",
               "Steady frame pacing locked to 30 after 3 slow frames in 16 and went back to 60 only after 2 seconds in "
               "which every frame had room to spare, so a PC doing 50-59 fps sat at a flat 30. On: it locks only when "
               "the average is under 45 fps and goes back when the 2-second average is above about 51. Off: old rule.",
               "R2_PACE_LOCK_AVG", { {"On  (fix)", ""}, {"Off  (old)", "0"} }, 0, {}, "rpcs3");
    // stubs.cpp r2_pace_lock_div: R2_PACE_LOCK_HOLD (release a 30 lock the PC cannot hold)
    add_option(SEC_PC, "t_pace_lock_hold", "Steady frame pacing: no 30 lock when the PC cannot hold 30  (performance)",
               "In the heaviest spots (about 30 fps) many frames missed the locked 30 fps slot and waited for the next "
               "refresh, so the game ran at 24 fps. On: such a lock is released and comes back once the PC has room "
               "again (Chicxulub 24 -> 33 fps). Off: old behaviour.",
               "R2_PACE_LOCK_HOLD", { {"On  (fix)", ""}, {"Off  (old)", "0"} }, 0, {}, "rpcs3");
    // ppu_loader.cpp ps3_indirect_call: one-flag fast dispatch (PPU_ICALL_FAST) and 2-way hit cache (PPU_ICALL_2WAY)
    add_option(SEC_PC, "t_icall_fast", "Faster game function calls  (performance)",
               "The game code calls about 9,000 of its functions a frame through tables. Each such call used to "
               "check about 15 debugging switches first. On: the switches are checked once at start-up and the "
               "call goes straight to the function. Same functions are called. Off: the old behaviour.",
               "PPU_ICALL_FAST", on_off0, 0);
    add_option(SEC_PC, "t_icall_2way", "Game function call cache with two slots  (performance)",
               "Each game thread remembers the functions it called recently. On: every cache slot holds two "
               "functions, so two often-used functions no longer push each other out and the long search runs "
               "less often. Same functions are called. Off: one function per slot (old).",
               "PPU_ICALL_2WAY", on_off0, 0);
    // VKPresent.cpp port_subopt_rebuild R2_SUBOPT_KEEP (VK_SUBOPTIMAL_KHR with an unchanged window: no swapchain rebuild)
    add_option(SEC_PC, "t_subopt_keep", "Keep presenting when a notification or overlay appears",
               "When Windows shows a notification, the volume overlay or another overlay, the graphics driver can report "
               "the window picture as no longer ideal although its size has not changed. The renderer then rebuilt the "
               "window picture, which waits for the graphics card (a hitch). On: it keeps presenting and rebuilds only when "
               "the window size changed, or if the report lasts 240 frames in a row. Off: the old behaviour (as RPCS3).",
               "R2_SUBOPT_KEEP", on_off0, 0);
    // ProgramStateCache.h / VKPipelineCompiler.cpp R2_PIPE_KEY_NORM (one pipeline per draw state that renders the same)
    add_option(SEC_PC, "t_pipe_norm", "Fewer shader freezes  (pipeline sharing)",
               "Short freezes the first time a scene, enemy or effect shows up. Many of the graphics pipelines built "
               "during play differ from an existing one only in settings the GPU ignores for that draw (for example "
               "blend factors with blending off, stencil values with the stencil test off). On: those draws share the "
               "existing pipeline instead of building another. Off: the old behaviour.",
               "R2_PIPE_KEY_NORM", on_off0, 0);
    // VKPipelineCompiler.cpp R2_PIPE_CACHE_AUTOSAVE (driver pipeline cache saved during play)
    add_option(SEC_PC, "t_pipe_save", "Keep shaders built during play",
               "The driver's shader cache was only saved after the start-up preload, never at exit, so shaders built "
               "while playing were built again from scratch at the next start. On: the cache is also saved in the "
               "background during play, after a batch of new shaders and when no shader was built for 20 s (at most "
               "every 5 minutes). Off: the old behaviour.",
               "R2_PIPE_CACHE_AUTOSAVE", on_off0, 0);
    // VKR2Preload.cpp r2seed (port_r2seed.h): PORT_SHADER_RECORD, for scripts\make_shader_seed.ps1
    add_option(SEC_PC, "t_shader_record", "Record shaders built during play (for the shared list)",
               "For building the shared shader list. On: every graphics pipeline the game uses in play that a new "
               "player's start-up preload would not have is added once to shadercache\\recorded_pipelines.txt (shader "
               "hashes, render state and the level; no shader code), and logs\\run.log gets a one-line summary per "
               "level. Send that file to the developers, or merge it with scripts\\make_shader_seed.ps1. Off: nothing "
               "is recorded.",
               "PORT_SHADER_RECORD", { {"Off", ""}, {"On  (writes shadercache\\recorded_pipelines.txt)", "1"} }, 0, {}, "rpcs3");
    // VKPipelineCompiler.cpp / VKDraw.cpp R2_PIPE_DYN_STATE (VK_EXT_extended_dynamic_state)
    add_option(SEC_PC, "t_pipe_dyn", "Fewer shader freezes: dynamic state  (try)",
               "On: culling, depth test and stencil settings are set per draw instead of being part of each graphics "
               "pipeline, so fewer pipelines have to be built during play. The first start with it On (and the first "
               "start after turning it Off again) takes longer on \"Compiling shaders\" once. Report any missing, "
               "see-through or flickering surfaces. Off: the normal setting.",
               "R2_PIPE_DYN_STATE", { {"Off  (normal)", ""}, {"On  (try)", "1"} }, 0);
    // VKR2Gfx.cpp RSX_FX_SMAP_SKIP (R3 issue #41 counterpart)
    add_option(SEC_PC, "t_fxsmap", "Dark characters fix  (effects resolution)",
               "Characters (soldiers, squad mates, bodies) turning nearly black in sunlight with Effects resolution set "
               "to Full (all). On: small effect images that share memory with a shadow map stay at the normal scale, so "
               "the light passes read the shadow map correctly. Off: the old scaling (the dark characters can come back).",
               "RSX_FX_SMAP_SKIP", { {"On  (fix)", ""}, {"Off  (old)", "0"} }, 0, {}, "rpcs3");
    // VKR2Gfx.cpp RSX_FX_SMAP_ALL (half-size effect / 4-sample targets over shadow-map memory)
    add_option(SEC_PC, "t_fxsmap_all", "Dark clothes fix  (half-size effects)",
               "Soldiers' clothes or bodies nearly black in sunlight (The Bay) with Effects resolution Full or Original, "
               "or with the Dark characters fix already on. On: half-size effect images and 4-sample images that share "
               "memory with a shadow map also stay at the normal scale. Off: only the quarter-size ones (the old fix).",
               "RSX_FX_SMAP_ALL", { {"On  (fix)", ""}, {"Off  (old)", "0"} }, 0, {}, "rpcs3");
    // VKR2Gfx.cpp RSX_FX_SMAP_SURF (every scaled surface of a half-size / 4-sample bind checked for shadow-map overlap)
    add_option(SEC_PC, "t_fxsmap_surf", "Dark clothes fix 2  (Malikov)",
               "Dr. Malikov's uniform (The Bay) or other characters' clothes still nearly black with the two dark fixes "
               "above on. On: the depth buffer and every colour image of a scaled half-size or 4-sample pass are checked "
               "for shared shadow-map memory, not only the first colour image. Off: the old check.",
               "RSX_FX_SMAP_SURF", { {"On  (fix)", ""}, {"Off  (old)", "0"} }, 0, {}, "rpcs3");
    // r2_pcextra.cpp R2_MALIKOV_TEX (malikov_upper_bod / lower_bod materials -> the shipped 1024 textures; hook in tools/hooks/r2.json)
    add_option(SEC_PC, "t_malikov_tex", "Dark clothes fix 3  (Malikov uniform)",
               "Dr. Malikov's uniform black (The Bay, Badlands, Iceland). The game's uniform materials name 2048x2048 "
               "textures that are not on the disc, so the uniform gets no colour. On: they use the 1024x1024 uniform "
               "textures that ship with the game (the ones his hands, badge and shoes already use). Changes only the "
               "game's memory, not the game files. Off: as the game data says.",
               "R2_MALIKOV_TEX", { {"On  (fix)", ""}, {"Off  (old)", "0"} }, 0);
    // rsx_cache.h / VKR2Preload.cpp R2_PIPE_RECENT (recent pipeline working set first)
    add_option(SEC_PC, "t_pipe_recent", "Faster start: recent shaders first  (try)",
               "\"Compiling shaders\" at start links every pipeline in the shader cache before the game starts, which "
               "takes minutes after a driver update or on AMD. On: the game remembers which pipelines were used most "
               "recently; only that many are linked before the game starts, the rest in the background while playing "
               "(something new may be missing for a moment, or freeze briefly, until it is ready). The first start "
               "with it On only records the list. Off: the normal setting.",
               "R2_PIPE_RECENT", { {"Off  (normal)", ""}, {"1000 most recent", "1000"}, {"2000 most recent", "2000"} }, 0);
    // VKGSRender.cpp R2_PIPE_COLD_SKIP (sync shader mode: skip plain opaque draws while their pipeline builds)
    add_option(SEC_PC, "t_pipe_cold", "Fewer shader freezes: build in background  (try)",
               "With the normal (sync) shader setting the game freezes for 50-300 ms whenever a new pipeline is "
               "built. On: for plain solid scenery and characters only, the pipeline is built in the background and "
               "that object is not drawn until it is ready (it pops in a few frames late instead of a freeze). "
               "Shadows, see-through effects, post-processing, HUD and visibility tests still wait. Off: the normal setting.",
               "R2_PIPE_COLD_SKIP", { {"Off  (normal)", ""}, {"On  (try)", "1"} }, 0);
    add_option(SEC_PC, "t_heli_pingpong", "Helicopter VHS-glitch fix",
               "With DLSS / FSR / XeSS on, the helicopter ride flickered with horizontal 'VHS' bands and jumps, because "
               "the upscaler kept switching between two pictures of the scene. On holds the first choice. Off: the old "
               "switching (the glitch may come back).",
               "RSX_AA_SCENE_PINGPONG", on_off0, 0);
    add_option(SEC_PC, "t_occ_cull_hold", "Squad-mate blink fix  (#28)",
               "A companion standing against a wall could vanish for 2-3 frames, because its visibility test sat right "
               "at the game's pixel threshold. On: anything seen in the last 4 frames stays drawn (flares unchanged). "
               "Off: the game's own result every frame.",
               "R2_OCC_CULL_HOLD", on_off0, 0);
    add_option(SEC_PC, "t_occ_glare_slot", "Leviathan light flashing fix  (#34)",
               "Lights on moving things (like the giant Leviathan in Chicago) flashed on and off when a visibility "
               "result came in late, because each frame the light was at a new spot. On: such a light keeps its result "
               "from up to 2 frames ago. Off: the old behaviour (the flashing may come back).",
               "R2_OCC_LATE_GLARE_SLOT", on_off0, 0);
    add_option(SEC_PC, "t_occ_objpoint", "Leviathan vanishing fix  (#34)",
               "When a visibility result came in late, the per-object visibility test could answer 'not visible' and "
               "the giant Leviathan in Chicago (and other objects) skipped a frame, which looked like flicker. "
               "On: such an object is drawn on that frame. Off: the old behaviour.",
               "R2_OCC_LATE_OBJPOINT", on_off0, 0);
    // RSXZCULL.cpp r2_occ_aa_samples: RSX_OCC_AA_SAMPLES
    add_option(SEC_PC, "t_occ_aa_samples", "Exact visibility counts without MSAA  (RPCS3 accuracy)",
               "The PS3 counts visibility tests in anti-aliasing samples (2 or 4 per pixel). With DLSS / FSR / XeSS "
               "(or MSAA off) the counts came out at half or a quarter of the PS3's, so small lights and characters "
               "near the game's visibility threshold were hidden too early. On: counts in PS3 samples. Off: the old counts.",
               "RSX_OCC_AA_SAMPLES", { {"On  (accurate, default)", ""}, {"Off  (old)", "0"} }, 0);
    // VKDraw.cpp: RSX_LOD_EXACT
    add_option(SEC_PC, "t_lod_exact", "Exact texture detail levels  (RPCS3 accuracy)",
               "The PS3 sets a texture's detail-level bias in 1/256 steps. RPCS3's Vulkan renderer rounded it to "
               "half steps, and a texture without detail levels drawn smaller than its size always used its "
               "close-up filter. On: the PS3's bias steps and filters. Off: the old rounding.",
               "RSX_LOD_EXACT", { {"On  (accurate, default)", ""}, {"Off  (old)", "0"} }, 0);
    // VKHelpers.cpp: RSX_QUERY_INPASS
    add_option(SEC_PC, "t_query_inpass", "Fewer render pass breaks at visibility tests  (GPU speed)",
               "Strict rendering also ended the GPU's render pass at every visibility (occlusion) test, "
               "hundreds of times per frame in busy scenes, which costs most at high resolution scale. That is "
               "a workaround for one mobile driver, not an accuracy setting. On: tests run inside the open pass "
               "(as RPCS3); each test is closed and resumed at a pass end, as the GPU rules require. Same "
               "picture, same visibility counts. Off: the old pass breaks.",
               "RSX_QUERY_INPASS", on_off0, 0);
    add_option(SEC_PC, "t_reflex_auto", "Skip Reflex wait when the game already waits  (frame rate)",
               "With frame generation / Reflex on, the game paused 6-8 ms at the start of every frame for Reflex, "
               "even in frames where it then also waited for the graphics side. On: that pause is skipped while "
               "the game is already waiting on the graphics side anyway. Same picture. Off: Reflex pauses every frame.",
               "R2_REFLEX_SLEEP_AUTO", on_off0, 0);
    add_option(SEC_PC, "t_occ_precise_hot", "Send awaited visibility checks to the GPU sooner  (frame rate)",
               "The visibility checks the game waited for in the last frames are now handed to the GPU as soon as "
               "they are recorded instead of later in a batch, so the game waits less for their answers. Same "
               "picture. Off: the old timing.",
               "RSX_OCC_PRECISE_HOT", on_off0, 0);
    add_option(SEC_PC, "t_zcull_find", "Faster occlusion checks  (Chicxulub)",
               "Speeds up the renderer thread in busy scenes such as Chicxulub Hut A: it no longer searches the whole "
               "list of pending visibility tests when the answer is already known. Same picture. Off: the old search.",
               "RSX_ZCULL_FIND_FAST", on_off0, 0);
    add_option(SEC_PC, "t_zcull_retire", "Faster occlusion clean-up  (Chicxulub)",
               "Speeds up the renderer thread in busy scenes: finished visibility tests are removed from the front of "
               "the list instead of moving the whole list each time. Same picture. Off: the old way.",
               "RSX_ZCULL_RETIRE_FAST", on_off0, 0);
    // vkutils/device.cpp (patch): RSX_VK_PUSH_DESC, on since 0.3.0 (RPCS3 #19384 idea)
    add_option(SEC_PC, "t_pushdesc", "Cheaper texture binding per draw  (performance)",
               "The renderer hands each draw's textures to the GPU driver directly instead of first filling a "
               "descriptor set from a pool. On since 0.3.0; same picture. Off: the pool, as in older versions "
               "(try it if you see wrong or flickering textures).",
               "RSX_VK_PUSH_DESC", on_off0, 0);
    add_option(SEC_PC, "t_occ_kick_ab", "Occlusion kick A/B test  (Chicxulub, test aid)",
               "For a speed comparison only: every 30 s the game switches between three settings of when the renderer "
               "sends its work to the GPU early (384, 0, 2048) and writes the fps of each to logs\\run.log as "
               "'[occ] kick A/B round' lines. Play 3-4 minutes in one place. Off: the normal setting (384).",
               "RSX_OCC_KICK_AB", { {"Off", ""}, {"On  (writes to the log)", "384,0,2048"} }, 0);
    add_option(SEC_PC, "t_hk_zcull", "Fewer occlusion re-checks on the renderer thread",
               "The renderer thread's 1 ms check for occlusion work to send early remembers when it can next be due "
               "and skips the queue scan until then, instead of thousands of times a frame. Same picture. Off: check "
               "every time, as before.",
               "RSX_HK_ZCULL_FAST", on_off0, 0);
    // RSXZCULL.cpp r3_on_cb_submitted (RSX_ZCULL_HINT_COALESCE, port of R3 1eae6cb): queries already sent by an ordinary submit are not hinted again
    add_option(SEC_PC, "t_zcullhint", "Fewer early visibility-result sends  (performance)",
               "The renderer sends occlusion checks the game reads to the graphics card early, which ends and sends "
               "the command buffer being recorded. It did not notice when an ordinary send had already taken a check "
               "along, so it could send a nearly empty command buffer once more. Now it does. Same checks, same "
               "results, nothing waits longer. Off: as before.",
               "RSX_ZCULL_HINT_COALESCE", on_off0, 0);
    add_option(SEC_PC, "t_gx_diag", "Skip unused per-draw diagnostics",
               "The graphics hook that runs on every draw skips its depth / shadow diagnostic code when no diagnostic "
               "log is switched on. Same picture. Off: the old code runs on every draw.",
               "RSX_GX_DIAG_FAST", on_off0, 0);
    add_option(SEC_PC, "t_hk_tick", "Renderer housekeeping interval  (experimental)",
               "How often the renderer thread does its full housekeeping (occlusion, labels, memory transfers). 128 "
               "does it half as often to save CPU time; urgent work is still done at once. Not yet tested in game. "
               "64: as before.",
               "RSX_HK_TICK", { {"64  (as before)", ""}, {"128  (experimental)", "128"} }, 0);
    add_option(SEC_PC, "t_tex_expiry", "Cheaper texture check per draw",
               "Saves a little renderer-thread time on every draw by spotting render targets with a flag instead of a "
               "slow type check. Same picture. Off: the old check.",
               "RSX_TEX_EXPIRY_FAST", on_off0, 0);
    add_option(SEC_PC, "t_ocean_native", "Faster ocean water",
               "The ocean's wave calculation (its FFT) runs as native PC code (3-4x faster), checked against the "
               "original code as it runs. Off: those parts run the translated PS3 code again (the other native water "
               "parts stay on).",
               "R2_NATIVE_JOBS_MASK", { {"On  (new fix)", ""}, {"Off  (old behaviour)", "0x7F"} }, 0);
    add_option(SEC_PC, "t_llpoll_park", "Idle SPU sleeps  (experimental)",
               "One emulated SPU re-reads an empty job queue millions of times a second, using most of a CPU core. On: "
               "it sleeps until work arrives (at most 0.2 ms). Should free a core. Off: it spins as before.",
               "SPU_LLPOLL_PARK", { {"On  (new, experimental)", "1"}, {"Off  (old behaviour)", ""} }, 0);
    add_option(SEC_PC, "t_jobfill", "Native SPU memory fill  (performance, experimental)",
               "One emulated SPU spends a lot of time filling memory 16 bytes at a time. On: a PC routine does the "
               "same fill in one go (it checks itself against the original code and turns itself off if they ever "
               "differ). Off: the translated PS3 code runs as before.",
               "R2_NATIVE_JOBS_FILL", { {"Off  (old behaviour)", ""}, {"On  (new, experimental)", "1"} }, 0);
    add_option(SEC_PC, "t_jobdelay", "SPU job wait: give the core back  (performance, experimental)",
               "Two SPU jobs wait by counting down in a tight loop, keeping a CPU core busy for nothing. On: that "
               "wait lets the processor run other threads (such as the game thread) for about the same time. Off: "
               "they spin as before.",
               "R2_NATIVE_JOBS_DELAY", { {"Off  (old behaviour)", ""}, {"On  (new, experimental)", "1"} }, 0);
    add_option(SEC_PC, "t_jobc91a", "Native SPU water-grid job  (performance, experimental)",
               "The second-heaviest SPU job (a water job) spends a sixth of its time marking a grid of cells one "
               "by one. On: a PC routine marks 8 cells at a time with the same result (it checks itself against "
               "the original code and turns itself off if they ever differ). Off: the translated PS3 code runs as before.",
               "R2_NATIVE_JOBS_C91A", { {"Off  (old behaviour)", ""}, {"On  (new, experimental)", "1"} }, 0);
    // cellSpurs.c spurs_crit_boost_busy + stubs.cpp r2_crit_watch: R2_SPU_CRIT_PRIO (test, default off)
    add_option(SEC_PC, "t_spu_crit_prio", "SPU job priority while the game waits  (performance, test)",
               "When the game's main thread stops to wait for an SPU job (the particle job, up to 17-30 ms a frame on a "
               "busy PC), the SPU worker thread running it is raised to high priority until that job returns, so other "
               "programs and threads can't push it off its core. Only thread scheduling changes, not the results. "
               "Off: normal priority, as before.",
               "R2_SPU_CRIT_PRIO", { {"Off  (old behaviour)", ""}, {"On  (new, test)", "1"} }, 0);
    add_option(SEC_PC, "t_usleep_hold", "Main thread waits for SPU jobs in one go  (experimental)",
               "The main thread's wait for SPU jobs stays asleep (re-checking every 0.128 ms itself) instead of going "
               "back to the game after every 0.128 ms. Less CPU churn. Off: the old short waits.",
               "PS3_USLEEP_WATCH_HOLD_US", { {"On  (up to 2 ms)", "2000"}, {"On  (up to 5 ms)", "5000"},
                                             {"Off  (old behaviour)", ""} }, 0);
    add_option(SEC_PC, "t_evq_destroy", "Safe event-queue shutdown  (upstream fix)",
               "Fewer rare hangs and crashes at level changes and loading: an event queue is shut down only after the "
               "threads still waiting on it have been released. Off: the old immediate shutdown.",
               "PS3_EVQ_DESTROY_LEGACY", { {"On  (new fix)", ""}, {"Off  (old behaviour)", "1"} }, 0);
    add_option(SEC_PC, "t_lockline_sleep", "SPU lock wait sleeps  (upstream fix)",
               "A thread that waits more than about 1 ms for an SPU memory lock sleeps instead of spinning, so the "
               "thread holding the lock gets a CPU core. Fewer short stalls. Off: it keeps spinning.",
               "SPU_LOCKLINE_SLEEP", on_off0, 0);
    // spu_channels.c spu_overlay_note_get: a small SPU DMA read checks only the 4 address-matched code entries, not all 34 (SPU_OVL_GET_FAST)
    add_option(SEC_PC, "t_ovlget_fast", "Faster SPU memory reads  (performance, test)",
               "Every time an SPU job reads memory (about 16,000 times a frame), the port checks whether the read "
               "brought in code it knows. Small reads can only be one of 4 known code blocks, but every one of the 34 "
               "was checked. Now only those 4 are. Same result, less SPU time. Off: all 34 are checked, as before.",
               "SPU_OVL_GET_FAST", { {"On  (faster)", ""}, {"Off  (old behaviour)", "0"} }, 0);
    add_option(SEC_PC, "t_spurs_poll", "Missed SPU wake-up costs 2 ms, not 1 s  (upstream fix)",
               "When an SPU task misses its wake-up signal it looks again after 2 ms instead of 1 second, so a missed "
               "wake-up no longer freezes the game for a second. Off: the old 1 s.",
               "PS3RECOMP_SPU_SIGNAL_POLL_MS", { {"On  (new fix)", ""}, {"Off  (old behaviour)", "1000"} }, 0);
    // ppu_sysprx.cpp lwm_try/lwm_acquire/lwm_release (ps3recomp #577 / #822)
    add_option(SEC_PC, "t_lwmutex", "Faster game locks  (upstream, performance)",
               "The small locks the game takes many times a frame no longer call into Windows when no other thread "
               "holds them, and a freed lock goes to the thread that has waited longest. Off: the old Windows "
               "semaphore for every lock.",
               "PS3_LWMUTEX_ATOMIC", on_off0, 0);
    add_option(SEC_PC, "t_levelpoll", "Shorter pause when a level starts  (loading)",
               "When a level starts, the game checks every 100 ms whether it may go on. It now notices within "
               "1 ms, which cuts up to about 0.1 s from the stall at level start. Off: the old 100 ms checks.",
               "PS3_USLEEP_POLL", on_off0, 0);
    // vm_native.cpp memory_protect: no VirtualQuery precheck (RSX_MM_FAST_PROTECT)
    add_option(SEC_PC, "t_mmfast", "Faster memory protection on the renderer  (performance)",
               "The renderer no longer asks Windows for a memory area's current protection before changing it. That "
               "question can take up to a millisecond for a large area, which slowed the renderer thread when render "
               "targets and textures change. Off: the old check first.",
               "RSX_MM_FAST_PROTECT", on_off0, 0);
    // MM.cpp mm_flush(addr) / mm_protect(rw): apply only the queued protections a fault needs (RSX_AV_MM_EXACT)
    add_option(SEC_PC, "t_avmmexact", "Fewer game pauses on renderer-watched memory  (performance, test)",
               "When the game writes to memory the renderer watches, the game thread first applied every waiting "
               "memory-protection change up to the one for that page, often dozens of unrelated ones. It now applies "
               "only the changes for that page (and older ones that overlap them); the rest are still applied by the "
               "renderer's helper thread, in order. Off: the old behaviour.",
               "RSX_AV_MM_EXACT", { {"Off  (old behaviour)", ""}, {"On  (fewer pauses)", "1"} }, 0);
    // VKDraw.cpp load_texture_env: keep a render-target texture unit whose registers and surface are unchanged (R2_TEX_RT_REUSE)
    add_option(SEC_PC, "t_texrtreuse", "Reuse render-target textures between draws  (performance, test)",
               "When the game sets a texture that is one of its own rendered images (shadows, glow, blur) to the same "
               "values again, the renderer looked it up again from scratch every draw. It now keeps the previous answer "
               "when nothing about that image changed. Self-checked: every 64th reuse is compared with the full lookup "
               "and the reuse turns itself off on any difference. Validate: always does the full lookup and only "
               "reports differences (for testing). Off: the full lookup every time, as before.",
               "R2_TEX_RT_REUSE", { {"Off  (old behaviour)", ""}, {"On  (faster, self-checked)", "1"}, {"Validate (test)", "2"} }, 0);
    // texture_cache.cpp buffered_section::fast_hash_internal: 4-lane hash (R2_TEX_HASH_FAST, default on since perf-r2-pushdelta)
    add_option(SEC_PC, "t_texhashfast", "Faster small-texture change check  (performance, test)",
               "Small textures (under 4 KB) are checked for changes by reading them through a checksum on every use. "
               "The checksum now runs four streams side by side, about twice as fast. Same detection of changes. "
               "Off: the old one-stream checksum.",
               "R2_TEX_HASH_FAST", { {"On  (faster)", ""}, {"Off  (old behaviour)", "0"} }, 0);
    // vkutils/data_heap.cpp: Resizable BAR placement of the per-draw heaps (RSX_REBAR_RINGS)
    add_option(SEC_PC, "t_rebar_rings", "Resizable BAR for per-draw data  (performance, test)",
               "With Resizable BAR on (the whole video memory visible to the processor), the vertex, index and constant "
               "data of every draw is written straight into video memory, so the graphics card no longer reads it "
               "across the PCIe bus each frame. 'Also texture uploads' does the same for new textures. Same picture. "
               "Each buffer moves only while Windows reports room for it in video memory (with 768 MB or more to spare); "
               "otherwise, and without Resizable BAR, it stays where it was. Off: only the small constant buffers use it (old).",
               "RSX_REBAR_RINGS", { {"Off  (old)", ""}, {"On  (per-draw data)", "1"}, {"On  (also texture uploads)", "2"} }, 0);
    // VKProgramPipeline.cpp descriptor_table_t::r2_push: push only the changed slots (R2_PUSH_DELTA, needs RSX_VK_PUSH_DESC on; default on since perf-r2-pushdelta)
    add_option(SEC_PC, "t_pushdelta", "Send only changed textures per draw  (performance, test)",
               "With Cheaper texture binding per draw On, the renderer handed all of a draw's textures and buffers to "
               "the GPU driver again even when only one or two had changed since the previous draw. It now hands over "
               "only the changed ones; the driver keeps the rest. Same picture. Off: all of them every draw, as before.",
               "R2_PUSH_DELTA", { {"On  (faster)", ""}, {"Off  (old behaviour)", "0"} }, 0);
    // VKDraw.cpp r3_rtr_same / R2_TEX_RT_REUSE eligibility, VKProgramPipeline.cpp r2_push (R2_TEXFLICKER_FIX)
    add_option(SEC_PC, "t_texflicker", "Texture flicker fix for the reuse / changed-texture tests",
               "Fixes two of the test switches above. 'Reuse render-target textures between draws' compared leftover "
               "memory in its self-check, so it found a false difference and switched itself off in the first frame; "
               "it now compares only what the shader uses, and it never reuses a multisampled image. 'Send only changed "
               "textures per draw' now keeps its own list of the textures changed since the last hand-over, so nothing "
               "else can clear it and leave a stale texture on a draw. Off: the old checks.",
               "R2_TEXFLICKER_FIX", { {"On  (fix)", ""}, {"Off  (old)", "0"} }, 0, {}, "rpcs3");
    // VKQueryPool.cpp allocate_query: no occlusion-query slot is begun twice in one pool lifetime (R2_QUERY_FRESH)
    add_option(SEC_PC, "t_query_fresh", "Flicker fix: fresh visibility-check slots",
               "Visibility checks (which decide if lights and objects are drawn) reused a GPU result slot without "
               "clearing it. A quick read could then return the slot's previous answer, so for one frame some lighting or "
               "surfaces (walkway undersides, ceilings) were skipped or drawn wrong. On: a slot is never reused before it "
               "is cleared. Off: the old slot reuse.",
               "R2_QUERY_FRESH", { {"On  (fix)", ""}, {"Off  (old)", "0"} }, 0, {}, "rpcs3");
    // port_display_sync.h pds_below_min_real: refresh / k within 2% of the 30 fps minimum (PORT_PACING_REFRESH_TOL)
    add_option(SEC_PC, "t_pacing_tol", "Steady 30 fps step-down on 60 Hz screens",
               "On a screen without working G-Sync / FreeSync, a PC that can't hold 60 fps is stepped down to a steady "
               "30 (each frame two refreshes). The screen's measured refresh rate wanders a little (59.9 instead of 60), "
               "so 30 came out a hair under 30 and was refused: the game flipped back to 60 after each step-down, "
               "switching between 60 and 30 every few seconds (uneven game steps, e.g. elevators bouncing). On: a "
               "refresh within 2% counts. Off: the old check.",
               "PORT_PACING_REFRESH_TOL", { {"On  (fix)", ""}, {"Off  (old)", "0"} }, 0);
    // cellAudio.c / audio_limit.h: the output limiter's gain stays continuous (AUDIO_LIMIT_SMOOTH)
    add_option(SEC_PC, "t_audio_limit_smooth", "Audio crackle fix: smooth loudness limiter",
               "In loud scenes (explosions, a movie's bass, surround sound folded into stereo) the volume limiter "
               "turned the sound down in a jump at the start of each 5 ms block, again and again while it was "
               "working: a train of clicks that sounds like crackle. On: the volume glides down and up smoothly "
               "(one short step only where a loud sound starts suddenly) and nothing clips. Off: the old jumps.",
               "AUDIO_LIMIT_SMOOTH", { {"On  (fix)", ""}, {"Off  (old)", "0"} }, 0);
    // cpu_profile.inc PORT_MAIN_PRIO: the main guest thread at the RSX thread's priority (>= 8 logical CPUs)
    add_option(SEC_PC, "t_mainprio", "Main game thread priority  (performance)",
               "On processors with 8 or more threads the graphics thread and the game's helper threads already run "
               "at a raised Windows priority, but the main game thread, which every frame waits on, did not, so "
               "on 8 to 12 thread processors it could lose its core to the helpers for a moment. On: the main "
               "thread gets the same raised priority as the graphics thread (never above it), and while it waits "
               "for a helper it still lets that helper run. Off: normal priority, as before.",
               "PORT_MAIN_PRIO", { {"On  (fix)", ""}, {"Off  (old)", "0"} }, 0);
    // rsx_null_backend.c / rsx_d3d12_backend.c: SetThreadExecutionState keep-awake request (PORT_KEEP_AWAKE)
    add_option(SEC_PC, "t_keepawake", "Keep the PC awake while playing",
               "Windows is told the game is in use, so the PC does not go to sleep and the screen does not turn off during cutscenes or while playing with a controller only. Cleared when the game closes. Off: Windows' own sleep and screen timers apply while the game runs.",
               "PORT_KEEP_AWAKE", { {"On", ""}, {"Off", "0"} }, 0);
    // VKR2Upscaler.cpp r2_fxq_flush: effect-mask redraws recorded together in one side pass (R2_FX_MASK_BATCH)
    add_option(SEC_PC, "t_fx_mask_batch", "Fewer render passes for effect masks  (performance, test)",
               "For the DLSS effect mask, every smoke, spark or muzzle-flash draw was drawn a second time into the mask "
               "right after itself, which split the scene drawing in two each time (about 30 effects per frame, two extra "
               "render-pass breaks each). On: those mask draws are collected and drawn together just before the next draw "
               "that changes the depth, or when the scene drawing ends. Same mask, same picture. Off: one by one (old).",
               "R2_FX_MASK_BATCH", { {"Off  (old behaviour)", ""}, {"On  (faster)", "1"} }, 0);
    // VKGSRender.cpp on_begin_conditional_rendering: occlusion results copied in batches per slot (R2_COND_BATCH, default on since perf-r2-pushdelta)
    add_option(SEC_PC, "t_cond_batch", "Fewer render passes for hidden-object checks  (performance, test)",
               "Objects the game draws only when an earlier visibility check passed made the renderer stop the "
               "scene drawing, copy that one check result and start again: about 60 times per frame in Igloo. "
               "On: all finished check results are copied together in one stop, and later objects use their copy. "
               "Same results, same picture. Off: one stop per object (old).",
               "R2_COND_BATCH", { {"On  (faster)", ""}, {"Off  (old behaviour)", "0"} }, 0);
    // RSXFIFO.cpp run_FIFO + port_fifo_direct.h: settings-only command packets written straight into the renderer state (R2_FIFO_DIRECT)
    // default on since wip/r2-fifo-direct-on (new key: a saved t_fifo_direct= was the old default Off); R2_FIFO_DIRECT_GUARD self-check
    add_option(SEC_PC, "t_fifo_direct2", "Direct renderer command path  (performance, test)",
               "Most of the game's graphics command packets only store a setting. On: such a packet is written "
               "straight into the renderer's state in one step, and the renderer goes straight on to the next packet "
               "when its main loop has nothing else to do. Every other command takes the normal path, and one packet in "
               "256 is checked against it (the direct path turns itself off if they ever differ). Off: every "
               "packet goes through the full command reader (old behaviour).",
               "R2_FIFO_DIRECT", { {"On  (faster)", ""}, {"Off  (old behaviour)", "0"} }, 0);
    // RSXFIFO.cpp run_FIFO: next command packet read without the rsx::thread loop round trip (R2_FIFO_CHAIN, from R3)
    add_option(SEC_PC, "t_fifo_chain", "Read renderer commands in one go  (performance)",
               "The renderer reads the game's graphics commands one small packet at a time (about 100,000 per frame in "
               "busy scenes) and went back through its main loop after each one, even when that loop had nothing to "
               "do. On: it goes straight on to the next packet in that case (R3 has done this for a long time). Same "
               "commands in the same order. Off: back through the main loop after every packet (old).",
               "R2_FIFO_CHAIN", { {"On  (faster)", ""}, {"Off  (old)", "0"} }, 0);
    // RSXFIFO.cpp run_FIFO: handlers that would return at once for an unchanged value are not called (R2_METHOD_SAME_SKIP, from R3)
    add_option(SEC_PC, "t_same_skip", "Skip unchanged renderer settings  (performance)",
               "About a third of the game's graphics commands set a value that is already set. For a list of settings "
               "(blend, colour mask, stencil, face, surface format and a few more) the renderer's handler only checks "
               "that and returns. On: that call is left out (R3 has done this for a long time). Same result. Off: the "
               "handler is always called (old).",
               "R2_METHOD_SAME_SKIP", { {"On  (faster)", ""}, {"Off  (old)", "0"} }, 0);
    // ProgramStateCache.h ucode MRU + VKGSRender.cpp RSX_PIPE_MEMO_MRU: shader / pipeline lookups after a program switch (R2_PROG_MRU, from R3)
    add_option(SEC_PC, "t_prog_mru", "Faster shader lookups  (performance)",
               "When the game switches to another shader (about 300 times per frame in busy scenes), the renderer hashed "
               "the whole shader code and searched its shader and pipeline tables again. On: it first checks the "
               "shader last found for the same code address and the pipeline last used with the same shaders and "
               "settings (R3 has done this for a long time). Same shaders, same picture. Off: full search every time (old).",
               "R2_PROG_MRU", { {"On  (faster)", ""}, {"Off  (old)", "0"} }, 0);
    // texture_cache.h upload_texture RSX_TEX_SLOT_MEMO: repeat texture units answered from the texture search memo entry
    add_option(SEC_PC, "t_tex_slot_memo", "Faster repeated texture lookups  (performance)",
               "Busy scenes look up about 1,500 textures a frame, mostly the same ones again. Each lookup worked out the "
               "texture's size and layout from its settings before checking the texture cache. On: when a texture unit "
               "has exactly the same settings as an earlier lookup, and that texture has not been changed, moved or "
               "re-protected since, the earlier answer is reused. Same textures, same picture. Off: the full lookup "
               "every time (old).",
               "RSX_TEX_SLOT_MEMO", { {"On  (faster)", ""}, {"Off  (old)", "0"} }, 0);
    // VKGSRender.cpp memo2 2048x2 + ProgramStateCache.h ucode MRUs 1024/256 (RSX_PIPE_MEMO_BIG)
    add_option(SEC_PC, "t_pipe_memo_big", "Larger pipeline lookup memory  (performance)",
               "Busy frames use about 500 different shader and render-state combinations. The memory that skips the "
               "full pipeline search after a shader switch had 512 single slots, so combinations kept pushing each other "
               "out (about 300 full searches a frame). On: 4,096 slots in pairs, and larger shader lookup tables. Same "
               "pipelines, same picture; about 5 MB more memory. Off: the old sizes.",
               "RSX_PIPE_MEMO_BIG", { {"On  (faster)", ""}, {"Off  (old)", "0"} }, 0);
    // VKCompute.cpp r2_cs_prewarm_begin (RSX_CS_PREWARM): texture-path compute programs built on a worker at start-up
    add_option(SEC_PC, "t_cs_prewarm", "Prepare texture converters at start-up  (smoothness)",
               "The renderer converts some textures and depth buffers on the graphics card with small helper programs. "
               "Each one was prepared the first time it was needed, in the middle of a frame, which added up to about "
               "12-29 ms to that frame (for example at the first explosion). On: all of them are prepared in the "
               "background while the game starts. Same programs, same picture. Off: prepared on first use (old).",
               "RSX_CS_PREWARM", { {"On  (smoother)", ""}, {"Off  (old)", "0"} }, 0);
    // VKCompute.cpp r2_prewarm_compute (RSX_PASS_PREWARM): SSAO / CACAO, upscaler helper, pre-filter, bloom, FG passes and overlay shaders built on a worker
    add_option(SEC_PC, "t_pass_prewarm", "Prepare effect passes at start-up  (smoothness)",
               "Ambient occlusion, the upscaler's helper passes (effect mask, motion blur, stability checks), the downsample "
               "pre-filter, native bloom, frame generation and the overlay shaders run "
               "small programs on the graphics card. Each one was prepared the first time it ran, usually on the first "
               "frame of gameplay, which made that frame tens of milliseconds long. On: they are prepared in the "
               "background while the game starts. Same programs, same picture. Off: prepared on first use (old).",
               "RSX_PASS_PREWARM", { {"On  (smoother)", ""}, {"Off  (old)", "0"} }, 0);
    // main.cpp R2_MOVIE_LFE -> AUDIO_P1_LFE=game (cellAudio.c): Bink movie LFE kept, as on PS3 (#12)
    add_option(SEC_PC, "t_movie_lfe", "Movie bass channel (LFE) on 5.1 / 7.1  (sound)",
               "Movies on a 5.1 or 7.1 setup played without their bass (LFE) channel: a workaround for Resistance 1, "
               "whose movie mixer writes a broken bass channel, also applied here. Resistance 2 plays its movies with "
               "a different player whose bass channel is fine. On: the movie bass plays on the subwoofer as on PS3 "
               "(half level when the port folds 5.1 to stereo, like the game sound). Off: movie bass dropped (old).",
               "R2_MOVIE_LFE", { {"On  (as on PS3)", ""}, {"Off  (old)", "0"} }, 0);
    // RSXOffload.cpp: Offloader idle poll only after real jobs; 30 us below 8 logical CPUs (R2_OFFLOAD_SPINFIX, from R3 #33)
    add_option(SEC_PC, "t_offload_spin", "Less idle spinning on 4-core CPUs  (performance)",
               "A renderer helper thread kept a CPU core busy while it waited for work: 200 microseconds after each "
               "job, and again every millisecond with no work at all. On a 4-core CPU that took up to half a core "
               "from the graphics thread and the game. On: it only waits busily right after real work, and only "
               "30 microseconds on CPUs with fewer than 8 threads. Off: old behaviour.",
               "R2_OFFLOAD_SPINFIX", { {"On  (faster)", ""}, {"Off  (old)", "0"} }, 0);
    // VKR2Upscaler.cpp: om_classify per-candidate work cached once per frame (R2_OBJMV_CACHE), identical results
    add_option(SEC_PC, "t_objmv_cache", "Faster DLSS motion analysis  (performance)",
               "With DLSS / FSR the renderer works out which objects moved by comparing each draw with last frame's "
               "copies of the same object. It recomputed every copy's screen position and looked it up again for every "
               "comparison. On: each copy's screen position and the list of copies are worked out once per frame. "
               "Exactly the same results, less renderer-helper time in busy scenes. Off: old behaviour.",
               "R2_OBJMV_CACHE", { {"On  (faster)", ""}, {"Off  (old)", "0"} }, 0);
    // VKR2Upscaler.cpp om_classify (indexed branch): RSX_DLSS_OBJMV_SKIN_XFORM
    add_option(SEC_PC, "t_objmv_skin_xform", "Frame generation: weapon / character ghosting fix  (own motion)",
               "The first-person weapon and arms (bob, sway, aim) and characters moved without a new pose that frame got "
               "the camera's motion, so frame generation left ghosts around them. On: their own motion. "
               "Off: old behaviour. The picture itself is the same.",
               "RSX_DLSS_OBJMV_SKIN_XFORM", { {"On  (fix)", ""}, {"Off  (old)", "0"} }, 0, {}, "rpcs3");
    // VKR2Upscaler.cpp prep pass r2_om_guard: RSX_DLSS_OBJMV_GUARD_TRUST
    add_option(SEC_PC, "t_objmv_guard_trust", "Frame generation: moving-object ghosting fix  (far guard)",
               "The grass guard replaced the motion of fast-moving objects (the weapon while turning, squad mates and "
               "their backpacks, running enemies) with the camera's. On: it skips objects whose match with last frame is "
               "certain. Off: old behaviour. The picture itself is the same.",
               "RSX_DLSS_OBJMV_GUARD_TRUST", { {"On  (fix)", ""}, {"Off  (old)", "0"} }, 0, {}, "rpcs3");
    // VKR2Upscaler.cpp om_nearest_xform: RSX_DLSS_OBJMV_NEAREST_PAIR
    add_option(SEC_PC, "t_objmv_nearest_pair", "Frame generation: same-type enemy ghosting fix  (nearest copy)",
               "Soldiers of the same type were matched with last frame by the order the game drew them, so one could "
               "take another's motion, and their motion was never trusted past the grass guard. On: each is matched "
               "with last frame's copy at its own position when that is unambiguous. Off: old behaviour. "
               "The picture itself is the same.",
               "RSX_DLSS_OBJMV_NEAREST_PAIR", { {"On  (fix)", ""}, {"Off  (old)", "0"} }, 0, {}, "rpcs3");
    // VKR2Upscaler.cpp history copy (held) / flip om_mage: RSX_AA_OBJMV_DEFER_HOLD_HIST also without RSX_AA_OBJMV_DEFER
    add_option(SEC_PC, "t_fgholdhist", "Frame Generation: own motion for objects moving every other frame",
               "Objects the game animates at 30 Hz (doors, machinery, props) kept no motion history on their still frames, "
               "so each move got the camera's motion and ghosted. This was fixed only with deferred classification on; "
               "now also with RSX_AA_OBJMV_DEFER=0. Needs Object motion vectors on. Off: old behaviour (also turns the "
               "deferred-classification hold copy off).",
               "RSX_AA_OBJMV_DEFER_HOLD_HIST", { {"On  (fix)", ""}, {"Off  (old)", "0"} }, 0, {}, "rpcs3");
    // port_guest_kick.h: RSX label / REF / flip / GET-reached-PUT writes wake parked guest polls (R2_LABEL_KICK,
    // default on since perf-r2-labelkick; load_settings migrates files without labelkick_default=)
    add_option(SEC_PC, "t_label_kick", "Wake the game when the renderer signals  (performance, test)",
               "The game often waits for the renderer to reach a marker (for example the end of the previous frame) "
               "or finish its commands by checking in a loop, and after a short while it sleeps between checks. On: "
               "the renderer wakes those waits as soon as it writes the marker or runs out of commands, so the game "
               "does not sleep out its timer (up to ~0.5 ms per wait). Off: the waits wake on their timer only (old "
               "behaviour).",
               "R2_LABEL_KICK", { {"On  (fix)", ""}, {"Off  (old behaviour)", "0"} }, 0);
    // VKR2Upscaler.cpp om_cpu_scope: objmv CPU-time counter only read when printed (RSX_AA_QUIET_TIMERS)
    add_option(SEC_PC, "t_quiet_timers", "Fewer clock reads per draw with DLSS/FSR  (performance)",
               "With DLSS / FSR / XeSS and object motion on, the renderer read the clock twice for every moving-object "
               "draw to fill a time counter that is only shown in diagnostic logs. On: the clock is only read when "
               "those logs are on. Same picture; slightly less work per frame. Off: read on every draw (old).",
               "RSX_AA_QUIET_TIMERS", { {"On  (faster)", ""}, {"Off  (old)", "0"} }, 0, {}, "rpcs3");
    // VKR2Upscaler.cpp jd_has / ps_add: cached jittered-content lookups in the DLSS/FSR draw hooks (R2_AA_HOOK_FAST, default on since perf-r2-pushdelta)
    add_option(SEC_PC, "t_aahookfast", "Cheaper DLSS/FSR work per draw  (performance, test)",
               "With DLSS / FSR / XeSS on, every draw asks whether the images it reads or tests against hold jittered "
               "content. These answers are now remembered for the rest of the frame instead of being looked up again on "
               "every draw. Same answers, same picture. Only matters with an upscaler on. Off: looked up every draw, as before.",
               "R2_AA_HOOK_FAST", { {"On  (faster)", ""}, {"Off  (old behaviour)", "0"} }, 0);
    // VKR2Upscaler.cpp vp_lookup (RSX_AA_VP_GEN_MEMO, port of R3 18e3df8): DLSS/FSR draw hook skips the vertex-shader compare when the shader was not reloaded
    add_option(SEC_PC, "t_aavpmemo", "DLSS/FSR draw hook: skip the unchanged vertex-shader check  (performance)",
               "For every scene draw the DLSS/FSR motion tracking compared the whole vertex shader with the last one. "
               "The renderer now counts shader reloads; when none happened since the last draw, the last answer is reused "
               "without the compare. Same result. Off: compare on every draw, as before.",
               "RSX_AA_VP_GEN_MEMO", { {"On  (faster)", ""}, {"Off  (old)", "0"} }, 0, {}, "rpcs3");
    // RSXGraphEngine.cpp prefetch_fragment_program (RSX_FP_ANALYSIS_CACHE, port of R3 8ab7ebe): per-address cache of analysed fragment programs, word-compare validated
    add_option(SEC_PC, "t_fpancache", "Remember analysed pixel shaders  (performance)",
               "Every time the game switched to another pixel shader, the renderer read the whole shader again to find its "
               "length and the textures it uses. It now remembers that for the 64 most recently used shaders and only checks "
               "that the shader is unchanged. Same result, same picture. Off: read the whole shader on every switch, as before.",
               "RSX_FP_ANALYSIS_CACHE", { {"On  (faster)", ""}, {"Off  (old)", "0"} }, 0, {}, "rpcs3");
    // VKR2Upscaler.cpp hook_pre_resolve: the camera vote's matrix extractions shared with a helper thread, also with object motion off (R2_VOTE_OFFLOAD)
    add_option(SEC_PC, "t_voteoffload", "Camera-motion maths on a helper thread  (performance, test)",
               "With DLSS / FSR / XeSS on, once a frame the renderer works out how the camera moved from the shapes it "
               "drew. With object motion vectors off (the default) the renderer did all of that maths itself; now a "
               "helper thread takes half of it, and the two share it evenly. Same results, same picture. Only matters "
               "with an upscaler on. Off: as before.",
               "R2_VOTE_OFFLOAD", { {"On  (faster)", ""}, {"Off  (old behaviour)", "0"} }, 0);
    // RSXGraphEngine.cpp null_fs_eligible: shared null fragment program for draws that write no colour (RSX_NULL_FS, RPCS3 PR #19786 idea)
    add_option(SEC_PC, "t_nullfs", "Skip pixel shading in shadow and depth-only passes  (performance, test)",
               "Shadow maps, the depth pre-pass and stencil light volumes are drawn with colour writes switched off, but "
               "the GPU still ran the game's pixel shader for every pixel of them, textures included. On: such draws use "
               "one shared empty pixel shader, so the GPU only computes depth. Draws whose shader can still cut pixels "
               "(alpha test, cut-out foliage, depth written by the shader) keep their own shader. Same picture expected; "
               "report missing or wrong shadows. Off: the game's shader always runs (old).",
               "RSX_NULL_FS", { {"Off  (old)", ""}, {"On  (faster)", "1"} }, 0);
    // RSXZCULL.cpp ZCULL_control::write: wake the guest's parked report poll (RSX_OCC_WAKE)
    add_option(SEC_PC, "t_occ_wake", "Wake the game when a visibility check is ready  (performance)",
               "When the game waits for a visibility (occlusion) result it sleeps in short naps and only looked again "
               "when a nap ended. The renderer now wakes it as soon as the result is written. Results are unchanged. "
               "Off: the game notices on its own timer.",
               "RSX_OCC_WAKE", on_off0, 0);
    // RSXZCULL.cpp ZCULL_control::update: no 100 us throttle while the awaited report is claimed (RSX_OCC_AWAIT_POLL)
    add_option(SEC_PC, "t_occ_await_poll", "Check awaited visibility results more often  (performance)",
               "While the game waits on a visibility result, the renderer checks whether the GPU has finished it on "
               "every pass instead of every 0.1 ms. Results are unchanged, they only arrive sooner. Off: every 0.1 ms.",
               "RSX_OCC_AWAIT_POLL", on_off0, 0);
    // r2_holar.cpp: seg9 bfe5b time-out (GH #36)
    add_option(SEC_PC, "t_holar_swarm", "Holar Tower: objective after the elevator Titan  (#36)",
               "In Holar Tower the objective to go back to the elevator only shows once the Titan that comes up "
               "on the node elevator is dead and at most 6 of its swarmers are left. If some swarmers stay out of "
               "reach it never shows and the crew stands still. On: it shows 50 s after the Titan died anyway. "
               "Off: wait for the swarmers, as before.",
               "R2_HOLAR_SWARMERS", on_off0, 0);
    // r2_hot.cpp occ_stall_trace / r2rsx_bridge.cpp r2rsx_stall_snapshot
    add_option(SEC_PC, "t_occ_stall", "Occlusion-wait stall report  (#38, logs only on a stall)",
               "Before the Bayou freeze after an autosave (#38) the game waited a whole second per frame for a "
               "visibility result while the graphics thread had nothing to do. On: when such a wait passes half a "
               "second, one [occ-stall] line in logs\\run.log (6 per run at most) says where the graphics thread is "
               "and what it waits for. Nothing changes in the game; nothing is written in normal play. Off: no line.",
               "R2_OCC_STALL_TRACE", on_off0, 0);
    // ppu_context.h ppu_vscr_reset_value / ppu_loader.cpp ppu_vmx_nj: PPU threads start with VSCR[NJ] = 1
    add_option(SEC_PC, "t_vmx_nj", "PS3 vector math: tiny values become zero  (accuracy)",
               "On a PS3 the processor's vector unit turns extremely small numbers into zero; the game's code "
               "expects that. The PC version kept them, so some physics, animation and AI maths could come out "
               "slightly different from a PS3. On: like a PS3 (and RPCS3). Off: keep them, as before.",
               "PS3_PPU_VMX_NJ", on_off0, 0);
    // ppu_recomp.h ppu_fmadds / ppu_loader.cpp ppu_fp_fmadds_interp (ACCURACY_CPU.md)
    add_option(SEC_PC, "t_fmadds_fused", "CPU maths: PS3-exact fused rounding (fmadds)",
               "How one PS3 multiply-add instruction (fmadds) rounds. On: fused, the exact result rounded "
               "once, as on a PS3 (with \"multiply-adds round once\" on). Off: the product is rounded first, "
               "then added, as RPCS3's slower interpreter does. The results differ only in rare last-bit "
               "cases.",
               "PS3_PPU_FMADDS_INTERP", { {"On  (like a PS3)", ""}, {"Off  (RPCS3 interpreter rounding)", "1"} }, 0);
    // ppu_lifter.py preamble ppu_fmas / ppu_loader.cpp ppu_fp_fmas_exact (ACCURACY_CPU.md)
    add_option(SEC_PC, "t_fmas_exact", "CPU maths: multiply-adds round once (as on a PS3)",
               "Accuracy fix. The PS3's single-precision multiply-adds (fmadds, fmsubs, fnmadds, fnmsubs) round "
               "the exact result once. The PC version rounded twice (to double, then to single), which is one "
               "step off in rare halfway cases; RPCS3 does the same. On: rounds once, like a PS3. Off: twice, "
               "as before.",
               "PS3_PPU_FMAS_EXACT", on_off0, 0);
    // ppu_lifter.py preamble ppu_fadds.. / ppu_loader.cpp ppu_fp_farith_exact (ACCURACY_CPU.md)
    add_option(SEC_PC, "t_farith_exact", "CPU maths: add, multiply, divide round once (as on a PS3)",
               "Accuracy fix. The PS3's single-precision add, subtract, multiply and divide (fadds, fsubs, fmuls, "
               "fdivs) round the exact result once. The PC version rounded twice (to double, then to single), "
               "which is one step off in rare halfway cases when an input is a full double. On: rounds once, "
               "like a PS3. Off: twice, as before.",
               "PS3_PPU_FARITH_EXACT", on_off0, 0);
    // ppu_vmx.h vmx_vexptefp / vmx_vlogefp (RPCS3 Common.h ppu_vexptefp / ppu_vlogefp)
    add_option(SEC_PC, "t_vexplog", "CPU maths: PS3 vector 2^x / log2 estimates",
               "Accuracy fix. Two PS3 vector instructions (vexptefp, vlogefp) only estimate 2^x and log2(x); the PS3 "
               "returns fixed values that RPCS3 reproduces bit for bit. The PC version computed the exact result "
               "instead. On: the PS3's values. Off: exact, as before.",
               "PS3_PPU_ACCURATE_VEXPLOG", on_off0, 0);
    // spu_helpers.h spu__xf_rare / spu__xf_fix2/3
    add_option(SEC_PC, "t_spu_xfloat", "CPU maths: SPU extended-range floats (as on a PS3)",
               "Accuracy fix. The PS3's SPU co-processors have no infinity or NaN: numbers above the PC's largest float are "
               "still ordinary numbers there. The PC version clamped them to the largest PC float. Now those rare values are "
               "computed exactly as on a PS3 (RPCS3's Accurate xfloat); ordinary maths is unchanged. On: like a PS3. Off: clamp, as before.",
               "PS3_SPU_ACCURATE_XFLOAT", on_off0, 0);
    // lv2_register.c lv2_spu_run_fb_sync (ACCURACY_CPU.md)
    add_option(SEC_PC, "t_spu_fpmode", "CPU maths: SPU float mode for SPU code on game threads (as on a PS3)",
               "Accuracy fix. SPU co-processor maths rounds toward zero and turns extremely small numbers into zero. "
               "Every SPU thread is set up that way, but SPU code that the port re-runs on a game (PowerPC) thread, "
               "e.g. after the game sends a message to an SPU worker that had already finished, used the PC's "
               "rounding instead. On: SPU rounding there too. Off: PC rounding, as before.",
               "PS3_SPU_FP_MODE_SYNC", on_off0, 0);
    // spu_helpers.h spu__dp_enter (ACCURACY_CPU.md)
    add_option(SEC_PC, "t_spu_dpnear", "CPU maths: SPU double precision rounds to nearest (as on a PS3)",
               "Accuracy fix. The SPU co-processors round their rare double-precision maths to nearest, like a PC. "
               "The port runs SPU code with round-toward-zero (correct for their single-precision maths), which also "
               "truncated the double-precision results by one last bit. On: round to nearest, as on a PS3 (RPCS3 truncates here). "
               "Off: truncate, as before.",
               "PS3_SPU_DP_NEAREST", on_off0, 0);
    // spu_helpers.h spu__dp_enter, PS3_SPU_DP_DENORM (ACCURACY_CPU.md)
    add_option(SEC_PC, "t_spu_dpdenorm", "CPU maths: SPU double precision keeps tiny results (as on a PS3)",
               "Accuracy fix. The SPU co-processors produce very small (denormal) double-precision results, and only treat such "
               "tiny numbers as zero when they are inputs. The port flushed the results to zero as well. "
               "On: keep tiny results, as on a PS3 (RPCS3 flushes them to zero). Off: flush them to zero, as before.",
               "PS3_SPU_DP_DENORM", on_off0, 0);
    // ppu_loader.cpp ppu_guest_text_protect, main.cpp vm_commit_veh
    add_option(SEC_PC, "t_guest_text_ro", "Game code memory read-only (PS3 accurate)",
               "On a PS3 the memory holding the game's program code and constant data (including the code "
               "the SPU coprocessors load for water, animation and other jobs) is read-only, and RPCS3 does the "
               "same. The PC version let anything write there, so a stray write could silently change code or "
               "constants. On: read-only like a PS3; a stray write stops the game with a crash report naming "
               "it. Off: writable, as before.",
               "R2_GUEST_TEXT_RO", on_off0, 0);
    // stubs.cpp r2_note_kbm_layout
    add_option(SEC_PC, "t_kbm_game_layout", "Keys follow the game's controller layout  (separate crouch)",
               "Reads the button layout picked in the game's Options > Controls (presets, custom layout, "
               "\"separate crouch\") so each key keeps doing its action: with separate crouch on, the Crouch keys "
               "crouch instead of sprinting. Off: keys press the PS3 default layout's buttons, as before.",
               "PORT_KBM_GAME_LAYOUT", on_off0, 0);
    add_option(SEC_PC, "t_nj_check", "Native code self-check",
               "The native (PC) replacements of SPU code compare themselves against the original code now and then "
               "and turn themselves off if they ever differ. On is safe; More often catches a problem sooner and costs "
               "a little speed. Off: no checks.",
               "R2_NATIVE_JOBS_CHECK", { {"On  (1 call in 4096)", ""}, {"More often  (1 in 256)", "256"},
                                         {"Every call  (slow; test only)", "1"}, {"Off", "0"} }, 0);
    // r2_native_jobs.c: R2_NATIVE_JOBS_CHECK_ALL (self-check every call, log the first mismatches)
    add_option(SEC_PC, "t_nj_check_all", "Native code: check every call  (water streak test, slow)",
               "For the water streaks at SRPA Station Igloo: every call of a native SPU replacement (also the ocean "
               "water ones) is compared with the original code. The original result is always kept, nothing is turned "
               "off, and the first differences are written to logs\\run.log. Costs speed in water levels. "
               "Off: the normal occasional self-check.",
               "R2_NATIVE_JOBS_CHECK_ALL", { {"Off", ""}, {"On  (slow, logs differences)", "1"} }, 0);
    // r2_native_jobs.c: R2_NATIVE_JOBS_WATER=0 runs the translated PS3 code for all water / ocean SPU jobs
    add_option(SEC_PC, "t_water_jobs", "Native water code  (A/B test)",
               "The water simulation (wave heights, water normals, ocean waves) runs as native PC code. Off: all of it "
               "runs the translated PS3 code again (slower, but exactly the original maths). Use Off to test whether "
               "a water glitch comes from the native code.",
               "R2_NATIVE_JOBS_WATER", { {"On", ""}, {"Off  (original code)", "0"} }, 0);
    // VKR2Upscaler.cpp om1_make_vs (patch): restore the output registers between the two vertex-program runs
    add_option(SEC_PC, "t_objmv_vs_reset", "Moving-object motion fix  (DLSS, grass streaks)",
               "With DLSS / FSR, moving and bending objects (reeds the player walks through, characters) are drawn with "
               "a copy of their shader that also works out where they were last frame. That copy started the real "
               "position with leftovers from last frame's run; now it starts clean. Off: the old copy.",
               "R2_OBJMV_VS_RESET", on_off0, 0);
    // VKR2FrameGen.cpp fg_decide / VKR2FrameGenLogic.h pfg_base_step
    add_option(SEC_PC, "t_fg_base_gate", "Frame Generation: wait for a steady frame rate after loading",
               "Right after a checkpoint loads the game runs slowly and hitches for a few seconds. Frame Generation "
               "made in-between frames from real frames far apart in time, and far-away characters and objects "
               "could vanish for a moment. On: after a loading screen, Frame Generation waits until the frame rate "
               "is steady (or 3 seconds without big hitches), and never blends across a long hitch "
               "(it starts fresh instead), as NVIDIA's guide asks. Off: the old behaviour.",
               "R2_DLSS_FG_BASE_GATE", on_off0, 0);
    // VKR2FrameGen.cpp fg_decide: FG_LOWBASE_NOTICE (pfg_lowbase_step)
    add_option(SEC_PC, "t_fg_lowbase_notice", "Frame Generation: tip when the real frame rate is too low",
               "Frame generation looks worse and adds more lag when the game itself renders under about 45 fps. "
               "On: if the real (rendered) frame rate stays under 45 fps for about 3 seconds with frame generation "
               "on, one short on-screen tip suggests a lower preset (at most once every 5 minutes; frame "
               "generation is never turned off for you). Off: no tip.",
               "FG_LOWBASE_NOTICE", { {"On", ""}, {"Off", "0"} }, 0, {}, "rpcs3");
    // VKR2FrameGen.cpp fg_create_swapchain / fg_destroy_swapchain: R2_DLSS_FG_RECREATE_OFF
    add_option(SEC_PC, "t_fg_recreate_off", "Frame Generation: off while the window or display mode changes",
               "NVIDIA's DLSS Frame Generation guide asks games to switch it off before the swapchain is rebuilt "
               "(window resize, fullscreen or HDR switch); it was left on. On: DLSS Frame Generation is switched off "
               "for the rebuild and back on with the next frame. Off: the old behaviour.",
               "R2_DLSS_FG_RECREATE_OFF", { {"On  (fix)", ""}, {"Off  (old)", "0"} }, 0, {}, "rpcs3");
    // VKR2Upscaler.cpp om2_pipes / r2aa_objmv draw hook: RSX_DLSS_OBJMV_PREWARM (R3 parity)
    add_option(SEC_PC, "t_objmv_prewarm", "Frame Generation / DLSS: character motion ready at cutscene starts",
               "With DLSS / FSR object motion, each character material needs a motion copy of its shader. "
               "It was only built once the character started to move, one at a time, so at a cutscene or level start "
               "animating characters smeared for the first moments (camera motion only). On: the copy is queued "
               "the first time the character is drawn and built on several threads. Off: the old behaviour.",
               "RSX_DLSS_OBJMV_PREWARM", on_off0, 0, {}, "rpcs3");
    // VKVertexProgram.cpp (patch): R2_WATER_SPIKE_GUARD / R2_WATER_SPIKE_HMAX
    add_option(SEC_PC, "t_water_spike", "Water streak fix  (SRPA Station Igloo)",
               "The water near the big machine at the start of the game showed tall see-through streaks running up "
               "off the top of the screen: a few water points got an impossible height and pulled their triangles up "
               "with them. With this on, any water point that is not a real number or is more than the limit above "
               "or below calm water is put back on calm water. Normal waves are much smaller and do not change. "
               "Off: the old behaviour.",
               "R2_WATER_SPIKE_GUARD", { {"On  (limit 6 m)", ""}, {"On, tighter  (limit 2 m)", "2"}, {"Off", "0"} }, 0);
    // VKVertexProgram.cpp (patch): R2_WATER_SPIKE_NB, see VKR2Gfx.h water_spike_nb
    add_option(SEC_PC, "t_water_spike_nb", "Water needle fix  (SRPA Station Igloo pond)",
               "Thin dark needles several metres tall could rise from the pond water: single water points with a "
               "wrong height that is still under the streak fix's limit. With this on, each water point is compared "
               "with its neighbours; a point that sticks far out of an otherwise smooth row of water is put back "
               "at their middle height. Real waves are smooth and do not change. Sensitive: catches smaller needles too. "
               "Off: the old behaviour.",
               "R2_WATER_SPIKE_NB", { {"On  (0.5 m)", ""}, {"Sensitive  (0.25 m)", "0.25"}, {"Off", "0"} }, 0);
    // VKVertexBuffers.cpp (patch): R2_VTX_CACHE_GUARD
    add_option(SEC_PC, "t_vtx_cache_guard", "Water tiles / spikes fix  (vertex cache)",
               "The water could break into a grid of square tiles at different heights, with thin dark spikes "
               "where the tiles do not meet. The renderer re-used a water patch's vertices for the next patch drawn "
               "from the same memory in that frame, because only their first few bytes were compared, so later "
               "patches got an earlier patch's wave heights. On: water always sends its current vertices. "
               "Full check: also every other re-used vertex block is compared in full (slower). Off: the old behaviour.",
               "R2_VTX_CACHE_GUARD", { {"On  (water)", ""}, {"Full check  (everything, slower)", "all"}, {"Off", "0"} }, 0);
    // VKDraw.cpp (patch): R2_ANISO_POINT, see VKR2Gfx.h aniso_point_guard
    add_option(SEC_PC, "t_aniso_point", "Water tiles / spikes fix  (texture filtering)",
               "Pond and Bay water broke into a grid of squares at different heights, with thin dark spikes. The water "
               "picks a wave pattern for each square from a small number map that must be read exactly; the forced "
               "anisotropic filtering (Texture filtering: Anisotropic 2x-16x) also blurred that map, so squares got the "
               "wrong pattern. On: textures the game reads unfiltered keep the game's own filtering. Off: the old behaviour.",
               "R2_ANISO_POINT", { {"On", ""}, {"Off", "0"} }, 0);
    // port_crash.h: PORT_CRASH_FIRSTCHANCE (filter re-assert + first-chance report of unhandleable crashes)
    add_option(SEC_PC, "t_crash_firstchance", "Crash reports for every crash",
               "A crash in Scotia left no report in logs\\crash: the crash reporter only saw crashes through a Windows "
               "hook that a driver or upscaler DLL can take over. On: the reporter takes its hook back if something "
               "replaced it, and a crash nothing in the program can catch is reported at once (game-memory faults the "
               "port handles itself are never touched; the game still closes as before). Off: the old behaviour.",
               "PORT_CRASH_FIRSTCHANCE", on_off0, 0);
    // FragmentProgramDecompiler.cpp (patch): R2_WATER_SSR_WAVES, see VKR2Gfx.h water_ssr_waves
    add_option(SEC_PC, "t_ssr_waves", "Water reflections follow the waves",
               "With Water shader: New, sets how wavy the new water surface is (On / Stronger / Off = flat). With the "
               "original shader it only matters with Water reflections (SSR) on: the first version reflected along the game's very gentle "
               "water normal, which was made for its soft sky picture, so the Bay looked like a flat mirror. On: the "
               "reflection follows the waves (the game's wave normal made stronger, plus the shape of the water surface), "
               "is softened a little, and is strong only at low angles (Fresnel), so looking down you see the water. "
               "Stronger: bigger ripples. Off: the flat mirror.",
               "R2_WATER_SSR_WAVES", { {"On", ""}, {"Stronger", "strong"}, {"Off  (flat mirror)", "0"} }, 0);
    // FragmentProgramDecompiler.cpp (patch): R2_WATER_SHADER, see VKR2Gfx.h water_shader_new
    add_option(SEC_PC, "t_water_shader", "Water shader  (new / original)",
               "New: ponds, rivers and the Bay get a new water surface: the game's own waves (made a little stronger), the "
               "ground under the water seen bent by the waves and quickly fading into the game's own murky water colour "
               "with depth (things under the water are gone within a couple of metres), reflections that are strongest at "
               "low angles but never vanish, so the surface always shows (Fresnel; uses Water reflections (SSR) when on, "
               "else the game's sky picture), and a sun glint (not in dark or indoor water). Water the new shader cannot "
               "handle keeps the game's shader. "
               "How wavy it is follows Water reflections follow the waves. Original: the game's water shader (plus "
               "Water reflections if on).",
               "R2_WATER_SHADER", { {"New", ""}, {"Original", "0"} }, 0);
    // main.cpp r2_visual_test_env
    add_option(SEC_PC, "t_streak_ab", "Grass streak test  (SRPA Station Igloo, test aid)",
               "For the tall dark streaks through the reeds at the start of the game: each choice turns one group of "
               "suspects off for the whole run. Play the reeds once per choice and note which one has no streaks. "
               "Motion data = DLSS object motion; Caches = renderer upload shortcuts and the vertex cache; Native code = PC versions of SPU "
               "code; SPU waits = the newer SPU sleep/wait changes; Precise maths = the vertex dot-product fix; All = "
               "everything at once. Off: normal.",
               "R2_STREAK_AB", { {"Off  (normal)", ""}, {"Motion data off", "objmv"}, {"Caches off", "caches"},
                                 {"Native code off", "jobs"}, {"SPU waits as before", "spu"},
                                 {"Precise maths off", "dot"}, {"All of them off", "all"} }, 0);
    // r2rsx_bridge.cpp apply_accuracy_defaults: RSX_ACC_BUFFERS (accuracy first, D:\Games\tmp\audit\ACCURACY_GFX.md)
    add_option(SEC_PC, "t_acc_buffers", "Accurate render-target memory  (RPCS3 accuracy)",
               "RPCS3's Read Color Buffers, Read Depth Buffer and Write Depth Buffer. On: a new render target starts "
               "from what the game left in memory (not a blank image) and picks up memory the game changed, and the "
               "game reads the real depth image back. Costs frame rate (more copies between graphics card and memory). "
               "Off: the old faster settings.",
               "RSX_ACC_BUFFERS", { {"On  (accurate, default)", ""}, {"Off  (old, faster)", "0"} }, 0);
    // ps3recomp/libs/input/pad_sdl3.c padx_steam_ignore_lift: PAD_STEAM_IGNORE
    add_option(SEC_PC, "t_padsteam", "PlayStation controllers when started from Steam",
               "Steam tells the games it starts to hide every PlayStation and Nintendo controller, expecting its own "
               "virtual controller to stand in. When it does not (DSX / DS4Windows running, the controller hidden from "
               "Steam, Steam Input off), a DualSense or DSX's DualShock 4 mode gave no input and only an Xbox pad worked. "
               "On: such a controller is used unless Steam's virtual controller is there for it. Off: Steam's list as is.",
               "PAD_STEAM_IGNORE", { {"On  (fix)", ""}, {"Off  (old)", "0"} }, 0);
    // Emu/RSX/port_strict.h: RSX_STRICT
    add_option(SEC_PC, "t_acc_strict", "Strict rendering  (RPCS3 accuracy)",
               "The accuracy parts of RPCS3's Strict Rendering Mode: exact texture reads of render targets, no "
               "depth-test and copy shortcuts, exact sync signals. Anisotropic filtering keeps your setting. Costs some "
               "frame rate. Off: the old shortcuts.",
               "RSX_STRICT", { {"On  (accurate, default)", ""}, {"Off  (old, faster)", "0"} }, 0);
    // r2rsx_bridge.cpp apply_accuracy_defaults: RSX_SHADER_PRECISION
    add_option(SEC_PC, "t_acc_shaderprec", "Shader precision  (RPCS3 accuracy)",
               "RPCS3's Shader Precision. Ultra: full-precision dot products, as RPCS3's most accurate setting. "
               "High: the old setting. The first run after a change rebuilds the shaders.",
               "RSX_SHADER_PRECISION", { {"Ultra  (accurate, default)", ""}, {"High  (old)", "high"} }, 0);
    // texture_cache.h: R2_FBO_COMMIT_FLUSH
    add_option(SEC_PC, "t_acc_commitflush", "Read back render targets before reuse  (RPCS3 accuracy)",
               "On: when a new render target is placed over an older one, the older one is copied back to memory "
               "first, as in RPCS3. Off: the old shortcut that drops it (faster; anything that reads that memory "
               "before the new one is written sees older data).",
               "R2_FBO_COMMIT_FLUSH", { {"On  (accurate, default)", ""}, {"Off  (old, faster)", "0"} }, 0);
    // port_rbattr.h: RSX_ADS_RSX_LATE
    add_option(SEC_PC, "t_acc_adslate", "Current-frame small textures  (RPCS3 accuracy)",
               "On: a small texture made from a render target always shows this frame's image, as in RPCS3. Off: the "
               "old shortcut that uses last frame's copy every other frame to avoid waiting for the graphics card.",
               "RSX_ADS_RSX_LATE", { {"On  (accurate, default)", ""}, {"Off  (old, faster)", "1"} }, 0);
    // port_rbattr.h: RSX_AV_NEIGHBOUR_SKIP
    add_option(SEC_PC, "t_acc_avneighbour", "Write back render targets next to game data  (RPCS3 accuracy)",
               "On: when the game touches memory on the same page as a render target, the render target is written "
               "back first, as in RPCS3. Off: the old shortcut that skips it (faster, can show an older image).",
               "RSX_AV_NEIGHBOUR_SKIP", { {"On  (accurate, default)", ""}, {"Off  (old, faster)", "1"} }, 0);
    // port_avnb.h: RSX_AV_NEIGHBOUR_LAZY
    add_option(SEC_PC, "t_acc_avlazy", "Faster accurate aim readbacks",
               "With the row above on: when the game (its SPU jobs or the renderer's own vertex reads) only touches "
               "bytes next to a render target, it reads or writes them directly and the render target is not written "
               "back; it is still written back the moment anything touches its own bytes, so the game sees the same "
               "data as the full write-back, or newer (as on PS3), never older. Off: write back on every such "
               "access.",
               "RSX_AV_NEIGHBOUR_LAZY", { {"On  (default)", ""}, {"Off  (old)", "0"} }, 0);
    // r2rsx_bridge.cpp: R2_ZCULL (unset = relaxed, the default since round 7; strict-equivalent with R2_ZCULL_EXACTFAST)
    add_option(SEC_PC, "t_zcull_mode", "Background object visibility checks",
               "The game asks the graphics card which objects are hidden behind others and skips drawing those. Fast "
               "(default): with \"Visibility checks: exact without the slowdown\" on, the game sees the same answers in "
               "the same order as RPCS3's strict mode, without its waits. Exact: RPCS3's strict mode, the renderer waits "
               "for the graphics card at every frame (heli scene 48 to 33 fps).",
               "R2_ZCULL", { {"Fast, exact order  (default)", ""}, {"Exact  (RPCS3 strict, slower)", "sync"} }, 0);
    // RSXThread.cpp (patch): R2_ZCULL_EXACTFAST
    add_option(SEC_PC, "t_zcull_exactfast", "Visibility checks: exact without the slowdown  (stops popping)",
               "With Background object visibility checks: Fast, the renderer told the game \"done\" before the hidden-object "
               "answers in front of that signal were written, so the game could read last frame's answers and distant "
               "objects popped in and out. On: the \"done\" signal waits for those answers, as Exact does, but the renderer "
               "no longer stops at every frame to wait for the graphics card; it only waits when the game itself waits for "
               "that signal. Same results as Exact at about the speed of Fast. Off: the old Fast behaviour.",
               "R2_ZCULL_EXACTFAST", { {"On", ""}, {"Off", "0"} }, 0);
    // RSXZCULL.cpp / VKShaderInterpreter.cpp / FragmentInterpreter.glsl (patch): RSX_ZCULL_20198 (RPCS3 PR #20198)
    add_option(SEC_PC, "t_zcull_20198", "Visibility check and shader interpreter fixes  (RPCS3 #20198)",
               "Two fixes from RPCS3. Visibility checks: when the game reads a result that is still on its way, the "
               "renderer's count of results it must wait for could drop below zero, and from then on it kept stopping "
               "to wait for nothing (lower frame rate). With Background object visibility checks: Exact this part "
               "stays off, so Exact works as before. Shader interpreter "
               "(only with Shader interpreter while compiling): shaders with if/else blocks or loops took the wrong "
               "branch or ran the wrong number of times until the real shader was ready. Off: the old behaviour.",
               "RSX_ZCULL_20198", { {"On", ""}, {"Off", "0"} }, 0);
    // VKTextureCache.h (patch): RSX_DEPTH_DMA_20181 (RPCS3 PR #20181)
    add_option(SEC_PC, "t_depth_dma_20181", "Depth copy-back format fix  (RPCS3 #20181)",
               "A fix from RPCS3. When a depth buffer is copied back to the game's memory (a GPU copy into a depth "
               "buffer, or with Write Depth Buffer on in rpcs3_config.yml), the renderer mixed up its two depth "
               "formats: 16-bit depth was handled as 32-bit and 32-bit as 16-bit, so that copy could have the wrong "
               "size or a scrambled layout. Off: the old behaviour.",
               "RSX_DEPTH_DMA_20181", { {"On", ""}, {"Off", "0"} }, 0);
    // ProgramStateCache.cpp / ProgramStateCache512.h / RSXGraphEngine.cpp (patch): RSX_FP_FLOWCTRL_20173 (RPCS3 PR #20173)
    add_option(SEC_PC, "t_fp_flowctrl_20173", "Shader flow-control fix  (RPCS3 #20173)",
               "A fix from RPCS3. For pixel shaders with if/else blocks or loops, the renderer could mistake an if/else "
               "or loop instruction for one followed by a constant and skip the next instruction when it measured, "
               "identified and compared the shader: a wrong shader or wrong constants could be used, or the same shader "
               "built again and again. Also lets Shader interpreter while compiling run if/else blocks and loops. "
               "None of the game's known shaders is affected. Off: the old behaviour.",
               "RSX_FP_FLOWCTRL_20173", { {"On", ""}, {"Off", "0"} }, 0);
    // texture_cache.h (patch): R2_TEX_UN3D_DEPTH (RPCS3 PR #19779)
    add_option(SEC_PC, "t_tex_un3d", "Water ripples texture fix  (RPCS3 #19779)",
               "A fix from RPCS3 (not merged there yet). The water's ripple texture is a 3D texture the game reads by "
               "pixel position; RPCS3 got its depth wrong, so every point read the same layer and the water had no "
               "ripples. On: RPCS3's current fix; the ripples are there, and two rarer cases change too (cube maps "
               "read this way are left alone, and flat textures read this way with a row length of 0 now get their "
               "width scaled; before it stayed at 1). "
               "Earlier fix: the port's first version of this fix (ripples are there too). Off: the old behaviour, "
               "water without ripples.",
               "R2_TEX_UN3D_DEPTH", { {"On", ""}, {"Earlier fix", "2"}, {"Off", "0"} }, 0);
    // RSXDrawCommands.cpp / RSXROPEpilogue.glsl (patch): RSX_DEPTH_EQ_LSB, see rsx::r2_depth_eq_lsb
    add_option(SEC_PC, "t_depth_eq_lsb", "Same-depth pass tolerance  (black clothes / reeds test)",
               "Some surfaces are drawn twice: first their depth, then their lit colour only where the depth matches "
               "exactly. The port allows a difference of 2 tiny depth steps; close to the camera two runs of the same "
               "shape can differ by more, so the lit pass is lost and the surface stays black (dark clothes, black "
               "reeds right in front of the camera). Wide: the original RPCS3 allowance (256 steps); thin layers like "
               "decals on floors may flicker. Medium: 16 steps.",
               "RSX_DEPTH_EQ_LSB", { {"Tight (default)", ""}, {"Wide  (RPCS3)", "off"}, {"Medium", "16"} }, 0);
    // diagnostics: logs only, all off by default
    add_option(SEC_PC, "t_ft_exclude", "Frame-time report: leave loading out",
               "With the frame-time report on, the shader preload screen, loading screens and menus are left out of "
               "the numbers (listed on their own line). Off: every frame counts, as before.",
               "PORT_FT_EXCLUDE", on_off0, 0);
    add_option(SEC_PC, "t_frametime", "Frame-time report",
               "Writes logs\\frametimes_<date>_<time>.txt when the game closes: average fps, 1% low, worst frames and "
               "stalls. Scroll Lock marks a moment in it. Off: no report.",
               "PORT_FRAMETIME", { {"Off", ""}, {"On  (writes a log file)", "1"} }, 0);
    add_option(SEC_PC, "t_hitch_log", "Hitch log",
               "Every frame over 25 ms writes a [hitch] line to logs\\run.log with where the time went, plus 5-second "
               "summaries (also the occlusion and SPU-wait lines). Off: no hitch lines.",
               "PORT_HITCH_LOG", { {"Off", ""}, {"On  (writes to the log)", "1"} }, 0);
    add_option(SEC_PC, "t_perf_diag", "Performance diagnostic run (one switch)",
               "Turns on all the logs needed for a performance report at once: hitch and spike lines with where the "
               "game waited, SPU job timing, the renderer profiler, GPU time and the frame-time report. Play 3-5 "
               "minutes in a busy spot, then send logs\\run.log and the frametimes file. Costs a little speed. "
               "Off: no extra logs.",
               "PORT_PERF_DIAG", { {"Off", ""}, {"On  (writes to the log)", "1"} }, 0);
    add_option(SEC_PC, "t_log_keep_prev", "Keep the previous game log",
               "When the game starts, the last game's logs\\run.log is renamed to logs\\run_prev.log instead of being "
               "overwritten, so two test runs in a row both keep their log (a bug report packs both). Writes no "
               "extra log lines. Off: run.log is overwritten each start, as before.",
               "PORT_LOG_KEEP_PREV", { {"On", ""}, {"Off", "0"} }, 0);
    add_option(SEC_PC, "t_gpu_time", "GPU timing (writes to the log)",
               "Measures how long the graphics card works on each frame and adds it as \"gpu-busy\" to the Hitch log "
               "lines, to tell whether a slow frame waited on the graphics card. Only shows up with Hitch log On. "
               "Changes nothing in the game. Off: not measured.",
               "RSX_GPU_TIME", { {"Off", ""}, {"On  (writes to the log)", "1"} }, 0);
    add_option(SEC_PC, "t_gpu_pass", "GPU time per render pass (writes to the log)",
               "Measures how long the graphics card spends in each render pass and writes a [gpu-pass] line to "
               "logs\\run.log every 5 seconds with the most expensive passes, to find what keeps the graphics card "
               "busy. Changes nothing in the game. Off: not measured.",
               "RSX_GPU_PASS_TS", { {"Off", ""}, {"On  (writes to the log)", "1"} }, 0);
    // port_rpend.h: why render passes end (call sites, per frame) (R2_PASS_END_DIAG)
    add_option(SEC_PC, "t_pass_end", "Why render passes end (writes to the log)",
               "Counts where in the renderer each render pass is ended and writes a [pass-end] line to "
               "logs\\run.log every 5 seconds with the most frequent places (as code addresses), to find what "
               "splits the scene drawing. Changes nothing in the game. Off: not counted.",
               "R2_PASS_END_DIAG", { {"Off", ""}, {"On  (writes to the log)", "1"} }, 0);
    add_option(SEC_PC, "t_vram_budget", "Video memory budget log",
               "Writes a [vram] line to logs\\run.log every 5 seconds: video memory in use against the budget "
               "Windows gives the game, flagged OVER BUDGET when Windows has to move video memory to system memory "
               "(which slows the graphics card a lot). Changes nothing in the game. Off: nothing is logged.",
               "RSX_VRAM_BUDGET_LOG", { {"Off", ""}, {"On", "1"} }, 0);
    add_option(SEC_PC, "t_fg_diag", "Frame generation log",
               "For frame generation (DLSS-G) problems: per-second [fg-diag] lines in logs\\run.log, and Full also "
               "records every frame to logs\\fgdiag.txt (about 0.6 MB a minute; Pause adds a marker). Off: no log.",
               "R2_FG_DIAG", { {"Off", ""}, {"Per-second lines", "1"}, {"Full recording  (fgdiag.txt)", "3"} }, 0);
    add_option(SEC_PC, "t_rsx_ab", "Renderer-thread A/B test",
               "For a speed comparison only: every 20 s the renderer thread switches between the new trims, the old "
               "code and (with 3 phases) the 128 housekeeping interval, and writes the fps of each to logs\\run.log "
               "as '[rsxab] round' lines. Stand in one busy spot for 3-4 minutes. Overrides the three renderer rows "
               "above while on. Off: no switching.",
               "RSX_THREAD_AB", { {"Off", ""}, {"New vs old  (writes to the log)", "1"},
                                  {"New vs old vs 128  (writes to the log)", "2"} }, 0);
    add_option(SEC_PC, "t_rsx_prof", "Renderer profiler",
               "Every 5 s writes the renderer's counters to logs\\run.log (draws, shader re-sends, occlusion "
               "checks skipped, texture-cache costs). Costs a little speed. Off: no lines.",
               "R2_RSX_PROF", { {"Off", ""}, {"On  (writes to the log)", "1"} }, 0);
    add_option(SEC_PC, "t_phys_log", "Physics step log  (elevator bounce)",
               "For the elevator / moving-platform bounce (#34): every 5 s a [phys] line in logs\\run.log shows how "
               "many physics steps each frame ran and how often that number changed. Changes nothing in the game. "
               "Off: no lines.",
               "R2_PHYS_STEP_LOG", { {"Off", ""}, {"On  (writes to the log)", "1"} }, 0);
    add_option(SEC_PC, "t_nj_stats", "Native code statistics",
               "Writes how often each native SPU replacement ran, declined or was checked ([native-jobs] lines in "
               "logs\\run.log). Off: no lines.",
               "R2_NATIVE_JOBS_STATS", { {"Off", ""}, {"On  (writes to the log)", "1"} }, 0);
    add_option(SEC_PC, "t_llpark_stats", "Idle SPU sleep statistics",
               "With 'Idle SPU sleeps' on: a [spu-llpark] line every 10 s in logs\\run.log (how often it slept and "
               "woke). Off: no lines.",
               "SPU_LLPOLL_PARK_STATS", { {"Off", ""}, {"On  (writes to the log)", "1"} }, 0);
    add_option(SEC_PC, "t_bloom_cap", "Bloom capture  (Ctrl+F8, 30 vs 60 fps)",
               "For the glow that looks brighter at 60 fps: Ctrl+F8 in the game saves every render pass of one frame "
               "as pictures into logs\\bloomcap\\fps<rate>_<n> (large files; the game stutters for a second or two). "
               "Stand still in a bright spot, press Ctrl+F8, quit, set Frame rate to the other value, same spot, "
               "Ctrl+F8 again. Off: nothing saved.",
               "R2_BLOOM_CAPTURE", { {"Off", ""}, {"On  (saves pictures on Ctrl+F8)", "1"} }, 0);
    add_option(SEC_PC, "t_water_gpu", "Water GPU cost  (writes to the log)",
               "Measures how long the graphics card spends drawing the water and writes a '[gpu-ts] water' line to "
               "logs\\run.log every 5 s (milliseconds per frame and water draws per frame). Turns GPU timing on for "
               "the run. Changes nothing in the game. Off: not measured.",
               "R2_WATER_DIAG", { {"Off", ""}, {"On  (writes to the log)", "1"} }, 0);
    // VKR2WaterNeedle.h R2_WATER_NEEDLE_TRACE
    add_option(SEC_PC, "t_water_needle", "Diagnostic: water needle trace  (writes to the log)",
               "For the water surfaces, checks every water point the game sends to the graphics card and writes a "
               "'[water-needle]' line to logs\\run.log for each point that sticks out more than 1 m from the points "
               "around it (the 'needles'), with its raw data and which SPU job wrote it last, plus a summary every 5 s. "
               "Changes nothing on screen; can cost a few fps near large water. Off: nothing checked.",
               "R2_WATER_NEEDLE_TRACE", { {"Off", ""}, {"On  (writes to the log)", "1"} }, 0);
    // port_hitch.h R2_OFFCPU
    add_option(SEC_PC, "t_offcpu", "Game-thread wait breakdown",
               "Needs Hitch log On. Adds an [offcpu] line under each slow frame and every 5 s in logs\\run.log: how "
               "much of the game thread's time went to memory faults, system calls and library calls (the 10 slowest "
               "by name), and how often it wrote to memory the SPUs watch. Changes nothing in the game. Off: no lines.",
               "R2_OFFCPU", { {"Off", ""}, {"On  (writes to the log)", "1"} }, 0);
    // r2diag.h / r2_fifo_trace.cpp / r2rsx_bridge.cpp r2rsx_stall_poll / r2_crash.inc guest_detail: R2_DIAG_TRACE
    add_option(SEC_PC, "t_r2_diag", "Diagnostic: R2 bug trace (one run)",
               "For one bug-hunting run only, then turn it Off again. Writes logs\\r2_diag_trace.txt (a few MB at "
               "most): draws that use shadow-map memory (Dr. Malikov's dark uniform in The Bay), visibility tests that "
               "flip between hidden and visible (flickering prison platforms) and the draws the renderer skipped for "
               "them. Press F12 (the screenshot key) while a glitch is on screen: the next frame's draws are listed "
               "too (6 times at most). If the game freezes on a GPU wait, logs\\fifo_trace holds the command words the "
               "graphics thread stopped at; a crash report in logs\\crash gets the game's own registers and recent "
               "calls. Can cost a few frames per second. Off: nothing recorded.",
               "R2_DIAG_TRACE", { {"Off", ""}, {"On  (one run, writes logs)", "1"} }, 0);
    // r2_fifodiff.cpp: FIFO-diff trace for the native-renderer research (tmp NATIVE_RE.md §7.1)
    add_option(SEC_PC, "fifodiff", "FIFO-diff capture  (renderer research)",
               "For one research run only, then turn it Off again. Press the Pause key in the game (for example in a "
               "big fight) and the next 3 frames are recorded to logs\\fifodiff: the graphics commands each part of "
               "the scene drawing wrote, next to the game data they came from (20-100 MB per frame). The game "
               "stutters for a moment while a frame is written. Send the whole logs\\fifodiff folder (zipped) and "
               "logs\\run.log. Changes nothing on screen. Off: nothing recorded.",
               "R2_FIFO_DIFF", { {"Off", ""}, {"On  (Pause key records 3 frames)", "1"} }, 0);
    // r2_native.cpp + VKR2Native.cpp: native renderer, Sprint 1 (tmp NATIVE_RE.md §6.1, §9)
    add_option(SEC_PC, "native_r", "Native renderer  (experimental, in development)",
               "Work in progress on a faster native graphics path. Nothing is drawn natively yet. \"Markers\" only "
               "tags the game's scene drawing; \"Self-check\" also compares, every 10 seconds, what each tagged part "
               "of the scene drew and writes the result to logs\\r2native_shadow.log (costs a short stutter each "
               "time). Changes nothing on screen. Off: the normal renderer, nothing changed.",
               "R2_NATIVE", { {"Off", ""}, {"Markers", "1"}, {"Self-check  (writes a log)", "shadow"} }, 0);
    // r2_native_verify.cpp: live per-draw check of the native prediction against the game's own GPU commands (tmp NATIVE_RE.md §9.16)
    add_option(SEC_PC, "native_verify", "Native renderer live check  (writes a log)",
               "For developers. Compares, for every tagged part of the scene and every draw, the GPU commands the "
               "native renderer predicts with the ones the game really writes, during normal play. Writes one line per "
               "part to logs\\r2native_verify.txt (every 30 seconds and at exit). Changes nothing on screen; costs some "
               "speed while on. Off: nothing checked, nothing written.",
               "R2_NATIVE_VERIFY", { {"Off", ""}, {"On  (writes a log)", "1"} }, 0);
    // cpu_profile.inc port_pgo_start; build_cpu.bat pgo-gen
    add_option(SEC_PC, "t_pgo_train", "PGO training run  (record a speed profile)",
               "Plays the special measuring build build_pgo_gen\\Resistance2.exe instead of the normal game, which "
               "records which code runs most into pgo\\raw\\ every 30 s. It runs 10-30% slower. Only for building a "
               "faster game afterwards: play 15-20 minutes through heavy places (Chicxulub Crater, Holar Tower, "
               "Chicago fights, a level load, a checkpoint reload), then set this back to Off. Needs that build "
               "to exist (build_cpu.bat pgo-gen, with PORT_PGO_PPU=1 for the game code itself). Off: normal game.",
               "PORT_GAME_EXE", { {"Off", ""}, {"On  (play the measuring build)", "build_pgo_gen\\Resistance2.exe"} }, 0);
}
static void register_pc_options()
{
    std::vector<Choice> mons = { {"Primary monitor", ""} };
    EnumDisplayMonitors(NULL, NULL, pc_mon_enum, (LPARAM)&mons);
    add_option(SEC_PC, "monitor", "Monitor",
               "Which screen the game opens on.",
               "RSX_MONITOR", std::move(mons), 0);
    add_option(SEC_PC, "winremember", "Remember window position",
               "In windowed mode, the game opens where and at the size you last left it.",
               "RSX_WINDOW_REMEMBER", { {"On", ""}, {"Off  (always centred)", "0"} }, 0);
    add_option(SEC_PC, "background", "When the game is in the background",
               "What the game does when you Alt+Tab away: pause, mute, or keep running.",
               "R2_BACKGROUND", { {"Pause and mute", ""}, {"Mute only", "mute"}, {"Keep running", "run"} }, 0);
    // stubs.cpp port_speakers / cellAudio.c audio_buffer_ms (switches that had no launcher option before)
    // default (= the recommended choice) follows the default playback device: stereo -> Stereo, 8+ ch -> 7.1
    const int spk_ch = default_speaker_channels();
    add_option(SEC_PC, "speakers", "Speaker layout",
               "The speaker layout the game mixes for. Auto matches your audio output.",
               "PORT_SPEAKERS", { {"Auto", ""}, {"7.1 surround", "8"}, {"Stereo", "2"}, {"5.1 surround", "6"} },
               (spk_ch > 0 && spk_ch <= 2) ? 2 : 0);
    // cellAudio.c audio_backend_init (GitHub R1 #39): host output channels
    add_option(SEC_PC, "audio_channels", "Audio output",
               "How many channels are sent to Windows. Auto follows your playback device; force 5.1 or 7.1 "
               "if surround is missing.",
               "PORT_AUDIO_CHANNELS", { {"Auto", ""}, {"Stereo", "2"}, {"5.1", "6"}, {"7.1", "8"} }, 0);
    add_option(SEC_PC, "audio_buffer", "Audio buffer",
               "How much sound is buffered. Larger stops crackling on a busy CPU; smaller keeps sound "
               "tighter to the picture. Auto is recommended.",
               "PORT_AUDIO_BUFFER_MS", { {"Auto", ""}, {"80 ms", "80"}, {"100 ms", "100"}, {"150 ms", "150"},
                                         {"200 ms", "200"} }, 0);
    add_option(SEC_PC, "spatial", "Headphone 3D audio",
               "3D sound on headphones through Windows Sonic, Dolby Atmos or DTS Headphone:X. Turn on "
               "spatial sound in Windows first.",
               "PORT_SPATIAL_AUDIO", { {"Off", ""}, {"On", "1"} }, 0);
    add_option(SEC_PC, "fullrange", "Full dynamic range",
               "Keeps loud and quiet sounds at their original distance, so explosions don't pump. Overall "
               "volume is lower.",
               "PORT_AUDIO_FULL_RANGE", { {"Off", ""}, {"On", "1"} }, 0);
    add_option(SEC_PC, "hfcut", "Soften high sounds",
               "Accessibility, off by default. Softens high sounds (hiss, whistles, glass, gunfire crack) for tinnitus or "
               "sensitive hearing: everything above the chosen pitch fades out gradually. Applies at the next start.", "PORT_AUDIO_HFCUT", { {"Off", ""}, {"Gentle (8 kHz)", "8000"}, {"Strong (5 kHz)", "5000"} }, 0);
    // cellAudio.c audio_mix_one_block (ps3emu/port_pc_extras.h pcx_audio_apply); also F9 > More PC Options
    add_option(SEC_PC, "volume", "Master volume",
               "Volume of all game sound. Also in game with F9.",
               "PORT_VOLUME", { {"100%", ""}, {"90%", "90"}, {"80%", "80"}, {"70%", "70"}, {"60%", "60"}, {"50%", "50"},
                                {"40%", "40"}, {"30%", "30"}, {"20%", "20"}, {"10%", "10"}, {"Muted", "0"} }, 0);
    add_option(SEC_PC, "audio_mono", "Mono audio",
               "Plays all sound in both ears. Useful with one ear or a single speaker.",
               "PORT_AUDIO_MONO", { {"Off", ""}, {"On", "1"} }, 0);
    add_option(SEC_PC, "skipintro", "Skip intro logos",
               "Skips the logo video at start-up.",
               "R2_SKIP_INTRO", { {"On", ""}, {"Off", "0"} }, 0);
    // stubs.cpp port_dt_min PORT_MENU_FPS (default 90): a menu is up when the look code has not run for 200 ms
    add_option(SEC_PC, "menufps", "Frame rate in menus",
               "Limits the frame rate in menus to save power and heat. Gameplay is not affected.",
               "PORT_MENU_FPS", { {"90 fps", ""}, {"60 fps", "60"}, {"30 fps", "30"}, {"Same as in game", "0"} }, 0);
    add_option(SEC_PC, "padglyphs", "Controller button prompts",
               "Which button icons the game shows. Auto matches your controller.",
               "R2_PAD_GLYPHS", { {"Auto", ""}, {"Xbox", "xbox"}, {"PlayStation", "ps"}, {"Nintendo  (Switch)", "nintendo"},
                                 {"Keyboard keys", "keys"} }, 0);
    add_option(SEC_PC, "aspect", "Ultrawide / aspect ratio",
               "Fills wider screens instead of showing black bars. Fit window matches the window's shape. "
               "Experimental.",
               "R2_ASPECT", { {"16:9  (PS3 original)", ""}, {"Fit window", "auto"}, {"21:9", "21:9"}, {"32:9", "32:9"} }, 0);
    add_option(SEC_PC, "present", "Presentation mode",
               "How frames are shown. Default follows VSync. Immediate is best with G-Sync or FreeSync.",
               "R2_PRESENT", { {"Default  (follow VSync)", ""}, {"Immediate  (VRR / tearing)", "immediate"},
                               {"Mailbox  (no tearing, no VRR)", "mailbox"}, {"FIFO  (VSync)", "fifo"} }, 0, {}, "rpcs3");
    add_option(SEC_PC, "dsync", "Display sync",
               "Auto checks if G-Sync / FreeSync works and otherwise picks a frame rate that keeps motion "
               "even. Recommended: Auto.",
               "R2_DISPLAY_SYNC", { {"Auto", ""}, {"VRR  (G-Sync / FreeSync)", "vrr"}, {"Fixed refresh", "fixed"} }, 0, {}, "rpcs3");
    add_option(SEC_PC, "refreshswitch", "Refresh rate switch",
               "Exclusive fullscreen only: switches the display to a refresh rate that matches the frame "
               "rate. The screen goes black briefly on each switch.",
               "PORT_REFRESH_SWITCH", { {"Off", ""}, {"On", "1"} }, 0, {}, "rpcs3");
    add_option(SEC_PC, "overlay", "Performance overlay",
               "Shows frame rate and frame time in a corner of the game. Press F3 in game to show or hide "
               "it.",
               "R2_OVERLAY", { {"Off  (F3 shows it)", ""}, {"On at start", "1"}, {"Disabled  (F3 does nothing)", "0"} }, 0);
    add_option(SEC_PC, "ovgraph", "Frame-time graph",
               "Adds a frame-time graph under the performance overlay. Red bars are stutters.",
               "PORT_OVERLAY_GRAPH", { {"On", ""}, {"Off", "0"} }, 0);
    // port_osd.h posd_ui_scale: the PC menus (F9 / F10), the overlay and notifications
    add_option(SEC_PC, "uiscale", "UI scale",
               "Size of the PC menus, overlay and notifications. Auto enlarges them on 1440p and 4K screens.",
               "PORT_UI_SCALE", { {"Auto", ""}, {"75%", "75"}, {"100%", "100"}, {"125%", "125"}, {"150%", "150"},
                                  {"175%", "175"}, {"200%", "200"} }, 0);
    // stubs.cpp (the per-frame options word and damage scalar): gore level, adaptive difficulty
    add_option(SEC_PC, "gore", "Gore",
               "How much blood and gore is shown. Full is the Western PS3 version.",
               "PORT_GORE", { {"Full", ""}, {"As the console region", "0"}, {"Reduced", "-1"} }, 0);
    add_option(SEC_PC, "dyndiff", "Adaptive difficulty",
               "The game quietly lowers enemy damage when you die often. Off keeps your chosen difficulty at "
               "full strength.",
               "PORT_DYNDIFF", { {"On  (PS3 original)", ""}, {"Off", "0"} }, 0);
    add_option(SEC_PC, "diff_dmg", "Enemy damage",
               "Custom difficulty: multiplies the damage you take on every difficulty (on top of the difficulty "
               "you pick in the game). Off is the PS3 game. Lower than x1 turns trophies off until restart.",
               "R2_DIFF_DAMAGE", { {"Off  (PS3 original)", ""}, {"x0.5", "0.5"}, {"x0.75", "0.75"}, {"x1.5", "1.5"}, {"x2", "2"}, {"x3", "3"} }, 0);
    // r2_cheats.cpp: optional single-player cheats (also F9 rows; never online or in a benchmark run)
    add_option(SEC_PC, "cheat_god", "God mode",
               "You cannot die. Trophies are off until the game restarts.",
               "PORT_CHEAT_GODMODE", { {"Off", ""}, {"On", "1"} }, 0);
    add_option(SEC_PC, "cheat_ammo", "Infinite ammo",
               "Your weapons never run out of ammo. Trophies are off until the game restarts.",
               "PORT_CHEAT_AMMO", { {"Off", ""}, {"On", "1"} }, 0);
    add_option(SEC_PC, "cheat_grenades", "Infinite grenades",
               "You never run out of grenades. Trophies are off until the game restarts.",
               "PORT_CHEAT_GRENADES", { {"Off", ""}, {"On", "1"} }, 0);
    add_option(SEC_PC, "cheat_keys", "Cheat hotkeys",
               "In game, Ctrl+F1 toggles God mode and Ctrl+F2 toggles infinite ammo and grenades.",
               "PORT_CHEAT_KEYS", { {"Off", ""}, {"On", "1"} }, 0);
    add_option(SEC_PC, "cheat_unlock", "Unlock all extras",
               "Unlocks Superhuman difficulty and the bonus weapons without finishing the campaign. Trophies "
               "are off until the game restarts.",
               "PORT_CHEAT_UNLOCK", { {"Off", ""}, {"On", "1"} }, 0);
    add_option(SEC_PC, "trophytoast", "Trophy notifications",
               "Shows a notification when you earn a trophy. Trophies are always recorded.",
               "R2_TROPHY_TOAST", { {"On", ""}, {"Off", "0"} }, 0);
    add_option(SEC_PC, "trophystyle", "Trophy pop-up style",
               "PS3 shows a PS3-style trophy pop-up. Classic shows the port's older notification.",
               "PORT_TROPHY_STYLE", { {"PS3", ""}, {"Classic", "old"} }, 0);
    // r2_pcextra.cpp: the "Hold Space / A to skip" hint when a movie starts (skipping itself is "cutscene_skip")
    add_option(SEC_PC, "skiphint", "Show cutscene skip hint",
               "Shows a \"Hold to skip\" hint when a movie starts. Auto shows it when all movies can be "
               "skipped.",
                              "PORT_SKIP_HINT", { {"Auto", ""}, {"On", "1"}, {"Off", "0"} }, 0);
    add_option(SEC_PC, "mods", "Mods folder",
               "Loads mods from the mods folder next to the game. See docs\\MODDING.md.",
               "R2_MODS", { {"Off", ""}, {"On", "1"} }, 0);
    add_option(SEC_PC, "adtrig", "DualSense adaptive triggers",
               "DualSense only: adds trigger resistance when firing and aiming.",
               "PAD_ADAPTIVE_TRIGGERS", { {"Off", ""}, {"On", "1"} }, 0);
    // cellAvconfExt.c / r2rsx_bridge.cpp: the PS3 video-out gamma (out = in^g)
    add_option(SEC_PC, "gamma", "Brightness",
               "Makes the whole picture brighter or darker, on top of the game's own brightness option.",
               "PS3_DISPLAY_GAMMA", { {"Game default", ""}, {"Brighter", "0.9"}, {"Brightest", "0.8"},
                                      {"Darker", "1.1"}, {"Darkest", "1.2"} }, 0);
    // cellSysutil.c sysutil_language: the PS3 system language the game reads
    add_option(SEC_PC, "language", "Game language",
               "The game's language. Auto follows Windows. Takes effect at the next start.",
               "PS3_LANG", { {"Auto  (Windows language)", ""}, {"English", "en"}, {"English (UK)", "en-gb"},
                             {"French", "fr"}, {"Spanish", "es"}, {"German", "de"}, {"Italian", "it"},
                             {"Portuguese (Brazil)", "pt-br"}, {"Portuguese", "pt"}, {"Dutch", "nl"},
                             {"Russian", "ru"}, {"Polish", "pl"} }, 0);
    register_testing_options();
}
// Controls page
static void register_input_options()
{
    add_option(SEC_INPUT, "msensy", "Vertical mouse sensitivity",
               "Vertical mouse speed compared to horizontal.",
               "PAD_MOUSE_SENS_Y", { {"Same as horizontal", ""}, {"50%", "0.5"}, {"75%", "0.75"}, {"125%", "1.25"},
                                     {"150%", "1.5"}, {"200%", "2"} }, 0);
    add_option(SEC_INPUT, "aimtoggle", "Aim mode",
               "Hold: aim while the button is held. Toggle: press once to aim, again to stop.",
               "PAD_AIM_TOGGLE", { {"Hold", ""}, {"Toggle", "1"} }, 0);
    add_option(SEC_INPUT, "aimassist", "Aim assist",
               "Slows and pulls your aim toward enemies. Auto: on with a controller, off with a mouse.",
               "PORT_AIM_ASSIST", { {"Auto  (off with mouse, on with controller)", ""}, {"On", "on"}, {"Off", "off"} }, 0);
    add_option(SEC_INPUT, "deadzone", "Stick deadzone",
               "How far a stick must move before it counts. Larger hides stick drift.",
               "PAD_DEADZONE", { {"Default", ""}, {"Small  (8%)", "0.08"}, {"Medium  (15%)", "0.15"},
                                 {"Large  (25%)", "0.25"}, {"Very large  (35%)", "0.35"} }, 0);
    add_option(SEC_INPUT, "curve", "Stick response curve",
               "How stick movement turns into speed. Precise is slower near the centre for fine aim.",
               "PAD_CURVE", { {"Default", ""}, {"Linear", "1"}, {"Precise", "1.6"}, {"Very precise", "2.2"}, {"Fast", "0.7"} }, 0);
    // ps3emu/port_pc_extras.h (cellPad.c): stick / trigger extras, turn boost, hold / toggle, rumble, focus
    add_option(SEC_INPUT, "outerdz", "Stick outer deadzone",
               "Lets worn sticks reach full speed before the very edge.",
               "PAD_OUTER_DEADZONE", { {"Off", ""}, {"5%", "5"}, {"10%", "10"}, {"15%", "15"} }, 0);
    add_option(SEC_INPUT, "antidz", "Stick anti-deadzone",
               "Makes small stick movements register sooner. Too much can make the view creep.",
               "PAD_ANTI_DEADZONE", { {"Off", ""}, {"10%", "10"}, {"20%", "20"}, {"30%", "30"} }, 0);
    add_option(SEC_INPUT, "trigdz", "Trigger deadzone",
               "How far a trigger must be pulled before it counts.",
               "PAD_TRIGGER_DEADZONE", { {"Off", ""}, {"10%", "10"}, {"20%", "20"}, {"30%", "30"} }, 0);
    add_option(SEC_INPUT, "turnboost", "Turn boost",
               "Holding the right stick at its edge turns faster after a moment, for quick 180s.",
               "PAD_TURN_BOOST", { {"Off", ""}, {"90 deg/s", "90"}, {"180 deg/s", "180"}, {"270 deg/s", "270"} }, 0);
    add_option(SEC_INPUT, "modernaim", "Modern aiming",
               "Smooth, round right-stick aiming, like modern shooters. Diagonals turn as fast as straight "
               "lines.",
               "PORT_PAD_MODERN_AIM", { {"Off", ""}, {"On", "1"} }, 0);
    add_option(SEC_INPUT, "moderncurve", "Modern aiming curve",
               "With Modern aiming: higher values give finer control near the centre.",
               "PORT_PAD_MODERN_CURVE", { {"Linear  (as the game)", ""}, {"1.5", "1.5"}, {"2", "2"}, {"3", "3"} }, 0);
    add_option(SEC_INPUT, "moderndz", "Modern aiming deadzone",
               "With Modern aiming: how far the right stick must move before the view turns. Smaller is more "
               "responsive.",
               "PORT_PAD_MODERN_DZ", { {"24%  (default)", ""}, {"5%", "5"}, {"10%", "10"}, {"15%", "15"} }, 0);
    add_option(SEC_INPUT, "crouchmode", "Crouch button  (experimental)",
               "Controller crouch button: as the game, toggle, or hold.",
               "PAD_CROUCH_MODE", { {"As the game", ""}, {"Toggle", "toggle"}, {"Hold", "hold"} }, 0);
    add_option(SEC_INPUT, "sprintmode", "Sprint button  (experimental)",
               "Toggle keeps you sprinting until you stop moving or press the button again.",
               "PAD_SPRINT_MODE", { {"As the game", ""}, {"Toggle", "toggle"} }, 0);
    add_option(SEC_INPUT, "rumble", "Vibration",
               "Controller vibration strength. Also in game with F9.",
               "PAD_RUMBLE", { {"100%", ""}, {"75%", "75"}, {"50%", "50"}, {"25%", "25"}, {"Off", "0"} }, 0);
    add_option(SEC_INPUT, "enterbtn", "Confirm button",
               "Which button confirms in menus. Cross is the Western layout; Circle is the Japanese layout.",
               "PS3_ENTER_BUTTON", { {"Cross", ""}, {"Circle", "circle"} }, 0);
    add_option(SEC_INPUT, "padbg", "Controller in the background",
               "Whether the controller still works while another window is in front. Auto follows the "
               "background setting.",
               "PAD_BACKGROUND_INPUT", { {"Auto", ""}, {"On", "1"}, {"Off", "0"} }, 0);
    // SDL3 controllers, gyro aiming, light bar (ps3recomp/libs/input/cellPad.c, pad_sdl3.c)
    add_option(SEC_INPUT, "padbackend", "Controller support",
               "SDL3 supports PlayStation, Switch and Xbox controllers directly. Use XInput only if your "
               "controller has problems.",
               "PAD_BACKEND", { {"SDL3", ""}, {"XInput", "xinput"} }, 0);
    add_option(SEC_INPUT, "gyro", "Gyro aiming",
               "Aim by tilting a PlayStation or Switch controller. Keep it still for a second after "
               "connecting.",
               "PAD_GYRO", { {"Off", ""}, {"On", "1"}, {"While aiming", "aim"} }, 0);
    add_option(SEC_INPUT, "gyrosens", "Gyro sensitivity",
               "How far the view turns when you turn the controller.",
               "PAD_GYRO_SENS", { {"Default  (2x)", ""}, {"0.5x", "0.5"}, {"1x", "1"}, {"1.5x", "1.5"}, {"3x", "3"},
                                  {"4x", "4"}, {"6x", "6"} }, 0);
    add_option(SEC_INPUT, "gyroinvy", "Gyro vertical",
               "Inverts up and down for gyro aiming.",
               "PAD_GYRO_INVERT_Y", { {"Normal", ""}, {"Inverted", "1"} }, 0);
    add_option(SEC_INPUT, "gyrospace", "Gyro turning axis",
               "Player makes gyro turning work the same whether the controller is flat or upright.",
               "PAD_GYRO_SPACE", { {"Controller", ""}, {"Player", "player"} }, 0);
    add_option(SEC_INPUT, "gyrocal", "Gyro calibration",
               "Corrects gyro drift when a controller connects. Keep it still for a second.",
               "PAD_GYRO_CALIBRATE", { {"On connect", ""}, {"Off", "0"} }, 0);
    add_option(SEC_INPUT, "sixaxis", "Sixaxis motion (tilt / shake prompts)",
               "Uses your controller's motion sensors for the game's tilt and shake prompts.",
               "PAD_SIXAXIS", { {"Off", ""}, {"On", "1"} }, 0);
    // r2_weaponkeys.cpp: keys 1 / 2 set the game's pending weapon (player+0x3E2C); cellPad.c drops 1 / 2 from controls.txt
    add_option(SEC_INPUT, "wkeys", "Number keys pick weapons",
               "Keyboard: 1 picks the first weapon slot, 2 the second. Whatever controls.txt puts on 1 and 2 "
               "(by default 1 = grenade type) is not used while this is on.",
               "PORT_WEAPON_KEYS", { {"Off", ""}, {"On", "1"} }, 0);
    add_option(SEC_INPUT, "lightbar", "Light bar",
               "Lights the PlayStation controller's light bar in the player's colour.",
               "PAD_LIGHTBAR", { {"Player colour", ""}, {"Off", "0"} }, 0);
    add_option(SEC_INPUT, "nswap", "Nintendo button layout",
               "Switch controllers: By position confirms with B as on PlayStation; Nintendo style confirms "
               "with A.",
               "PAD_NINTENDO_SWAP", { {"By position", ""}, {"Nintendo style (A confirms)", "1"} }, 0);
    // Local co-op (split-screen): which controller is which player (ps3recomp/libs/input/cellPad.c)
    add_option(SEC_INPUT, "coop", "Local co-op  (split-screen)",
               "Lets a second controller join as player 2 by pressing START. See the README.",
               "PAD_COOP", { {"Off", "0"}, {"On", "1"} }, 0);
    add_option(SEC_INPUT, "p1pad", "Player 1 controller",
               "Which controller is player 1. Automatic uses the one you used last.",
               "PAD_P1_CONTROLLER", { {"Automatic", ""}, {"Controller 1", "1"}, {"Controller 2", "2"},
                                      {"Controller 3", "3"}, {"Controller 4", "4"}, {"Controller 5", "5"},
                                      {"Controller 6", "6"}, {"Controller 7", "7"}, {"Controller 8", "8"} }, 0);
    add_option(SEC_INPUT, "p2pad", "Player 2 controller",
               "Which controller is player 2 in local co-op.",
               "PAD_P2_CONTROLLER", { {"Automatic", ""}, {"Controller 1", "1"}, {"Controller 2", "2"},
                                      {"Controller 3", "3"}, {"Controller 4", "4"}, {"Controller 5", "5"},
                                      {"Controller 6", "6"}, {"Controller 7", "7"}, {"Controller 8", "8"} }, 0);
    add_option(SEC_INPUT, "p2kb", "Player 2 uses keyboard and mouse",
               "In local co-op, player 2 uses the keyboard and mouse and player 1 the controller.",
               "PAD_P2_KEYBOARD", { {"Off", ""}, {"On", "1"} }, 0);
    // Online (ps3recomp/libs/network/port_online.c): RPCN sign-in and DNS override from online.ini
    add_option(SEC_INPUT, "online", "Online  (experimental)",
               "Signs in to an RPCN server with the account in online.ini (copy online.ini.example) and sends the "
               "game's server lookups to its dns= server. Unfinished: see the README, \"Online\". Off never touches the network.",
               "PORT_ONLINE", { {"Off", ""}, {"On", "1"} }, 0);
}

static char g_dir[MAX_PATH];
static std::string g_hw_desc = "default settings";   // the detected hardware
static std::string g_rec_desc;                       // what was recommended for it
static r2ac::Hardware g_hwi;
static r2ac::Settings g_rec;
static bool g_detected = false;

// Test hooks (--detect / --table): override what detect() found.
static void apply_sim(r2ac::Hardware& h, const char* cmd)
{
    if (!cmd) return;
    auto arg = [&](const char* k) -> const char* { const char* p = strstr(cmd, k); return p ? p + strlen(k) : nullptr; };
    if (const char* p = arg("--sim-gpu ")) {
        char b[128] = {}; const char* e;
        if (*p == '"') { p++; e = strchr(p, '"'); } else e = strchr(p, ' ');
        size_t n = e ? (size_t)(e - p) : strlen(p); if (n >= sizeof b) n = sizeof b - 1;
        memcpy(b, p, n); strcpy_s(h.gpu, b);
        h.vendor = r2ac::has(b, "NVIDIA") || r2ac::has(b, "GeForce") ? 0x10DE : r2ac::has(b, "AMD") || r2ac::has(b, "Radeon") ? 0x1002
                 : r2ac::has(b, "Intel") ? 0x8086 : 0;
    }
    if (const char* p = arg("--sim-vram ")) h.vram_gb = atof(p);
    if (const char* p = arg("--sim-cores ")) { h.cores = atoi(p); h.pcores = h.ecores = 0; if (h.threads < h.cores) h.threads = h.cores; }
    if (const char* p = arg("--sim-threads ")) h.threads = atoi(p);
    if (const char* p = arg("--sim-screen ")) { h.screen_w = atoi(p); if (const char* x = strchr(p, 'x')) h.screen_h = atoi(x + 1); }
    if (const char* p = arg("--sim-hz ")) h.refresh = atoi(p);
}

static void pick(int s, const char* v)
{
    for (size_t i = 0; i < g_set[s].choices.size(); i++) if (!strcmp(g_set[s].choices[i].value, v)) g_set[s].def = (int)i;
}

// Recommended defaults from the hardware (project/r2_autoconfig.h, shared with the game's R2_PRESET):
// the GPU the renderer will use (discrete before integrated), the CPU's cores and threads, and the
// primary screen's resolution and refresh rate. Sets each Setting's def.
static bool g_force_deck = false;      // the "Preset: Steam Deck" button: recommend as for a Deck
static void detect_hardware(const char* sim = nullptr)
{
    g_hwi = r2ac::Hardware();
    r2ac::detect(g_hwi);
    if (g_force_deck) { g_hwi.deck = true; g_hwi.integrated = true; }
    if (sim && strstr(sim, "--sim-")) { apply_sim(g_hwi, sim); r2ac::classify(g_hwi); }
    g_rec = r2ac::recommend(g_hwi);
    pick(S_DISPLAY, "borderless");
    pick(S_WINDOW, g_rec.window);
    pick(S_FPS, g_rec.fps);
    pick(S_VSYNC, g_rec.vsync);
    pick(S_RES, g_rec.res);
    pick(S_FSR, g_rec.fsr);
    pick(S_UPSCALE, !strcmp(g_rec.fsr, "0") ? "1" : g_rec.upscale);
    pick(S_ANISO, g_rec.aniso);
    pick(S_FILTER, g_rec.filter);
    pick(S_SHARPEN, g_rec.sharpen);
    pick(S_RENDERER, "rpcs3");         // Native Vulkan stays opt-in (experimental)
    pick(S_CPU, g_rec.cpu);
    pick(S_SHADER, g_rec.shader);
    for (size_t i = S_COUNT; i < g_set.size(); i++)
        if (const char* v = g_set[i].tier_val[g_rec.tier]) pick((int)i, v);
    for (size_t i = S_COUNT; i < g_set.size(); i++)
        if (!strcmp(g_set[i].key, "governor")) pick((int)i, g_rec.governor);
    char b[512];
    r2ac::describe_hw(g_hwi, b, sizeof b); g_hw_desc = b;
    r2ac::describe(g_rec, b, sizeof b); g_rec_desc = b;
    g_detected = true;
}

static std::string path_of(const char* name) { return std::string(g_dir) + "\\" + name; }

// Game files folder (Saves & tools page; port_gamefiles.h): settings.ini gamefiles=, settings.bat PORT_GAMEFILES.
// Empty = <port>\gamefiles. Required files: tools\installer\game_profile.psd1 Required.
static std::string g_gamefiles;
static const char* const k_gf_required[] = { "PS3_GAME/PARAM.SFO", "PS3_GAME/USRDIR/EBOOT.BIN",
                                             "PS3_GAME/USRDIR/packed/game/game.psarc",
                                             "PS3_GAME/USRDIR/packed/levels/lobby/level_cached.psarc",
                                             "PS3_GAME/USRDIR/packed/levels/lobby/level_uncached.psarc", nullptr };
static const char* const k_gf_title_ids[] = { "BCES00226", nullptr };
static std::string gf_dir(int* source = nullptr) { return port_gamefiles_effective(g_dir, g_gamefiles, source); }
static std::string gf_path(const char* rel) { return gf_dir() + "\\" + rel; }

static std::string g_migrated_adssens;   // legacy settings.ini adssens -> controls.txt mouse_ads_sensitivity
static bool g_ctl_migrated = false;

static void load_settings()
{
    for (auto& s : g_set) s.sel = s.def;
    g_gamefiles.clear();
    g_migrated_adssens.clear();
    FILE* f = fopen(path_of("settings.ini").c_str(), "r");
    if (!f) return;
    std::vector<std::string> lines;
    char line[1024];
    while (fgets(line, sizeof line, f)) { line[strcspn(line, "\r\n")] = 0; lines.push_back(line); }
    fclose(f);
    // renamed keys (port_ini_migrate.h): copied to the new name and written back; the old line stays as a fallback
    if (port_ini_migrate_lines(lines) > 0)
        if (FILE* w = fopen(path_of("settings.ini").c_str(), "w")) {
            for (auto& l : lines) fprintf(w, "%s\n", l.c_str());
            fclose(w);
        }
    // Shader compilation became Synchronous by default: an "async" saved before that (written by every launcher, so
    // almost always the old default) is dropped once; files written since carry shaders_default=sync and keep it.
    bool shaders_rev = false;
    for (auto& l : lines) if (!strncmp(l.c_str(), "shaders_default=", 16)) shaders_rev = true;
    for (auto& l : lines) {
        snprintf(line, sizeof line, "%s", l.c_str());
        char* eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        char* v = eq + 1;
        if (!strcmp(line, "shaders") && !shaders_rev && !strcmp(v, "async")) continue;
        if (!strcmp(line, "precompile")) {   // old values: R2_PRELOAD_BOOT -1 / RSX_PSO_PRECOMPILE 1 = On, empty = Off
            v = (char*)(*v && strcmp(v, "0") ? "1" : "0");
        }
        if (!strcmp(line, "gamefiles")) g_gamefiles = port_gamefiles_path_problem(v).empty() ? port_gamefiles_clean(v) : "";
        if (!strcmp(line, "adssens") && *v) g_migrated_adssens = v;
        for (auto& s : g_set)
            if (!s.hidden && !strcmp(s.key, line))
                for (size_t i = 0; i < s.choices.size(); i++)
                    if (!strcmp(s.choices[i].value, v)) s.sel = (int)i;
    }
}
static const char* val(int i) { return g_set[i].choices[g_set[i].sel].value; }

static void write_env(FILE* f);
static bool save_settings()
{
    FILE* f = fopen(path_of("settings.ini").c_str(), "w");
    if (!f) return false;
    for (auto& s : g_set) fprintf(f, "%s=%s\n", s.key, s.choices[s.sel].value);
    fprintf(f, "shaders_default=sync\n");   // see load_settings
    fprintf(f, "gamefiles=%s\n", g_gamefiles.c_str());
    fclose(f);
    f = fopen(path_of("settings.bat").c_str(), "w");
    if (!f) return false;
    fprintf(f, "@echo off\nrem Written by Launcher.exe -- change these in the launcher.\n");
    fprintf(f, "set \"PORT_GAMEFILES=%s\"\n", g_gamefiles.c_str());
    write_env(f);
    fclose(f);
    return true;
}

// ---- update check, Wine / Steam Deck extras (launcher_dist.inc) ----
#define DIST_REPO "miroslavdanutalexandru-alt/Resistance2Port"
#define DIST_USER_DIR "Resistance 2"   // settings backup: Saved Games\<this>\config
#define DIST_ADD_OPTION
#include "launcher_dist.inc"
#include "port_report.cpp"                  // "Report a problem" zip + "the game crashed last time" prompt

// the settings.bat lines for the current selection
static void write_env(FILE* f)
{
    fprintf(f, "set \"R2_RSX=%s\"\n", val(S_RENDERER));
    fprintf(f, "set \"RSX_DISPLAY=%s\"\n", val(S_DISPLAY));
    fprintf(f, "set \"RSX_WINDOW=%s\"\n", val(S_WINDOW));
    fprintf(f, "set \"RSX_RES_SCALE=%s\"\n", val(S_RES));
    fprintf(f, "set \"RSX_VSYNC=%s\"\n", val(S_VSYNC));
    fprintf(f, "set \"R2_FPS=%s\"\n", val(S_FPS));
    fprintf(f, "set \"PORT_CPU_PROFILE=%s\"\n", val(S_CPU));
    fprintf(f, "set \"RSX_ANISO=%s\"\n", val(S_ANISO));
    fprintf(f, "set \"RSX_FILTER=%s\"\n", val(S_FILTER));
    fprintf(f, "set \"RSX_SHARPEN=%s\"\n", val(S_SHARPEN));
    // AMD FSR 3.1 is RSX_FSR=1 on the RPCS3 renderer and RSX_FSR=3 on the native Vulkan one (1 = FSR1 there).
    // XeSS (4) only exists on the RPCS3 renderer; on the native one it falls back to FSR 3.1 as well.
    // Direct3D 12 (experimental) has all three: 3 = FSR 3.1, 4 = XeSS, 2 = DLSS (1 would be FSR1 there).
    const bool fsr3_native = (!strcmp(val(S_RENDERER), "vulkan") &&
                              (!strcmp(val(S_FSR), "1") || !strcmp(val(S_FSR), "4"))) ||
                             (!strcmp(val(S_RENDERER), "d3d12") && !strcmp(val(S_FSR), "1"));
    fprintf(f, "set \"RSX_FSR=%s\"\n", fsr3_native ? "3" : val(S_FSR));
    fprintf(f, "set \"RSX_UPSCALE=%s\"\n", g_set[S_FSR].sel ? val(S_UPSCALE) : "1");
    fprintf(f, "set \"R2_SHADER_MODE=%s\"\n", val(S_SHADER));
    for (size_t i = S_COUNT; i < g_set.size(); i++) {
        const Setting& s = g_set[i];
        if (!s.env) continue;
        const char* v = s.hidden ? s.choices[s.def].value : val((int)i);
        if (s.hidden && env_is_debug(s.env)) continue;      // logs / diagnostics / profiling: never from the launcher
        if (*v) fprintf(f, "set \"%s=%s\"\n", s.env, v);
    }
}

// ===========================================================================
// Keyboard & mouse controls (controls.txt, read by libs/input/cellPad.c)
// ===========================================================================
// Resistance 2's default PS3 layout (game func_002AC9EC): L1 aim, R1 fire, R2 alt fire,
// L2 crouch (tap) / sprint (hold), R3 melee, Cross jump, Circle grenade, Square reload /
// pick up, Triangle use / switch weapon, d-pad grenade type / flashlight / map / co-op.
// Several rows may press the same button (Crouch and Sprint are both L2); controls.txt
// keeps which row a key belongs to in its comment.
struct Act { const char* name; const char* pad; const char* group; const char* help; bool hidden; };
static const Act g_acts[] = {
    { "Move forward",        "LS_UP",      "Movement", "", false },
    { "Move back",           "LS_DOWN",    "Movement", "", false },
    { "Move left",           "LS_LEFT",    "Movement", "", false },
    { "Move right",          "LS_RIGHT",   "Movement", "", false },
    { "Jump",                "CROSS",      "Movement", "", false },
    { "Crouch",              "L2",         "Movement", "Tap to crouch or stand up. Follows the game's own control layout.", false },
    { "Sprint",              "L2",         "Movement", "Hold while moving to sprint.", false },
    { "Fire",                "R1",         "Combat", "", false },
    { "Aim / zoom",          "L1",         "Combat", "Aims down the sights or through the scope.", false },
    { "Alternate fire",      "R2",         "Combat", "Each weapon's secondary mode (Bullseye tag, Magnum detonate, "
                                                      "Auger shield...).", false },
    { "Reload / pick up weapon", "SQUARE", "Combat", "Tap to reload. Hold near a dropped weapon to pick it up.", false },
    { "Melee",               "R3",         "Combat", "", false },
    { "Switch weapon",       "TRIANGLE",   "Combat",     "Tap to switch weapon, hold for the weapon wheel. Same PS3 button "
                                                      "as Use (Triangle).", false },
    { "Next weapon (wheel)", "TRIANGLE",   "Combat", "Each notch of the mouse wheel switches weapon (a tap of Triangle).", false },
    { "Throw grenade",       "CIRCLE",     "Combat", "", false },
    { "Switch grenade type", "DPAD_UP",    "Combat", "Also zooms a sniper scope in.", false },
    { "Use / interact",      "INTERACT",   "Actions", "Doors, switches, vehicles, reviving a team-mate. The game's Triangle "
                                                       "button: with nothing to use it switches weapon.", false },
    { "Flashlight",          "DPAD_RIGHT", "Actions", "", false },
    { "Map",                 "DPAD_LEFT",  "Actions", "", false },
    { "Co-op: Grappler / Berserk", "DPAD_DOWN", "Actions", "Co-op abilities. Also zooms a sniper scope out.", false },
    { "Left stick click (L3)", "L3",       "Actions", "The left stick click: the game's crouch button when its controls "
                                                       "separate crouch from sprint. The Crouch keys follow that setting "
                                                       "by themselves.", false },
    { "Pause menu",          "START",      "Menus", "", false },
    { "Scoreboard / objectives", "SELECT", "Menus", "", false },
    { "Menu confirm",        "CROSS",      "Menus", "The Cross button: selects in menus (Jump does the same).", false },
    { "Menu back",           "CIRCLE",     "Menus", "The Circle button: goes back in menus (Throw grenade does the same).", false },
    { "Look up",             "RS_UP",      "Look with keys", "Optional: turn the camera with keys as well as the mouse.", false },
    { "Look down",           "RS_DOWN",    "Look with keys", "Optional: turn the camera with keys as well as the mouse.", false },
    { "Look left",           "RS_LEFT",    "Look with keys", "Optional: turn the camera with keys as well as the mouse.", false },
    { "Look right",          "RS_RIGHT",   "Look with keys", "Optional: turn the camera with keys as well as the mouse.", false },
};
static const int NACT = sizeof g_acts / sizeof g_acts[0];
static const int NSLOT = 3;            // the file may hold 3; the page shows 2 (a 3rd is kept)
static const int NSHOW = 2;
static std::string g_bind[NACT][NSLOT];
static double g_msens = 1.0, g_mads = 1.0, g_mzoom = 1.0; static int g_minv = 0, g_mdirect = 1;
static std::string g_mrelease = "F8";
static double g_mdeg = 0.05, g_mdz = 0.28, g_msmooth = 0.03;
static const char* g_padint_opts[][2] = {
    {"NONE","Same as Melee  (as on PS3)"},{"SQUARE","Square"},{"CIRCLE","Circle"},{"CROSS","Cross"},
    {"TRIANGLE","Triangle"},{"L1","L1"},{"R1","R1"},{"L2","L2"},{"R2","R2"},{"L3","L3  (left stick click)"},
    {"R3","R3  (right stick click)"},{"DPAD_UP","D-pad up"},{"DPAD_DOWN","D-pad down"},{"DPAD_LEFT","D-pad left"},
    {"DPAD_RIGHT","D-pad right"},
};
static const int NPADINT = sizeof g_padint_opts / sizeof g_padint_opts[0];
static int g_padint = 0;

// the defaults that ship in controls.txt: { key, row name } (the row gives the button)
static const char* g_default_binds[][2] = {
    {"W","Move forward"},{"S","Move back"},{"A","Move left"},{"D","Move right"},
    {"SPACE","Jump"},{"C","Crouch"},{"CTRL","Crouch"},{"SHIFT","Sprint"},
    {"MOUSE1","Fire"},{"MOUSE2","Aim / zoom"},{"MOUSE3","Alternate fire"},{"F","Alternate fire"},
    {"R","Reload / pick up weapon"},{"V","Melee"},{"MOUSE4","Melee"},
    {"Q","Switch weapon"},{"WHEELUP","Next weapon (wheel)"},{"WHEELDOWN","Next weapon (wheel)"},
    {"G","Throw grenade"},{"MOUSE5","Throw grenade"},{"1","Switch grenade type"},
    {"E","Use / interact"},{"T","Flashlight"},{"M","Map"},{"B","Co-op: Grappler / Berserk"},
    {"Z","Left stick click (L3)"},
    {"ESC","Pause menu"},{"TAB","Scoreboard / objectives"},{"ENTER","Pause menu"},{"BACKSPACE","Menu back"},
    {"UP","Look up"},{"DOWN","Look down"},{"LEFT","Look left"},{"RIGHT","Look right"},
};

static int act_of(const char* pad)
{
    for (int i = 0; i < NACT; i++) if (!_stricmp(g_acts[i].pad, pad)) return i;
    return -1;
}
static int act_named(const char* name)
{
    for (int i = 0; i < NACT; i++) if (!_stricmp(g_acts[i].name, name)) return i;
    return -1;
}
static void bind_add(int a, const char* key)
{
    for (int k = 0; k < NSLOT; k++) if (!_stricmp(g_bind[a][k].c_str(), key)) return;
    for (int k = 0; k < NSLOT; k++) if (g_bind[a][k].empty()) { g_bind[a][k] = key; return; }
}
// the row for a controls.txt line: the one its comment names, else the first row for
// that button with a free visible box, else the first row for that button
static int act_for_line(const char* pad, const char* comment)
{
    const int named = act_named(comment);
    if (named >= 0 && !_stricmp(g_acts[named].pad, pad)) return named;
    for (int i = 0; i < NACT; i++)
        if (!_stricmp(g_acts[i].pad, pad))
            for (int k = 0; k < NSHOW; k++) if (g_bind[i][k].empty()) return i;
    return act_of(pad);
}
// keys fill the boxes from the left (a cleared first key lets the second move up)
static void ctl_compact()
{
    for (int a = 0; a < NACT; a++) {
        std::string keep[NSLOT]; int n = 0;
        for (int k = 0; k < NSLOT; k++) if (!g_bind[a][k].empty()) keep[n++] = g_bind[a][k];
        for (int k = 0; k < NSLOT; k++) g_bind[a][k] = k < n ? keep[k] : std::string();
    }
}
static void ctl_defaults()
{
    for (auto& r : g_bind) for (auto& k : r) k.clear();
    for (auto& d : g_default_binds) { int a = act_named(d[1]); if (a >= 0) bind_add(a, d[0]); }
    g_msens = 1.0; g_mads = 1.0; g_mzoom = 1.0; g_minv = 0; g_mdirect = 1; g_mrelease = "F8"; g_mdeg = 0.05; g_mdz = 0.28; g_msmooth = 0.03;
    g_padint = 0;
}
// rows no other row stands in for: their last key can't be cleared
static bool act_required(int a)
{
    if (!_strnicmp(g_acts[a].pad, "RS_", 3)) return false;
    static const char* const opt[] = { "Next weapon (wheel)", "Menu confirm", "Menu back" };
    for (const char* o : opt) if (!_stricmp(g_acts[a].name, o)) return false;
    return true;
}
static int act_keys(int a)
{
    int n = 0;
    for (int k = 0; k < NSLOT; k++) if (!g_bind[a][k].empty()) n++;
    return n;
}
// a row's default keys back, those no other row uses now; returns how many
static int act_restore(int a)
{
    int n = 0;
    for (auto& d : g_default_binds) {
        if (_stricmp(d[1], g_acts[a].name)) continue;
        bool used = false;
        for (int b = 0; b < NACT; b++) for (int k = 0; k < NSLOT; k++)
            if (!_stricmp(g_bind[b][k].c_str(), d[0])) used = true;
        if (!used) { bind_add(a, d[0]); n++; }
    }
    return n;
}
// controls.txt as this launcher last read or wrote it (write time + size). The game's in-game key binding page
// (F9) writes the same file while the launcher stays open; ctl_refresh() adopts such edits instead of letting the
// next save (Play, any Controls change) put the launcher's stale copy back (GitHub #28).
static unsigned long long g_ctl_stamp = 0;
static unsigned long long ctl_file_stamp()
{
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!GetFileAttributesExA(path_of("controls.txt").c_str(), GetFileExInfoStandard, &a)) return 0;
    return ((unsigned long long)a.ftLastWriteTime.dwHighDateTime << 32 | a.ftLastWriteTime.dwLowDateTime) ^
           ((unsigned long long)a.nFileSizeLow << 7);
}
static void ctl_load()
{
    g_ctl_stamp = ctl_file_stamp();
    g_msens = 1.0; g_mads = 1.0; g_mzoom = 1.0;
    g_ctl_migrated = false;
    FILE* f = fopen(path_of("controls.txt").c_str(), "r");
    if (!f) {
        ctl_defaults();
        if (!g_migrated_adssens.empty()) {
            g_mads = atof(g_migrated_adssens.c_str());
            if (g_mads < 0.05) g_mads = 0.05; if (g_mads > 3.0) g_mads = 3.0;
            g_ctl_migrated = true;
            g_migrated_adssens.clear();
        }
        return;
    }
    for (auto& r : g_bind) for (auto& k : r) k.clear();
    bool have_ads = false;
    char line[256];
    while (fgets(line, sizeof line, f)) {
        char cmt[128] = "";
        if (char* h = strchr(line, '#')) {
            *h = 0; h++;
            while (*h == ' ' || *h == '\t') h++;
            snprintf(cmt, sizeof cmt, "%s", h);
            for (size_t n = strlen(cmt); n && (cmt[n - 1] == '\n' || cmt[n - 1] == '\r' || cmt[n - 1] == ' '); n--) cmt[n - 1] = 0;
        }
        char* eq = strchr(line, '='); if (!eq) continue;
        *eq = 0;
        char k[64] = "", v[64] = "";
        if (sscanf(line, " %63s", k) != 1 || sscanf(eq + 1, " %63s", v) != 1) continue;
        if (!_stricmp(k, "mouse_sensitivity")) { g_msens = atof(v); continue; }
        if (!_stricmp(k, "mouse_ads_sensitivity")) { g_mads = atof(v); have_ads = true; continue; }
        if (!_stricmp(k, "mouse_zoom_slowdown")) { g_mzoom = atof(v); continue; }
        if (!_stricmp(k, "mouse_invert_y")) { g_minv = atoi(v); continue; }
        if (!_stricmp(k, "mouse_look")) { g_mdirect = _stricmp(v, "stick") ? 1 : 0; continue; }
        if (!_stricmp(k, "mouse_release_key")) { g_mrelease = v; continue; }
        if (!_stricmp(k, "mouse_degrees_per_count")) { g_mdeg = atof(v); continue; }
        if (!_stricmp(k, "mouse_deadzone")) { g_mdz = atof(v); continue; }
        if (!_stricmp(k, "mouse_smoothing")) { g_msmooth = atof(v); continue; }
        if (!_stricmp(k, "pad_interact")) {
            g_padint = 0;
            for (int i = 0; i < NPADINT; i++) if (!_stricmp(v, g_padint_opts[i][0])) g_padint = i;
            continue; }
        const int a = act_for_line(v, cmt);
        if (a >= 0) { for (char* p = k; *p; p++) *p = (char)toupper((unsigned char)*p); bind_add(a, k); }
    }
    fclose(f);
    if (!have_ads && !g_migrated_adssens.empty()) { g_mads = atof(g_migrated_adssens.c_str()); g_ctl_migrated = true; }
    g_migrated_adssens.clear();
    if (g_msens < 0.1) g_msens = 0.1; if (g_msens > 4.0) g_msens = 4.0;
    if (g_mads < 0.05) g_mads = 0.05; if (g_mads > 3.0) g_mads = 3.0;
    if (g_mzoom < 0.0) g_mzoom = 0.0; if (g_mzoom > 2.0) g_mzoom = 2.0;
}
static bool ctl_save()
{
    ctl_compact();
    FILE* f = fopen(path_of("controls.txt").c_str(), "w");
    if (!f) return false;
    fprintf(f, "# Resistance 2 PC port -- keyboard & mouse controls.\n"
               "# Edit these in Launcher.exe -> Controls, or by hand: KEY = ACTION, one per line.\n"
               "# KEYS:    A-Z 0-9 F1-F12 SPACE SHIFT CTRL ALT TAB ENTER ESC BACKSPACE UP DOWN LEFT RIGHT\n"
               "#          CAPSLOCK INSERT DELETE HOME END PGUP PGDN NUM0-NUM9\n"
               "#          GRAVE MINUS EQUALS LBRACKET RBRACKET BACKSLASH SEMICOLON APOSTROPHE COMMA PERIOD SLASH\n"
               "#          MOUSE1 (left) MOUSE2 (right) MOUSE3 (middle) MOUSE4 MOUSE5 WHEELUP WHEELDOWN\n"
               "# ACTIONS: LS_UP LS_DOWN LS_LEFT LS_RIGHT (move)  RS_UP RS_DOWN RS_LEFT RS_RIGHT (look)\n"
               "#          CROSS CIRCLE SQUARE TRIANGLE L1 R1 L2 R2 L3 R3 START SELECT\n"
               "#          DPAD_UP DPAD_DOWN DPAD_LEFT DPAD_RIGHT\n"
               "#          INTERACT (presses Triangle; on-screen prompts to use something show this key)\n"
               "# A key may be listed more than once to press several things. The comment after a\n"
               "# binding is the launcher row it belongs to (and picks the key shown in prompts).\n\n");
    for (int a = 0; a < NACT; a++)
        for (int k = 0; k < NSLOT; k++)
            if (!g_bind[a][k].empty())
                fprintf(f, "%-10s = %-10s # %s\n", g_bind[a][k].c_str(), g_acts[a].pad, g_acts[a].name);
    fprintf(f, "\n# Mouse\n");
    fprintf(f, "mouse_sensitivity = %.2f\n", g_msens);
    fprintf(f, "mouse_ads_sensitivity = %.2f\n", g_mads);
    fprintf(f, "mouse_zoom_slowdown = %.2f   # 0 = same speed as hip-fire, 1 = scale by zoom (default), up to 2\n", g_mzoom);
    fprintf(f, "mouse_invert_y = %d\n", g_minv);
    fprintf(f, "mouse_look = %s        # direct: the mouse turns the camera 1:1 on foot; stick: old stick emulation\n", g_mdirect ? "direct" : "stick");
    fprintf(f, "mouse_degrees_per_count = %.3f   # direct look speed (x mouse_sensitivity, x the game's Look Sensitivity)\n", g_mdeg);
    fprintf(f, "mouse_deadzone = %.2f      # stick emulation only\n", g_mdz);
    fprintf(f, "mouse_smoothing = %.2f     # stick emulation only, seconds\n", g_msmooth);
    fprintf(f, "mouse_release_key = %s     # free / recapture the mouse cursor\n", g_mrelease.c_str());
    fclose(f);
    g_ctl_stamp = ctl_file_stamp();
    return true;
}
// controls.txt changed on disk since this launcher read / wrote it (the game's F9 key binding page, an editor):
// read it again. True when it was reloaded.
static bool ctl_refresh()
{
    const unsigned long long s = ctl_file_stamp();
    if (!s || s == g_ctl_stamp) return false;
    ctl_load();
    return true;
}

// key name for a captured input (names the game's controls.txt reader knows)
static const char* vk_name(int vk)
{
    static char one[2];
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) { one[0] = (char)vk; one[1] = 0; return one; }
    if (vk >= VK_F1 && vk <= VK_F12) { static char fn[4]; snprintf(fn, sizeof fn, "F%d", vk - VK_F1 + 1); return fn; }
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) { static char nn[5]; snprintf(nn, sizeof nn, "NUM%d", vk - VK_NUMPAD0); return nn; }
    switch (vk) {
    case VK_SPACE: return "SPACE"; case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT: return "SHIFT";
    case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL: return "CTRL"; case VK_MENU: case VK_LMENU: case VK_RMENU: return "ALT";
    case VK_TAB: return "TAB"; case VK_RETURN: return "ENTER"; case VK_ESCAPE: return "ESC"; case VK_BACK: return "BACKSPACE";
    case VK_UP: return "UP"; case VK_DOWN: return "DOWN"; case VK_LEFT: return "LEFT"; case VK_RIGHT: return "RIGHT";
    case VK_CAPITAL: return "CAPSLOCK"; case VK_INSERT: return "INSERT"; case VK_DELETE: return "DELETE";
    case VK_HOME: return "HOME"; case VK_END: return "END"; case VK_PRIOR: return "PGUP"; case VK_NEXT: return "PGDN";
    case VK_OEM_3: return "GRAVE"; case VK_OEM_MINUS: return "MINUS"; case VK_OEM_PLUS: return "EQUALS";
    case VK_OEM_4: return "LBRACKET"; case VK_OEM_6: return "RBRACKET"; case VK_OEM_5: return "BACKSLASH";
    case VK_OEM_1: return "SEMICOLON"; case VK_OEM_7: return "APOSTROPHE"; case VK_OEM_COMMA: return "COMMA";
    case VK_OEM_PERIOD: return "PERIOD"; case VK_OEM_2: return "SLASH";
    }
    return NULL;
}
static std::string pretty(const std::string& k)
{
    static const struct { const char* n; const char* p; } t[] = {
        {"MOUSE1","Left mouse"},{"MOUSE2","Right mouse"},{"MOUSE3","Middle mouse"},{"MOUSE4","Mouse 4"},{"MOUSE5","Mouse 5"},
        {"WHEELUP","Wheel up"},{"WHEELDOWN","Wheel down"},{"SPACE","Space"},{"SHIFT","Shift"},{"CTRL","Ctrl"},{"ALT","Alt"},
        {"TAB","Tab"},{"ENTER","Enter"},{"ESC","Esc"},{"BACKSPACE","Backspace"},{"UP","Up arrow"},{"DOWN","Down arrow"},
        {"LEFT","Left arrow"},{"RIGHT","Right arrow"},{"CAPSLOCK","Caps Lock"},{"INSERT","Insert"},{"DELETE","Delete"},
        {"HOME","Home"},{"END","End"},{"PGUP","Page Up"},{"PGDN","Page Down"},
        {"GRAVE","`"},{"MINUS","-"},{"EQUALS","="},
        {"LBRACKET","["},{"RBRACKET","]"},{"BACKSLASH","\\"},{"SEMICOLON",";"},{"APOSTROPHE","'"},{"COMMA",","},{"PERIOD","."},{"SLASH","/"},
    };
    for (auto& e : t) if (!_stricmp(k.c_str(), e.n)) return e.p;
    if (k.size() == 4 && !_strnicmp(k.c_str(), "NUM", 3)) return std::string("Numpad ") + k[3];
    return k;
}

// ===========================================================================
// Drawing: palette, DPI, fonts
// ===========================================================================
static const Color C_SIDEBAR(255, 17, 18, 20), C_BG(255, 24, 25, 28), C_PANEL(255, 31, 33, 37),
    C_CTL(255, 40, 43, 48), C_CTL_HOT(255, 52, 56, 62), C_BORDER(255, 58, 62, 69),
    C_TEXT(255, 236, 236, 236), C_DIM(255, 150, 156, 164), C_FAINT(255, 104, 110, 118),
    C_ACCENT(255, 222, 130, 44), C_ACCENT_HOT(255, 240, 150, 62), C_ACCENT_DIM(255, 96, 62, 30),
    C_ON_ACCENT(255, 24, 18, 12), C_WARN(255, 236, 190, 90);

static double g_s = 1.0;                 // DPI scale
static int S(double v) { return (int)lround(v * g_s); }
static float SF(double v) { return (float)(v * g_s); }

static ULONG_PTR g_gdip;
static Font *f_title, *f_sub, *f_tiny, *f_h1, *f_h2, *f_body, *f_small, *f_btn, *f_play, *f_nav;
static Font *f_hero, *f_hero_sub, *f_hero_play, *f_status;
static std::wstring g_fam_ui = L"Segoe UI", g_fam_ui_semi = L"Segoe UI Semibold", g_fam_title = L"Segoe UI Semibold";

static bool family_ok(const wchar_t* n) { FontFamily ff(n); return ff.IsAvailable() != FALSE; }
static Font* mkfont(const std::wstring& fam, double px, int style)
{
    FontFamily ff(fam.c_str());
    if (!ff.IsAvailable()) { FontFamily gf(L"Tahoma"); return new Font(&gf, SF(px), style, UnitPixel); }
    return new Font(&ff, SF(px), style, UnitPixel);
}
static void make_fonts()
{
    Font* all[] = { f_title, f_sub, f_tiny, f_h1, f_h2, f_body, f_small, f_btn, f_play, f_nav, f_hero, f_hero_sub, f_hero_play, f_status };
    for (Font* f : all) delete f;
    if (!family_ok(L"Segoe UI")) { g_fam_ui = L"Tahoma"; }
    if (family_ok(L"Segoe UI Semibold")) g_fam_ui_semi = L"Segoe UI Semibold"; else g_fam_ui_semi = g_fam_ui;
    if (family_ok(L"Bahnschrift SemiBold Condensed")) g_fam_title = L"Bahnschrift SemiBold Condensed";
    else if (family_ok(L"Bahnschrift")) g_fam_title = L"Bahnschrift";
    else g_fam_title = g_fam_ui_semi;
    const bool semi = g_fam_ui_semi != g_fam_ui;
    f_title = mkfont(g_fam_title, 34, FontStyleBold * (g_fam_title == g_fam_ui));
    f_sub   = mkfont(g_fam_title, 15, FontStyleRegular);
    f_tiny  = mkfont(g_fam_ui, 11, FontStyleRegular);
    f_h1    = mkfont(g_fam_ui_semi, 24, semi ? FontStyleRegular : FontStyleBold);
    f_h2    = mkfont(g_fam_ui_semi, 13, semi ? FontStyleRegular : FontStyleBold);
    f_body  = mkfont(g_fam_ui, 14.5, FontStyleRegular);
    f_small = mkfont(g_fam_ui, 12.5, FontStyleRegular);
    f_btn   = mkfont(g_fam_ui_semi, 14, semi ? FontStyleRegular : FontStyleBold);
    f_play  = mkfont(g_fam_title, 24, FontStyleRegular);
    f_nav   = mkfont(g_fam_ui, 15, FontStyleRegular);
    f_hero      = mkfont(g_fam_title, 60, FontStyleBold * (g_fam_title == g_fam_ui));
    f_hero_sub  = mkfont(g_fam_title, 18, FontStyleRegular);
    f_hero_play = mkfont(g_fam_title, 30, FontStyleRegular);
    f_status    = mkfont(g_fam_ui_semi, 17, semi ? FontStyleRegular : FontStyleBold);
}

static void round_rect(GraphicsPath& p, RectF r, float rad)
{
    const float d = rad * 2;
    if (rad <= 0.5f) { p.AddRectangle(r); return; }
    p.AddArc(r.X, r.Y, d, d, 180, 90);
    p.AddArc(r.X + r.Width - d, r.Y, d, d, 270, 90);
    p.AddArc(r.X + r.Width - d, r.Y + r.Height - d, d, d, 0, 90);
    p.AddArc(r.X, r.Y + r.Height - d, d, d, 90, 90);
    p.CloseFigure();
}
static void fill_rr(Graphics& g, RectF r, float rad, const Color& c)
{
    GraphicsPath p; round_rect(p, r, rad); SolidBrush b(c); g.FillPath(&b, &p);
}
static void stroke_rr(Graphics& g, RectF r, float rad, const Color& c, float w)
{
    GraphicsPath p; round_rect(p, r, rad); Pen pen(c, w); g.DrawPath(&pen, &p);
}
static std::wstring W(const std::string& s)
{
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), NULL, 0);
    std::wstring w(n, 0); MultiByteToWideChar(CP_UTF8, 0, s.c_str(), (int)s.size(), &w[0], n); return w;
}
enum { AL_L = 0, AL_C = 1, AL_R = 2 };
static void text(Graphics& g, const std::wstring& t, Font* f, const Color& c, RectF r, int h = AL_L, bool vcenter = true,
                 bool wrap = false)
{
    StringFormat sf;
    sf.SetAlignment(h == AL_C ? StringAlignmentCenter : h == AL_R ? StringAlignmentFar : StringAlignmentNear);
    sf.SetLineAlignment(vcenter ? StringAlignmentCenter : StringAlignmentNear);
    sf.SetTrimming(StringTrimmingEllipsisCharacter);
    if (!wrap) sf.SetFormatFlags(StringFormatFlagsNoWrap);
    SolidBrush b(c);
    g.DrawString(t.c_str(), -1, f, r, &sf, &b);
}
static float text_h(Graphics& g, const std::wstring& t, Font* f, float w)
{
    RectF out; g.MeasureString(t.c_str(), -1, f, RectF(0, 0, w, 10000), &out);
    return out.Height;
}

// ===========================================================================
// Widgets: rebuilt by layout() for the current page, then painted / hit-tested
// ===========================================================================
enum WType { W_NAV, W_PLAY, W_BUTTON, W_DROP, W_SLIDER, W_TOGGLE, W_KEY, W_KEYX, W_ROW };
struct Widget {
    WType t; RectF r; int id = 0, sub = 0;
    bool scroll = true;          // lives in the scrolling content area
    std::string title, help;     // for the help strip
    bool disabled = false;
};
// --page N opens page N (the order below; README "Launcher"; 11 = Home). launcher_cats.inc places the options on the
// pages. Home is listed first in the sidebar (g_nav_order) but numbered last, so the older page numbers still work.
enum Page { P_DISPLAY, P_GRAPHICS, P_UPSCALE, P_PERF, P_CONTROLS, P_AUDIO, P_UI, P_ADVANCED, P_TROPHIES, P_TOOLS,
            P_ABOUT, P_HOME, P_EXTRAS, P_COUNT };
static const char* g_page_name[P_COUNT] = { "Display", "Graphics", "Upscaling & Frame Gen", "Performance", "Controls",
                                            "Audio", "Interface & Notifications", "Advanced", "Trophies",
                                            "Saves & tools", "About", "Home", "Extras" };
static const int g_nav_order[P_COUNT] = { P_HOME, P_DISPLAY, P_GRAPHICS, P_UPSCALE, P_PERF, P_CONTROLS, P_AUDIO, P_UI,
                                          P_ADVANCED, P_TROPHIES, P_TOOLS, P_EXTRAS, P_ABOUT };
static int g_page = P_HOME;
static float g_nav_end = 0;              // bottom of the last sidebar item (the art starts below it)
static std::vector<Widget> g_w;
static float g_scroll[P_COUNT], g_content_h = 0;
static int g_hot = -1, g_press = -1;
static RectF g_view;                     // content viewport (client coordinates)
static HWND g_hw;

// dropdown overlay
enum { DD_SETTING = 1, DD_PADINT, DD_MLOOK };
static struct { bool open = false; int kind = 0, idx = 0, hot = -1; RectF anchor, list; float item_h = 0; } g_dd;
// sliders
enum { SL_FOV = 1, SL_SENS, SL_ADS_SENS, SL_ZOOM_SENS };
static int g_drag = 0;                   // slider being dragged
// toggles
enum { TG_INVERT = 1 };
// buttons
enum { BT_RESET_CTL = 1, BT_RESET_GFX, BT_FOLDER, BT_LOGS, BT_WEB, BT_CONTROLS_TXT, BT_SAVES, BT_SHOTS, BT_RESET_ALL, BT_REBUILD_SHADERS, BT_REPORT, BT_DECK, BT_HANDHELD, BT_COMPENDIUM, BT_ADD_STEAM, BT_SHARE_COPY, BT_SHARE_PASTE,
       BT_HOME_PLAY = 60, BT_HOME_UPDATE, BT_HOME_SETTINGS };
// key capture
static int g_cap_a = -1, g_cap_k = -1;   // action/slot being captured (-2 = mouse release key)
static std::wstring g_toast, g_toast_sub; static DWORD g_toast_until = 0;

static void toast(const std::string& s) { g_toast = W(s); g_toast_sub.clear(); g_toast_until = GetTickCount() + 5000; SetTimer(g_hw, 1, 5100, NULL); }

// GitHub #19 / #28: 0.3.0 pressed the PS3 default buttons, so with the game's controls on a preset that swaps
// L1 / R2 the advice was Aim on F and Alternate fire on right mouse. Since 0.3.1 keys follow the game's layout
// and that file feels mirrored; updates keep it (a changed controls.txt). Said at every start while it matches.
static bool ctl_has(int a, const char* key)
{
    for (int k = 0; a >= 0 && k < NSLOT; k++) if (!_stricmp(g_bind[a][k].c_str(), key)) return true;
    return false;
}
static void ctl_note_old_swap()
{
    const int aim = act_named("Aim / zoom"), alt = act_named("Alternate fire");
    if (!ctl_has(aim, "F") || ctl_has(aim, "MOUSE2") || !ctl_has(alt, "MOUSE2")) return;
    toast("Aim is on F and right mouse is Alternate fire: the old 0.3.0 workaround.");
    g_toast_sub = W("Keys follow the game's own controller layout since 0.3.1, so this feels swapped. Controls > Restore "
                    "default controls, or put Aim / zoom on right mouse and Alternate fire on F.");
    g_toast_until = GetTickCount() + 15000; SetTimer(g_hw, 1, 15100, NULL);
}

// ---- offline shader scan state (see the shaderscan block above click()) ----
enum { WM_SCAN_PROGRESS = WM_APP + 0x53, WM_SCAN_DONE };
static SRWLOCK g_scan_lock = SRWLOCK_INIT;
static struct {
    bool active = false, checked = false, quit = false;
    HANDLE thread = NULL, proc = NULL;    // proc: guarded by g_scan_lock
    bool cancel = false;                  // guarded by g_scan_lock
    bool ran = false;                     // the scan itself started (not only --check); guarded
    std::string phase, error;             // guarded
    unsigned done = 0, total = 0;         // guarded
    int exit_code = 0;
    DWORD t0 = 0;
    RectF skip_btn;
    int kind = 0;                         // SCAN_SHADERS / SCAN_HDUI / SCAN_HDUI_REMOVE (no Cancel)
    std::string summary;                  // guarded; HD UI: the helper's "@summary" line
    unsigned eta = 0;                     // guarded; HD UI: seconds left ("@eta"), 0 = not known yet
} g_scan;
enum { SCAN_SHADERS, SCAN_HDUI, SCAN_HDUI_REMOVE };
static bool shc_game_running();
static void hdui_start();
static void hdui_remove();
static bool hdui_have_pack();

static int dd_count(int kind, int idx)
{
    if (kind == DD_SETTING) return (int)g_set[idx].choices.size();
    if (kind == DD_PADINT) return NPADINT;
    return 2;
}
static std::string dd_label(int kind, int idx, int i)
{
    if (kind == DD_SETTING) return g_set[idx].choices[i].label;
    if (kind == DD_PADINT) return g_padint_opts[i][1];
    return i == 0 ? "Direct  (recommended)" : "Classic  (stick emulation)";
}
static int dd_sel(int kind, int idx)
{
    if (kind == DD_SETTING) return g_set[idx].sel;
    if (kind == DD_PADINT) return g_padint;
    return g_mdirect ? 0 : 1;
}
// the choice detect_hardware() recommends for this PC
static bool dd_recommended(int kind, int idx, int i) { return kind == DD_SETTING && g_detected && i == g_set[idx].def; }
static void dd_set(int kind, int idx, int i)
{
    if (kind == DD_SETTING) { g_set[idx].sel = i; save_settings(); }
    else if (kind == DD_PADINT) { g_padint = i; ctl_save(); }
    else { g_mdirect = i == 0; ctl_save(); }
}

// ---- layout ---------------------------------------------------------------
static const float SIDEBAR = 236, PAD = 40, FOOT = 76, ROWH = 52, CTLW = 340;

static Widget& add(WType t, RectF r, int id = 0, int sub = 0, bool scroll = true)
{
    g_w.push_back(Widget()); Widget& w = g_w.back(); w.t = t; w.r = r; w.id = id; w.sub = sub; w.scroll = scroll; return w;
}
struct Lay { float x, y, w; };          // content coordinates (unscrolled), unscaled-logical * s


struct Deco { int kind; RectF r; std::string s; };      // labels and headings (painted, not hit)
static std::vector<Deco> g_deco;
enum { D_H1, D_INTRO, D_H2, D_LABEL, D_LABEL_DIM, D_GROUP, D_NOTE, D_ABOUT_TITLE, D_ABOUT_TEXT, D_KEYCOL, D_PANEL, D_REC, D_TROPHY,
       D_BANNER, D_HERO, D_HERO_SUB, D_STATUS, D_STATUS_WARN, D_BULLET };

static void deco(int kind, RectF r, const std::string& s) { g_deco.push_back({ kind, r, s }); }

// only_renderer may list several renderers: "rpcs3|d3d12"
static bool renderer_in(const char* list, const char* r)
{
    const size_t n = strlen(r);
    for (const char* p = list; *p;) {
        const char* e = strchr(p, '|');
        const size_t k = e ? (size_t)(e - p) : strlen(p);
        if (k == n && !strncmp(p, r, n)) return true;
        if (!e) break;
        p = e + 1;
    }
    return false;
}

static void layout_setting_row(float x, float& y, float w, int si)
{
    Setting& s = g_set[si];
    const bool dis = (si == S_WINDOW && strcmp(val(S_DISPLAY), "windowed") != 0) ||
                     (si == S_UPSCALE && g_set[S_FSR].sel == 0) ||
                     (si == S_SHADER && strcmp(val(S_RENDERER), "rpcs3") != 0) ||
                     (s.only_renderer && !renderer_in(s.only_renderer, val(S_RENDERER)));
    Widget& row = add(W_ROW, RectF(x - SF(12), y, w + SF(24), SF(ROWH)), si);
    row.title = s.title; row.help = s.help; row.disabled = dis;
    deco(dis ? D_LABEL_DIM : D_LABEL, RectF(x, y, w - SF(CTLW) - SF(16), SF(ROWH)), s.title);
    Widget& d = add(W_DROP, RectF(x + w - SF(CTLW), y + SF(9), SF(CTLW), SF(ROWH - 18)), DD_SETTING, si);
    d.title = s.title; d.help = s.help; d.disabled = dis;
    y += SF(ROWH);
}

// differs from the recommendation (the window size and display mode are personal taste)
static bool differs_from_recommended()
{
    for (size_t i = 0; i < g_set.size(); i++)
        if (i != S_DISPLAY && i != S_WINDOW && g_set[i].section < SEC_PC &&
            g_set[i].sel != g_set[i].def) return true;
    return false;
}

// "Recommended for your PC": what was detected, what it recommends, and the button that applies it
static void layout_recommend_panel(float x, float& y, float w)
{
    const float top = y;
    deco(D_PANEL, RectF(x - SF(12), top, w + SF(24), SF(150)), "");
    y += SF(12);
    deco(D_H2, RectF(x, y, w, SF(22)), "RECOMMENDED FOR YOUR PC"); y += SF(26);
    deco(D_REC, RectF(x, y, w, SF(24)), g_rec_desc); y += SF(26);
    deco(D_NOTE, RectF(x, y, w, SF(36)), g_hw_desc); y += SF(40);
    Widget& b = add(W_BUTTON, RectF(x, y, SF(250), SF(36)), BT_RESET_GFX);
    b.title = "Auto-detect (recommended)";
    b.help = "Detects your PC again and applies the recommended settings. Keys and mouse settings are not changed.";
    Widget& bd = add(W_BUTTON, RectF(x + SF(262), y, SF(190), SF(36)), BT_DECK);
    bd.title = "Preset: Steam Deck";
    bd.help = "Battery-friendly Steam Deck settings: 1280 x 800 at 40 fps (set the screen to 40 Hz). Picked automatically on a Deck.";
    deco(D_LABEL_DIM, RectF(x + SF(468), y, w - SF(468), SF(36)),
         differs_from_recommended() ? "Custom settings" : "Using recommended");
    y = top + SF(150) + SF(22);
}

// Graphics > PC REMASTER (launcher_cats.inc): the handheld preset button under the remaster rows
static void layout_remaster_graphics_buttons(float x, float& y, float w)
{
    (void)w;
    Widget& bh = add(W_BUTTON, RectF(x, y, SF(250), SF(36)), BT_HANDHELD);
    bh.title = "Preset: Handheld 800p";
    bh.help = "Settings for handheld PCs (Steam Deck, ROG Ally, Legion Go): 1280 x 800 with FSR 3.1, larger UI, "
              "60 or 40 fps. Auto-detect undoes it.";
    y += SF(44);
}

// ---- Trophies page (launcher_trophies.inc): the game's trophy list and icons (its TROPHY.TRP, from gamefiles) and
// the unlocks the game recorded (gamedata\\trophies\\<id>.json and Saved Games\\Resistance 2\\trophies.json). Read-only.
#define LT_GAME "Resistance 2"
#include "launcher_trophies.inc"

static void play();
static void reload_art();
#define LX_USER_DIR "Resistance 2"            // Saved Games\<this> (Save location)
#define LX_TITLE_IDS "BCES00226", "BCUS98120", "BCJS30059", "BCAS20055", "BCKS10114"   // RPCS3 import; first = fallback region
#include "launcher_extra.inc"               // PC extras options, Saves & tools page, benchmark
#include "launcher_cats.inc"                // which options each page lists
#include "launcher_steam.inc"               // Extras: Add to Steam
#include "launcher_taskbar.inc"                // shader scan / HD UI pack progress on the taskbar button
#define SHARE_GAME_TAG "R2"
#include "launcher_share.inc"               // Extras: settings share code

// ---- Home page: key art banner, title, version, Play, status, what's new, this PC ----------------------------
#define PORT_RELEASE_VERSION "0.4.3-beta"
// the version shown in the launcher: this build's release, or the VERSION file when an update made it newer
static const std::string& port_version()
{
    static std::string v;
    if (v.empty()) {
        const std::string f = dist_read_line(path_of("VERSION"));
        v = (!f.empty() && dist_newer(f.c_str(), PORT_RELEASE_VERSION)) ? f : PORT_RELEASE_VERSION;
    }
    return v;
}
static const char* const g_whats_new[] = {
    "AMD crash in Twin Falls fixed (#44).",
    "No more multi-second freezes in Badlands.",
    "Wider FOV: no grey holes in camera shots (#34).",
    "Shader compile can no longer be skipped by a stray click.",
};
static std::string game_files_missing();
static const std::string& home_missing()     // game_files_missing(), re-checked at most every 2 s (layout runs often)
{
    static std::string m; static DWORD t = 0; static bool have = false;
    if (!have || GetTickCount() - t > 2000) { m = game_files_missing(); t = GetTickCount(); have = true; }
    return m;
}
// the update check (launcher_dist.inc) for the line next to the version; "" = no check runs (no VERSION file)
static std::string home_update_state()
{
    if (!g_dist_checking) return dist_updates_on() ? "" : "Update check off";
    if (g_dist_upd_done != 2) return "Checking for updates...";
    if (g_dist_upd_tag[0]) return std::string("Update available: ") + g_dist_upd_tag;
    if (g_dist_upd_fail) return "Could not check for updates";
    return "Up to date";
}
static float measure_h(const std::string& s, Font* f, float w)
{
    HDC dc = GetDC(g_hw);
    float h;
    { Graphics g(dc); h = text_h(g, W(s), f, w); }
    ReleaseDC(g_hw, dc);
    return h;
}
static void layout_home(float cw, float ch, float& y)
{
    const float bx = SF(SIDEBAR), bw = cw - bx;
    const float bh = std::max(SF(250), std::min(SF(460), ch * 0.46f));
    deco(D_BANNER, RectF(bx, 0, bw, bh), "");
    const float x = bx + SF(48), w = std::min(bw - SF(96), SF(980));
    deco(D_HERO, RectF(x, bh - SF(118), w, SF(70)), "RESISTANCE 2");
    { std::string v = port_version(); for (auto& c : v) c = (char)toupper((unsigned char)c);
      deco(D_HERO_SUB, RectF(x + SF(3), bh - SF(50), w, SF(24)), "PC PORT  \xC2\xB7  " + v + "\t" + home_update_state()); }
    y = bh + SF(22);

    Widget& pb = add(W_BUTTON, RectF(x, y, SF(220), SF(58)), BT_HOME_PLAY);
    pb.title = "Play"; pb.help = "Saves your settings and starts the game.";
    const bool update = g_dist_upd_done == 2 && g_dist_upd_tag[0];
    const std::string& missing = home_missing();
    float sw = w - SF(244);
    if (update) {
        Widget& ub = add(W_BUTTON, RectF(x + w - SF(170), y + SF(11), SF(170), SF(36)), BT_HOME_UPDATE);
        ub.title = "Update"; ub.help = "Shows what is new and installs the update. Your settings and saves are kept.";
        sw -= SF(186);
    }
    std::string s1, s2;
    if (!missing.empty()) {
        s1 = "Setup needed";
        size_t e = std::min(missing.find(". "), missing.find('\n'));
        if (e != std::string::npos && missing[e] == '.') e++;
        s2 = missing.substr(0, e);
    } else if (update) {
        s1 = std::string("Update available: ") + g_dist_upd_tag;
        s2 = "You have " + port_version() + ".";
    } else {
        s1 = "Ready to play";
        s2 = differs_from_recommended() ? "Custom settings (Auto-detect restores the recommended ones)."
                                        : "Recommended settings for your PC.";
    }
    deco(missing.empty() ? D_STATUS : D_STATUS_WARN, RectF(x + SF(244), y + SF(4), sw, SF(26)), s1);
    deco(D_LABEL_DIM, RectF(x + SF(244), y + SF(30), sw, SF(24)), s2);
    y += SF(58) + SF(28);

    // what's new (left) and this PC (right; below it in a narrow window)
    const bool cols = w >= SF(640);
    const float pad = SF(20), gap = SF(20);
    const float pw2 = cols ? SF(290) : w, pw1 = cols ? w - pw2 - gap : w;
    float h1 = pad + SF(30);
    std::vector<float> bh1;
    for (const char* l : g_whats_new) { bh1.push_back(measure_h(l, f_body, pw1 - 2 * pad - SF(18))); h1 += bh1.back() + SF(8); }
    h1 += pad - SF(8);
    const std::string rec = "Recommended: " + g_rec_desc;
    const float hw_h = measure_h(g_hw_desc, f_small, pw2 - 2 * pad), rec_h = measure_h(rec, f_small, pw2 - 2 * pad);
    float h2 = pad + SF(30) + hw_h + SF(6) + rec_h + SF(14) + SF(36) + pad;
    if (cols) h1 = h2 = std::max(h1, h2);

    deco(D_PANEL, RectF(x, y, pw1, h1), "");
    float ty = y + pad;
    std::string head = "WHAT'S NEW IN " PORT_RELEASE_VERSION;
    for (auto& c : head) c = (char)toupper((unsigned char)c);
    deco(D_H2, RectF(x + pad, ty, pw1 - 2 * pad, SF(22)), head);
    ty += SF(30);
    for (size_t i = 0; i < bh1.size(); i++) {
        deco(D_BULLET, RectF(x + pad, ty, pw1 - 2 * pad, bh1[i]), g_whats_new[i]);
        ty += bh1[i] + SF(8);
    }
    const float x2 = cols ? x + pw1 + gap : x, y2 = cols ? y : y + h1 + gap;
    deco(D_PANEL, RectF(x2, y2, pw2, h2), "");
    ty = y2 + pad;
    deco(D_H2, RectF(x2 + pad, ty, pw2 - 2 * pad, SF(22)), "YOUR PC"); ty += SF(30);
    deco(D_NOTE, RectF(x2 + pad, ty, pw2 - 2 * pad, hw_h + SF(2)), g_hw_desc); ty += hw_h + SF(6);
    deco(D_NOTE, RectF(x2 + pad, ty, pw2 - 2 * pad, rec_h + SF(2)), rec); ty += rec_h + SF(14);
    Widget& ad = add(W_BUTTON, RectF(x2 + pad, ty, std::min(SF(200), pw2 - 2 * pad), SF(36)), BT_RESET_GFX);
    ad.title = "Auto-detect";
    ad.help = "Sets every graphics option to the recommendation for this PC. Keys and mouse settings are not changed.";
    y = y2 + h2;
}

static void layout()
{
    lx_sync_root();                         // launcher_extra.inc: PS3_GAMEDATA_ROOT follows Save location
    { static bool once = false; if (!once) { once = true; lx_import_recover(); } }   // finish an RPCS3 import a crash cut short
    g_w.clear(); g_deco.clear();
    RECT cr; GetClientRect(g_hw, &cr);
    const float cw = (float)cr.right, ch = (float)cr.bottom;
    // sidebar: the items share the height between the title and the Play button
    const float nav0 = SF(126);
    const float step = std::max(SF(30), std::min(SF(46), (ch - SF(108) - nav0) / P_COUNT));
    float ny = nav0;
    for (int p : g_nav_order) {
        Widget& n = add(W_NAV, RectF(SF(14), ny, SF(SIDEBAR - 28), step - SF(4)), p, 0, false);
        n.title = g_page_name[p]; ny += step;
    }
    g_nav_end = ny;
    if (g_page != P_HOME) {                 // Home has its own big Play button
        Widget& play = add(W_PLAY, RectF(SF(20), ch - SF(96), SF(SIDEBAR - 40), SF(58)), 0, 0, false);
        play.title = "Play"; play.help = "Saves your settings and starts the game.";
    }

    g_view = RectF(SF(SIDEBAR), 0, cw - SF(SIDEBAR), ch - (g_page == P_HOME ? 0 : SF(FOOT)));
    const float x = SF(SIDEBAR + PAD), w = std::min(cw - SF(SIDEBAR + 2 * PAD) - SF(10), SF(720));
    float y = SF(34);
    if (g_page == P_HOME) {
        layout_home(cw, ch, y);
    } else if (g_page == P_DISPLAY || g_page == P_GRAPHICS || g_page == P_UPSCALE || g_page == P_PERF || g_page == P_AUDIO ||
        g_page == P_UI || g_page == P_ADVANCED) {
        deco(D_H1, RectF(x, y, w, SF(34)), g_page_title[g_page]); y += SF(36);
        deco(D_INTRO, RectF(x, y, w, SF(20)), g_page_intro[g_page]);
        y += SF(40);
        if (g_page == P_DISPLAY || g_page == P_GRAPHICS || g_page == P_UPSCALE) layout_recommend_panel(x, y, w);
        layout_cat_groups(x, y, w, g_page);
        if (g_page == P_PERF) {
            y += SF(10);
            Widget& rb = add(W_BUTTON, RectF(x, y, SF(250), SF(36)), BT_REBUILD_SHADERS);
            rb.title = "Rebuild shader cache";
            rb.help = "Deletes the compiled shaders so the next start builds them again. Try it if graphics look corrupted.";
            y += SF(36) + SF(8);
        }
    } else if (g_page == P_CONTROLS) {
        deco(D_H1, RectF(x, y, w, SF(34)), "Controls"); y += SF(36);
        deco(D_INTRO, RectF(x, y, w, SF(20)), "Click a key box, then press the key or mouse button you want. "
                                             "Right-click a box to clear it, or an empty row's box to restore it.");
        y += SF(40);
        const float kw = SF(150), gap = SF(10);
        const float kx0 = x + w - 2 * kw - gap;
        deco(D_KEYCOL, RectF(kx0, y, kw, SF(20)), "KEY");
        deco(D_KEYCOL, RectF(kx0 + kw + gap, y, kw, SF(20)), "ALTERNATE");
        const char* grp = "";
        for (int a = 0; a < NACT; a++) {
            if (g_acts[a].hidden) continue;
            if (strcmp(grp, g_acts[a].group)) {
                grp = g_acts[a].group;
                if (a) y += SF(16);
                deco(D_H2, RectF(x, y, w - 2 * kw - gap, SF(22)), grp);
                std::string up = grp; for (auto& c : up) c = (char)toupper((unsigned char)c);
                g_deco.back().s = up;
                y += SF(28);
            }
            Widget& row = add(W_ROW, RectF(x - SF(12), y, w + SF(24), SF(40)), -100 - a);
            row.title = g_acts[a].name; row.help = g_acts[a].help;
            deco(D_LABEL, RectF(x, y, w - 2 * kw - gap - SF(10), SF(40)), g_acts[a].name);
            for (int k = 0; k < NSHOW; k++) {
                Widget& kb = add(W_KEY, RectF(kx0 + k * (kw + gap), y + SF(5), kw, SF(30)), a, k);
                kb.title = g_acts[a].name; kb.help = g_acts[a].help;
            }
            y += SF(40);
        }
        // mouse
        y += SF(30);
        deco(D_H2, RectF(x, y, w, SF(22)), "MOUSE"); y += SF(28);
        {
            Widget& row = add(W_ROW, RectF(x - SF(12), y, w + SF(24), SF(ROWH)), -2);
            row.title = "Mouse sensitivity";
            row.help = "How fast the camera turns with the mouse. Works on top of the game's own Look Sensitivity.";
            deco(D_LABEL, RectF(x, y, w - SF(CTLW) - SF(16), SF(ROWH)), "Sensitivity");
            Widget& sl = add(W_SLIDER, RectF(x + w - SF(CTLW), y + SF(12), SF(CTLW), SF(ROWH - 24)), SL_SENS);
            sl.title = row.title; sl.help = row.help; y += SF(ROWH);
        }
        {
            Widget& row = add(W_ROW, RectF(x - SF(12), y, w + SF(24), SF(ROWH)), -12);
            row.title = "Aiming sensitivity";
            row.help = "Mouse speed while aiming down the sights or through a scope, relative to hip-fire "
                       "(0.05x\xE2\x80\x93" "3.0x, default 1.00x). Applied on top of Zoom slowdown.";
            deco(D_LABEL, RectF(x, y, w - SF(CTLW) - SF(16), SF(ROWH)), "Aiming sensitivity");
            Widget& sl = add(W_SLIDER, RectF(x + w - SF(CTLW), y + SF(12), SF(CTLW), SF(ROWH - 24)), SL_ADS_SENS);
            sl.title = row.title; sl.help = row.help; y += SF(ROWH);
        }
        {
            Widget& row = add(W_ROW, RectF(x - SF(12), y, w + SF(24), SF(ROWH)), -13);
            row.title = "Zoom slowdown";
            row.help = "How much aiming / scope zoom slows down mouse movement. "
                       "0 = same speed as hip-fire, 1 = scale by zoom (default), up to 2.";
            deco(D_LABEL, RectF(x, y, w - SF(CTLW) - SF(16), SF(ROWH)), "Zoom slowdown");
            Widget& sl = add(W_SLIDER, RectF(x + w - SF(CTLW), y + SF(12), SF(CTLW), SF(ROWH - 24)), SL_ZOOM_SENS);
            sl.title = row.title; sl.help = row.help; y += SF(ROWH);
        }
        {
            Widget& row = add(W_ROW, RectF(x - SF(12), y, w + SF(24), SF(ROWH)), -3);
            row.title = "Invert vertical look";
            row.help = "Moving the mouse forward looks down. Works on top of the game's own Invert option.";
            deco(D_LABEL, RectF(x, y, w - SF(CTLW) - SF(16), SF(ROWH)), "Invert vertical look");
            Widget& tg = add(W_TOGGLE, RectF(x + w - SF(48), y + SF(14), SF(48), SF(24)), TG_INVERT);
            tg.title = row.title; tg.help = row.help; y += SF(ROWH);
        }
        {
            Widget& row = add(W_ROW, RectF(x - SF(12), y, w + SF(24), SF(ROWH)), -4);
            row.title = "Mouse aiming";
            row.help = "Direct: 1:1 mouse aiming like a PC shooter. Classic: the mouse acts like the right stick.";
            deco(D_LABEL, RectF(x, y, w - SF(CTLW) - SF(16), SF(ROWH)), "Mouse aiming");
            Widget& d = add(W_DROP, RectF(x + w - SF(CTLW), y + SF(9), SF(CTLW), SF(ROWH - 18)), DD_MLOOK);
            d.title = row.title; d.help = row.help; y += SF(ROWH);
        }
        {
            Widget& row = add(W_ROW, RectF(x - SF(12), y, w + SF(24), SF(ROWH)), -5);
            row.title = "Free the mouse cursor";
            row.help = "Press in game to release the mouse cursor; press again to capture it.";
            deco(D_LABEL, RectF(x, y, w - SF(CTLW) - SF(16), SF(ROWH)), "Free the mouse cursor");
            Widget& kb = add(W_KEY, RectF(x + w - kw, y + SF(11), kw, SF(30)), -2, 0);
            kb.title = row.title; kb.help = row.help; y += SF(ROWH);
        }
        // controller
        y += SF(30);
        deco(D_H2, RectF(x, y, w, SF(22)), "CONTROLLER"); y += SF(28);
        deco(D_NOTE, RectF(x, y, w, SF(40)), "Controllers work automatically over USB or Bluetooth. Change their "
                                             "buttons in the game's Options \xE2\x80\xBA Controls.");
        y += SF(44);
        layout_cat_groups(x, y, w, P_CONTROLS, false);
        y += SF(26);
        Widget& b = add(W_BUTTON, RectF(x, y, SF(210), SF(38)), BT_RESET_CTL);
        b.title = "Restore default controls"; b.help = "Puts every key, mouse and controller option back to its default.";
        Widget& b2 = add(W_BUTTON, RectF(x + SF(222), y, SF(190), SF(38)), BT_CONTROLS_TXT);
        b2.title = "Edit controls.txt"; b2.help = "Opens the controls file in Notepad for advanced key setups.";
        y += SF(38);
    } else if (g_page == P_TROPHIES) {
        lt_layout(x, y, w);
    } else if (g_page == P_TOOLS) {
        extra_layout_tools(x, y, w);
    } else if (g_page == P_EXTRAS) {
        deco(D_H1, RectF(x, y, w, SF(34)), "Extras"); y += SF(44);
        deco(D_H2, RectF(x, y, w, SF(22)), "COMPENDIUM"); y += SF(30);
        deco(D_ABOUT_TEXT, RectF(x, y, w, SF(66)),
             "Weapons, enemies and the intel documents, with their pictures and stats. Setup reads them from your own copy of the game and makes a "
             "page on your PC; nothing is downloaded. It opens in your web browser and has a search box.");
        y += SF(76);
        Widget& bc = add(W_BUTTON, RectF(x, y, SF(210), SF(38)), BT_COMPENDIUM);
        bc.title = "Open the Compendium";
        bc.help = "Opens the Compendium in your web browser. If it is missing, run Setup again to make it.";
        y += SF(38);
        y += SF(30);
        deco(D_H2, RectF(x, y, w, SF(22)), "STEAM"); y += SF(30);
        deco(D_ABOUT_TEXT, RectF(x, y, w, SF(48)),
             "Adds the game to your Steam library as a non-Steam game, with the game's own artwork, so you can start it from Steam, "
             "Big Picture or a Steam Deck. Close Steam first.");
        y += SF(58);
        Widget& bs = add(W_BUTTON, RectF(x, y, SF(210), SF(38)), BT_ADD_STEAM);
        bs.title = "Add to Steam";
        bs.help = "Adds this launcher to Steam (all Steam users on this PC). Steam's list is backed up first (shortcuts.vdf.bak_port).";
        y += SF(38);
        y += SF(30);
        deco(D_H2, RectF(x, y, w, SF(22)), "SHARE YOUR SETTINGS"); y += SF(30);
        deco(D_ABOUT_TEXT, RectF(x, y, w, SF(48)),
             "Copies every option you changed as one line of text, to post for others or to use on another PC. "
             "Your monitor, language, save and game folders are not included.");
        y += SF(58);
        Widget& sc = add(W_BUTTON, RectF(x, y, SF(210), SF(38)), BT_SHARE_COPY);
        sc.title = "Copy settings code";
        sc.help = "Puts a settings code (it starts with R2-SET1:) on the clipboard.";
        Widget& sp = add(W_BUTTON, RectF(x + SF(222), y, SF(210), SF(38)), BT_SHARE_PASTE);
        sp.title = "Paste settings code";
        sp.help = "Uses the settings code on the clipboard. Only the options in the code change; settings.ini is backed up first.";
        y += SF(38);
    } else {
        deco(D_H1, RectF(x, y, w, SF(34)), "About"); y += SF(44);
        deco(D_ABOUT_TITLE, RectF(x, y, w, SF(24)), "Resistance 2 \xE2\x80\x94 native PC port"); y += SF(30);
        deco(D_ABOUT_TEXT, RectF(x, y, w, SF(48)),
             "A static recompilation of the PS3 game: its code was translated to run natively on Windows, with a "
             "Vulkan renderer (RPCS3's RSX core) and keyboard & mouse controls.");
        y += SF(58);
        deco(D_ABOUT_TEXT, RectF(x, y, w, SF(24)),
             "Version " + port_version() + ". This is a beta: please report any problem you find.");
        y += SF(30);
        deco(D_ABOUT_TEXT, RectF(x, y, w, SF(44)),
             "This port uses NVIDIA DLSS. NVIDIA, GeForce RTX and NVIDIA DLSS are trademarks of NVIDIA Corporation. "
             "Third-party licences: THIRD_PARTY_NOTICES.md.");
        y += SF(54);
        deco(D_H2, RectF(x, y, w, SF(22)), "IN-GAME KEYS"); y += SF(30);
        static const char* keys[][2] = {
            { "Alt + Enter", "Switch between windowed and fullscreen" },
            { "F8", "Free / capture the mouse cursor (changeable on the Controls page)" },
            { "F10", "Quit to desktop (asks first; waits for a save in progress)" },
            { "F3", "Show / hide the performance overlay" },
            { "View + Menu", "Hold 1.5 s on a controller: quit to desktop (asks first)" },
            { "F12 / PrtScn", "Screenshot (PNG in the screenshots folder)" },
            { "F9", "More PC options: effects, HDR and controller layout" },
            { "F7", "Photo mode: pause and hide the overlays for a clean F12 screenshot" },
            { "Hold Space / A", "Hold 1 s during a movie to skip it" },
        };
        for (auto& k : keys) {
            deco(D_LABEL, RectF(x, y, SF(130), SF(30)), k[0]);
            deco(D_LABEL_DIM, RectF(x + SF(140), y, w - SF(140), SF(30)), k[1]);
            y += SF(32);
        }
        y += SF(24);
        deco(D_H2, RectF(x, y, w, SF(22)), "FOLDERS"); y += SF(30);
        Widget& b1 = add(W_BUTTON, RectF(x, y, SF(170), SF(38)), BT_FOLDER);
        b1.title = "Open game folder"; b1.help = "Opens the folder the game is installed in.";
        Widget& b2 = add(W_BUTTON, RectF(x + SF(182), y, SF(150), SF(38)), BT_LOGS);
        b2.title = "Open logs"; b2.help = "Opens the log files from the last run.";
        y += SF(50);
        Widget& b3 = add(W_BUTTON, RectF(x, y, SF(170), SF(38)), BT_SAVES);
        b3.title = "Open save folder";
        b3.help = "Opens the folder with your saved games.";
        Widget& b4 = add(W_BUTTON, RectF(x + SF(182), y, SF(190), SF(38)), BT_SHOTS);
        b4.title = "Open screenshots"; b4.help = "Screenshots taken with F12 / PrtScn in game.";
        Widget& br = add(W_BUTTON, RectF(x + SF(384), y, SF(190), SF(38)), BT_REPORT);
        br.title = "Report a problem";
        br.help = "Creates a zip on your Desktop with the logs and PC info to attach to a bug report.";
        y += SF(38);
        y += SF(30);
        deco(D_H2, RectF(x, y, w, SF(22)), "RESET"); y += SF(30);
        Widget& b5 = add(W_BUTTON, RectF(x, y, SF(210), SF(38)), BT_RESET_ALL);
        b5.title = "Reset all to defaults";
        b5.help = "Puts every setting, key and mouse option back to its default. Saved games are not touched.";
        y += SF(38);
    }
    g_content_h = y + SF(40);
    const float maxs = std::max(0.0f, g_content_h - g_view.Height);
    g_scroll[g_page] = std::max(0.0f, std::min(g_scroll[g_page], maxs));
}

// widget rect in client coordinates
static RectF wr(const Widget& w)
{
    RectF r = w.r;
    if (w.scroll) r.Y -= g_scroll[g_page];
    return r;
}
static bool visible(const Widget& w)
{
    if (!w.scroll) return true;
    RectF r = wr(w);
    return r.Y + r.Height > g_view.Y && r.Y < g_view.Y + g_view.Height;
}
static int hit(float x, float y)
{
    for (int i = (int)g_w.size() - 1; i >= 0; i--) {
        const Widget& w = g_w[i];
        if (w.scroll && (y < g_view.Y || y >= g_view.Y + g_view.Height)) continue;
        RectF r = wr(w);
        if (x >= r.X && x < r.X + r.Width && y >= r.Y && y < r.Y + r.Height) return i;
    }
    return -1;
}

// ---- painting -------------------------------------------------------------
// The sidebar art: the game's own key art (PS3_GAME\PIC1.PNG, a 1920x1080 picture copied from the
// player's disc by Setup.bat; nothing from the game is shipped). Absent before Setup, then the plain
// sidebar is drawn. The scaled, faded picture is kept between paints and redone when the size changes.
static Bitmap* g_art;
static Bitmap* g_art_scaled;
// Home banner fallback when PIC1.PNG is not there yet: the port's own art (project\\launcher_side.png, made by
// tools\\art\\make_r2_art.py, also the installer's side picture), built in as resource 2 (launcher.rc)
static Bitmap* g_side_art;
static Bitmap* g_banner_scaled;
static bool g_no_key_art = false;        // test hook --sim-noart: draw the Home banner from the built-in art
static Bitmap* load_png_resource(int id)
{
    HRSRC rs = FindResourceA(NULL, MAKEINTRESOURCEA(id), (LPCSTR)RT_RCDATA);
    HGLOBAL hg = rs ? LoadResource(NULL, rs) : NULL;
    const void* data = hg ? LockResource(hg) : nullptr;
    const DWORD n = rs ? SizeofResource(NULL, rs) : 0;
    if (!data || !n) return nullptr;
    IStream* st = SHCreateMemStream((const BYTE*)data, n);
    if (!st) return nullptr;
    Bitmap* out = nullptr;
    if (Bitmap* b = Bitmap::FromStream(st)) {
        if (b->GetLastStatus() == Ok) {     // copied, so the stream can go
            out = new Bitmap(b->GetWidth(), b->GetHeight(), PixelFormat32bppPARGB);
            Graphics g(out); g.DrawImage(b, 0, 0, b->GetWidth(), b->GetHeight());
        }
        delete b;
    }
    st->Release();
    return out;
}
static void load_art()
{
    if (!g_side_art) g_side_art = load_png_resource(2);
    if (g_no_key_art) return;
    const std::string p = gf_path("PS3_GAME\\PIC1.PNG");
    Bitmap* b = Bitmap::FromFile(W(p).c_str());
    if (b && b->GetLastStatus() == Ok && b->GetWidth() >= 1280 && b->GetHeight() >= 720) g_art = b;
    else delete b;
}
static void reload_art()   // the Game files folder changed (launcher_extra.inc)
{
    delete g_art_scaled; g_art_scaled = nullptr;
    delete g_banner_scaled; g_banner_scaled = nullptr;
    delete g_art; g_art = nullptr;
    load_art();
}
static void draw_sidebar_art(Graphics& g, float sw, float ch)
{
    if (!g_art) return;
    const float top = std::max(SF(285), g_nav_end - SF(40));
    const int aw = (int)sw, ah = (int)(ch - top);
    if (aw < 16 || ah < 16) return;
    if (!g_art_scaled || (int)g_art_scaled->GetWidth() != aw || (int)g_art_scaled->GetHeight() != ah) {
        delete g_art_scaled;
        g_art_scaled = new Bitmap(aw, ah, PixelFormat32bppPARGB);
        Graphics cg(g_art_scaled);
        cg.SetInterpolationMode(InterpolationModeHighQualityBicubic);
        cg.SetPixelOffsetMode(PixelOffsetModeHalf);
        // the soldier's glowing eye and the side of his face (in 1920x1080 picture units), cropped to
        // fill the area; a taller window shows more of the picture below
        const float kx = g_art->GetWidth() / 1920.f, ky = g_art->GetHeight() / 1080.f;
        float cw = 460, chh = cw * ah / aw;
        if (chh > 950) { chh = 950; cw = chh * aw / ah; }
        const float cx = 1230 - cw / 2, cy = 60;
        ImageAttributes ia; ia.SetWrapMode(WrapModeTileFlipXY);   // no dark fringe at the edges
        cg.DrawImage(g_art, RectF(0, 0, (REAL)aw, (REAL)ah), cx * kx, cy * ky, cw * kx, chh * ky, UnitPixel, &ia);
        // darkened, and faded in from the sidebar's color under the menu
        const float fade = SF(140), dark = 0.25f;
        for (int y = 0; y < ah; y++) {
            float a = std::min(1.f, y / fade);
            a = a * a * (3 - 2 * a);
            SolidBrush b(Color((BYTE)(255 * (1 - a * (1 - dark))), C_SIDEBAR.GetR(), C_SIDEBAR.GetG(), C_SIDEBAR.GetB()));
            cg.FillRectangle(&b, 0, y, aw, 1);
        }
    }
    g.DrawImage(g_art_scaled, 0.f, top);
}

// The Home banner: the key art filling the area (the soldier's eye right of centre), or the built-in art on the
// right; darkened towards the left for the title and faded into the page at the bottom. Cached per size.
static void draw_banner(Graphics& g, RectF r)
{
    const int bw = (int)r.Width, bh = (int)r.Height;
    if (bw < 16 || bh < 16) return;
    if (!g_banner_scaled || (int)g_banner_scaled->GetWidth() != bw || (int)g_banner_scaled->GetHeight() != bh) {
        delete g_banner_scaled;
        g_banner_scaled = new Bitmap(bw, bh, PixelFormat32bppPARGB);
        Graphics cg(g_banner_scaled);
        cg.SetInterpolationMode(InterpolationModeHighQualityBicubic);
        cg.SetPixelOffsetMode(PixelOffsetModeHalf);
        { SolidBrush b(C_BG); cg.FillRectangle(&b, 0, 0, bw, bh); }
        ImageAttributes ia; ia.SetWrapMode(WrapModeTileFlipXY);
        if (g_art) {
            // PIC1 has a dark painted frame: use the inner 92 %
            const float fx = g_art->GetWidth() * 0.04f, fy = g_art->GetHeight() * 0.05f;
            const float iw = g_art->GetWidth() - 2 * fx, ih = g_art->GetHeight() - 2 * fy;
            const float s = std::max(bw / iw, bh / ih), vw = bw / s, vh = bh / s;
            const float sx = fx + std::max(0.f, std::min(iw - vw, iw * 0.64f - vw * 0.62f));
            const float sy = fy + std::max(0.f, std::min(ih - vh, ih * 0.02f));
            cg.DrawImage(g_art, RectF(0, 0, (REAL)bw, (REAL)bh), sx, sy, vw, vh, UnitPixel, &ia);
        } else if (g_side_art) {
            const float iw = (float)g_side_art->GetWidth(), ih = (float)g_side_art->GetHeight();
            const float dw = std::min((float)bw, std::max(bw * 0.58f, bh * iw / ih)), s = dw / iw, vh = std::min(ih, bh / s);
            const float sy = std::max(0.f, std::min(ih - vh, ih * 0.36f - vh / 2));
            cg.DrawImage(g_side_art, RectF(bw - dw, 0, dw, std::min((float)bh, ih * s)), 0, sy, iw, vh, UnitPixel, &ia);
        }
        {   // left: dark for the title
            LinearGradientBrush lb(PointF(-1, 0), PointF(bw * 0.62f, 0), Color(235, C_BG.GetR(), C_BG.GetG(), C_BG.GetB()),
                                   Color(0, C_BG.GetR(), C_BG.GetG(), C_BG.GetB()));
            cg.FillRectangle(&lb, 0, 0, (int)(bw * 0.62f), bh);
        }
        {   // bottom: into the page
            const float y0 = bh * 0.45f;
            LinearGradientBrush bb(PointF(0, y0 - 1), PointF(0, (REAL)bh), Color(0, C_BG.GetR(), C_BG.GetG(), C_BG.GetB()), C_BG);
            cg.FillRectangle(&bb, 0.f, y0, (REAL)bw, bh - y0);
        }
    }
    g.DrawImage(g_banner_scaled, r.X, r.Y);
}

static void draw_chevron(Graphics& g, float cx, float cy, float sz, const Color& c, bool up = false)
{
    Pen p(c, SF(1.8)); p.SetLineJoin(LineJoinRound); p.SetStartCap(LineCapRound); p.SetEndCap(LineCapRound);
    PointF pts[3] = { PointF(cx - sz, cy + (up ? sz / 2 : -sz / 2)), PointF(cx, cy + (up ? -sz / 2 : sz / 2)),
                      PointF(cx + sz, cy + (up ? sz / 2 : -sz / 2)) };
    g.DrawLines(&p, pts, 3);
}
struct SliderSpec { double* val; double lo, hi; const wchar_t* fmt; };
static SliderSpec slider_spec(int id)
{
    if (id == SL_ADS_SENS) return { &g_mads, 0.05, 3.0, L"%.2fx" };
    if (id == SL_ZOOM_SENS) return { &g_mzoom, 0.0, 2.0, L"%.2f" };
    return { &g_msens, 0.1, 4.0, L"%.2fx" };
}
static float slider_frac(int id)
{
    const SliderSpec s = slider_spec(id);
    return (float)((*s.val - s.lo) / (s.hi - s.lo));
}
static std::wstring slider_text(int id)
{
    const SliderSpec s = slider_spec(id);
    wchar_t b[64];
    swprintf(b, 64, s.fmt, *s.val);
    return b;
}
static std::string key_text(int a, int k)
{
    if (a == -2) return g_mrelease.empty() ? "" : pretty(g_mrelease);
    return g_bind[a][k].empty() ? "" : pretty(g_bind[a][k]);
}

// The frame is drawn into a cached 32-bit DIB section and copied to the window with BitBlt. Graphics::DrawImage of a
// GDI+ bitmap onto the window DC took 10-15 ms per repaint (most of the paint time: hovering and scrolling felt
// sluggish). Every pixel is opaque (paint fills the background first), so BitBlt gives the same picture.
// LAUNCHER_FAST_PAINT=0: the old GDI+ copy.
static bool g_fast_paint = !getenv("LAUNCHER_FAST_PAINT") || strcmp(getenv("LAUNCHER_FAST_PAINT"), "0") != 0;
static HDC g_bb_dc = NULL; static HBITMAP g_bb_dib = NULL, g_bb_old = NULL; static Bitmap* g_bb = nullptr; static int g_bb_w = 0, g_bb_h = 0;
static Bitmap& backbuf(int w, int h)
{
    w = std::max(w, 1); h = std::max(h, 1);
    if (g_bb && g_bb_w == w && g_bb_h == h) return *g_bb;
    delete g_bb; g_bb = nullptr;
    if (g_bb_dc) { SelectObject(g_bb_dc, g_bb_old); DeleteObject(g_bb_dib); DeleteDC(g_bb_dc); g_bb_dc = NULL; g_bb_dib = NULL; }
    g_bb_w = w; g_bb_h = h;
    if (g_fast_paint) {
        BITMAPINFO bi = {}; bi.bmiHeader.biSize = sizeof bi.bmiHeader; bi.bmiHeader.biWidth = w; bi.bmiHeader.biHeight = -h;
        bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr;
        g_bb_dib = CreateDIBSection(NULL, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
        if (g_bb_dib && bits && (g_bb_dc = CreateCompatibleDC(NULL)) != NULL) {
            g_bb_old = (HBITMAP)SelectObject(g_bb_dc, g_bb_dib);
            g_bb = new Bitmap(w, h, w * 4, PixelFormat32bppPARGB, (BYTE*)bits);
            return *g_bb;
        }
        if (g_bb_dib) DeleteObject(g_bb_dib);
        g_bb_dib = NULL;
    }
    g_bb = new Bitmap(w, h, PixelFormat32bppPARGB);
    return *g_bb;
}
static void present_backbuf(HDC hdc, Graphics& g, Bitmap& bmp)
{
    if (g_bb_dc) { g.Flush(FlushIntentionSync); BitBlt(hdc, 0, 0, g_bb_w, g_bb_h, g_bb_dc, 0, 0, SRCCOPY); return; }
    Graphics screen(hdc);
    screen.DrawImage(&bmp, 0, 0);
}

static void paint(HDC hdc)
{
    RECT cr; GetClientRect(g_hw, &cr);
    Bitmap& bmp = backbuf(cr.right, cr.bottom);
    Graphics g(&bmp);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    layout();
    const float cw = (float)cr.right, ch = (float)cr.bottom;
    { SolidBrush b(C_BG); g.FillRectangle(&b, 0.f, 0.f, cw, ch); }

    // ---- content (clipped to the viewport) ----
    g.SetClip(g_view);
    const float sc = g_scroll[g_page];
    for (int i = 0; i < (int)g_w.size(); i++) {      // row highlights under the labels
        const Widget& w = g_w[i];
        if (w.t != W_ROW || !visible(w)) continue;
        RectF r = wr(w);
        bool lit = i == g_hot && !w.disabled;
        if (!lit && g_hot >= 0 && g_w[g_hot].scroll && g_w[g_hot].t != W_ROW && !g_w[g_hot].disabled) {
            RectF h = wr(g_w[g_hot]);
            lit = h.Y >= r.Y && h.Y + h.Height <= r.Y + r.Height + 0.5f && h.X >= r.X;
        }
        if (lit) fill_rr(g, r, SF(8), Color(255, 31, 33, 37));
    }
    for (const Deco& d : g_deco) {
        RectF r = d.r; r.Y -= sc;
        if (r.Y + r.Height < g_view.Y || r.Y > g_view.Y + g_view.Height) continue;
        switch (d.kind) {
        case D_H1: text(g, W(d.s), f_h1, C_TEXT, r); break;
        case D_INTRO: text(g, W(d.s), f_small, C_DIM, r); break;
        case D_H2: {
            text(g, W(d.s), f_h2, C_ACCENT, r);
            break; }
        case D_KEYCOL: text(g, W(d.s), f_tiny, C_FAINT, r, AL_C); break;
        case D_LABEL: text(g, W(d.s), f_body, C_TEXT, r); break;
        case D_LABEL_DIM: text(g, W(d.s), f_body, C_FAINT, r); break;
        case D_NOTE: text(g, W(d.s), f_small, C_DIM, r, AL_L, false, true); break;
        case D_ABOUT_TITLE: text(g, W(d.s), f_btn, C_TEXT, r); break;
        case D_ABOUT_TEXT: text(g, W(d.s), f_body, C_DIM, r, AL_L, false, true); break;
        case D_PANEL: fill_rr(g, r, SF(8), C_PANEL); break;
        case D_REC: text(g, W(d.s), f_body, C_TEXT, r, AL_L, true, false); break;
        case D_TROPHY: lt_paint(g, d.s, r); break;
        case D_BANNER: draw_banner(g, r); break;
        case D_HERO: {
            RectF sh = r; sh.X += SF(2); sh.Y += SF(3);
            text(g, W(d.s), f_hero, Color(150, 0, 0, 0), sh, AL_L, false);
            text(g, W(d.s), f_hero, C_TEXT, r, AL_L, false);
            break; }
        case D_HERO_SUB: {   // "PC PORT · VERSION<tab>update state"
            const size_t tab = d.s.find('\t');
            const std::wstring a = W(d.s.substr(0, tab)), b = tab == std::string::npos ? L"" : W(d.s.substr(tab + 1));
            text(g, a, f_hero_sub, C_ACCENT, r);
            if (!b.empty()) {
                RectF m; g.MeasureString(a.c_str(), -1, f_hero_sub, PointF(0, 0), &m);
                const bool avail = d.s.find("available") != std::string::npos;
                RectF tm; g.MeasureString(b.c_str(), -1, f_small, PointF(0, 0), &tm);
                RectF chip(r.X + m.Width + SF(14), r.Y + (r.Height - SF(22)) / 2, tm.Width + SF(18), SF(22));
                fill_rr(g, chip, SF(11), avail ? C_ACCENT_DIM : Color(200, 40, 43, 48));
                text(g, b, f_small, avail ? C_ACCENT_HOT : C_DIM, chip, AL_C);
            }
            break; }
        case D_STATUS: text(g, W(d.s), f_status, C_TEXT, r); break;
        case D_STATUS_WARN: text(g, W(d.s), f_status, C_WARN, r); break;
        case D_BULLET: {
            SolidBrush dot(C_ACCENT);
            g.FillEllipse(&dot, r.X + SF(1), r.Y + SF(8), SF(6), SF(6));
            text(g, W(d.s), f_body, Color(255, 206, 209, 214), RectF(r.X + SF(18), r.Y, r.Width - SF(18), r.Height + SF(4)),
                 AL_L, false, true);
            break; }
        }
    }
    for (int i = 0; i < (int)g_w.size(); i++) {
        const Widget& w = g_w[i];
        if (!w.scroll || !visible(w)) continue;
        RectF r = wr(w);
        const bool hot = i == g_hot && !w.disabled;
        switch (w.t) {
        case W_ROW: break;
        case W_DROP: {
            const bool open = g_dd.open && g_dd.kind == w.id && (w.id != DD_SETTING || g_dd.idx == w.sub);
            fill_rr(g, r, SF(6), w.disabled ? C_PANEL : (hot || open) ? C_CTL_HOT : C_CTL);
            if (open) stroke_rr(g, r, SF(6), C_ACCENT, SF(1.2));
            const int cur = dd_sel(w.id, w.sub);
            const std::string lab = dd_label(w.id, w.sub, cur);
            const bool rec = dd_recommended(w.id, w.sub, cur);
            const float tagw = rec ? SF(96) : 0;
            text(g, W(lab), f_body, w.disabled ? C_FAINT : C_TEXT, RectF(r.X + SF(14), r.Y, r.Width - SF(44) - tagw, r.Height));
            if (rec) text(g, L"recommended", f_tiny, w.disabled ? C_FAINT : C_ACCENT, RectF(r.X + r.Width - SF(36) - tagw, r.Y, tagw, r.Height), AL_R);
            draw_chevron(g, r.X + r.Width - SF(20), r.Y + r.Height / 2, SF(5), w.disabled ? C_FAINT : C_DIM, open);
            break; }
        case W_SLIDER: {
            const float f = slider_frac(w.id);
            const float tx = r.X + SF(8), tw = r.Width - SF(100), ty = r.Y + r.Height / 2;
            fill_rr(g, RectF(tx, ty - SF(2), tw, SF(4)), SF(2), C_CTL_HOT);
            fill_rr(g, RectF(tx, ty - SF(2), tw * f, SF(4)), SF(2), C_ACCENT);
            const float kr = (hot || g_drag == w.id) ? SF(9) : SF(8);
            SolidBrush kb(g_drag == w.id ? C_ACCENT_HOT : C_TEXT);
            g.FillEllipse(&kb, tx + tw * f - kr, ty - kr, 2 * kr, 2 * kr);
            text(g, slider_text(w.id), f_body, C_TEXT, RectF(r.X + r.Width - SF(84), r.Y, SF(84), r.Height), AL_R);
            break; }
        case W_TOGGLE: {
            const bool on = w.id == TG_INVERT ? g_minv != 0 : false;
            fill_rr(g, r, r.Height / 2, on ? C_ACCENT : (hot ? C_CTL_HOT : C_CTL));
            if (!on) stroke_rr(g, r, r.Height / 2, C_BORDER, SF(1));
            const float d = r.Height - SF(8);
            SolidBrush kb(on ? C_ON_ACCENT : C_DIM);
            g.FillEllipse(&kb, on ? r.X + r.Width - d - SF(4) : r.X + SF(4), r.Y + SF(4), d, d);
            break; }
        case W_KEY: {
            const bool cap = (w.id == g_cap_a && w.sub == g_cap_k);
            const std::string t = key_text(w.id, w.sub);
            if (cap) fill_rr(g, r, SF(6), C_ACCENT_DIM);
            else if (t.empty()) { if (hot) fill_rr(g, r, SF(6), C_CTL); stroke_rr(g, r, SF(6), hot ? C_BORDER : Color(255, 44, 47, 52), SF(1)); }
            else fill_rr(g, r, SF(6), hot ? C_CTL_HOT : C_CTL);
            if (cap) stroke_rr(g, r, SF(6), C_ACCENT, SF(1.4));
            if (cap) text(g, L"Press a key\x2026", f_small, C_ACCENT_HOT, r, AL_C);
            else if (t.empty()) text(g, L"\x2014", f_body, C_FAINT, r, AL_C);
            else text(g, W(t), f_body, C_TEXT, r, AL_C);
            break; }
        case W_BUTTON: {
            if (w.id == BT_HOME_PLAY) {
                const bool down = i == g_press;
                fill_rr(g, r, SF(8), down ? C_ACCENT : hot ? C_ACCENT_HOT : C_ACCENT);
                text(g, L"PLAY", f_hero_play, C_ON_ACCENT, r, AL_C);
                break;
            }
            if (w.id == BT_HOME_UPDATE) {
                fill_rr(g, r, SF(6), hot ? C_ACCENT_HOT : C_ACCENT_DIM);
                text(g, W(w.title), f_btn, hot ? C_ON_ACCENT : C_TEXT, r, AL_C);
                break;
            }
            fill_rr(g, r, SF(6), hot ? C_CTL_HOT : C_CTL);
            stroke_rr(g, r, SF(6), C_BORDER, SF(1));
            text(g, W(w.title), f_btn, C_TEXT, r, AL_C);
            break; }
        default: break;
        }
    }
    g.ResetClip();

    // scrollbar
    if (g_content_h > g_view.Height + 1) {
        const float trackH = g_view.Height - SF(16);
        const float th = std::max(SF(40), trackH * g_view.Height / g_content_h);
        const float ty = g_view.Y + SF(8) + (trackH - th) * (g_scroll[g_page] / (g_content_h - g_view.Height));
        fill_rr(g, RectF(cw - SF(10), ty, SF(5), th), SF(2.5), Color(140, 120, 126, 134));
    }

    // ---- help strip (not on Home) ----
    if (g_page != P_HOME) {
        RectF fr(SF(SIDEBAR), ch - SF(FOOT), cw - SF(SIDEBAR), SF(FOOT));
        SolidBrush b(C_PANEL); g.FillRectangle(&b, fr);
        Pen ln(Color(255, 44, 47, 52), SF(1)); g.DrawLine(&ln, fr.X, fr.Y, fr.X + fr.Width, fr.Y);
        const float x = SF(SIDEBAR + PAD), w = fr.Width - SF(2 * PAD);
        std::wstring t1, t2;
        Color c1 = C_TEXT;
        if (g_cap_a != -1) {
            t1 = L"Press the key or mouse button to use";
            t2 = L"Any key works, including Esc. Click anywhere else to cancel.";
            c1 = C_ACCENT_HOT;
        } else if (!g_toast.empty() && GetTickCount() < g_toast_until) {
            t1 = g_toast; t2 = g_toast_sub; c1 = C_WARN;
        } else if (g_hot >= 0 && !g_w[g_hot].help.empty() && g_w[g_hot].t != W_NAV) {
            t1 = W(g_w[g_hot].title); t2 = W(g_w[g_hot].help);
        } else if (g_hot >= 0 && g_w[g_hot].t == W_KEY) {
            t1 = W(g_w[g_hot].title); t2 = L"Click to change. Right-click to clear (an empty row: to restore it).";
        } else {
            t2 = g_page == P_CONTROLS ? L"Hover over anything to see what it does. Changes are saved automatically."
               : L"Hover over a setting to see what it does. Changes are saved automatically and apply the next "
                 L"time the game starts.";
        }
        if (!t1.empty()) text(g, t1, f_btn, c1, RectF(x, fr.Y + SF(12), w, SF(22)));
        if (!t2.empty()) text(g, t2, f_small, C_DIM, RectF(x, fr.Y + (t1.empty() ? SF(14) : SF(36)), w, SF(36)),
                              AL_L, false, true);
    }

    // ---- sidebar ----
    {
        SolidBrush b(C_SIDEBAR); g.FillRectangle(&b, 0.f, 0.f, SF(SIDEBAR), ch);
        if (g_page != P_HOME) draw_sidebar_art(g, SF(SIDEBAR), ch);
        {   // the title, shrunk if the font is wider than the sidebar
            const float avail = SF(SIDEBAR - 46);
            RectF m; g.MeasureString(L"RESISTANCE", -1, f_title, PointF(0, 0), &m);
            if (m.Width > avail) {
                FontFamily ff; f_title->GetFamily(&ff);
                Font fsmall(&ff, f_title->GetSize() * avail / m.Width, f_title->GetStyle(), UnitPixel);
                text(g, L"RESISTANCE", &fsmall, C_TEXT, RectF(SF(24), SF(34), SF(SIDEBAR - 30), SF(44)));
            } else text(g, L"RESISTANCE", f_title, C_TEXT, RectF(SF(24), SF(34), SF(SIDEBAR - 30), SF(44)));
        }
        text(g, L"2", f_sub, C_ACCENT, RectF(SF(26), SF(76), SF(SIDEBAR - 30), SF(20)), AL_L, true);
        text(g, L"PC Port \x00B7 " + W(port_version()), f_tiny, C_FAINT, RectF(SF(26), SF(98), SF(SIDEBAR - 30), SF(18)));
        for (int i = 0; i < (int)g_w.size(); i++) {
            const Widget& w = g_w[i];
            if (w.t == W_NAV) {
                const bool sel = w.id == g_page, hot = i == g_hot;
                if (sel) fill_rr(g, w.r, SF(8), Color(255, 34, 36, 40));
                else if (hot) fill_rr(g, w.r, SF(8), Color(255, 26, 28, 31));
                if (sel) fill_rr(g, RectF(w.r.X, w.r.Y + SF(10), SF(3), w.r.Height - SF(20)), SF(1.5), C_ACCENT);
                text(g, W(w.title), f_nav, sel ? C_TEXT : hot ? Color(255, 205, 208, 212) : C_DIM,
                     RectF(w.r.X + SF(18), w.r.Y, w.r.Width - SF(18), w.r.Height));
            } else if (w.t == W_PLAY) {
                const bool hot = i == g_hot, down = i == g_press;
                fill_rr(g, w.r, SF(8), down ? C_ACCENT : hot ? C_ACCENT_HOT : C_ACCENT);
                text(g, L"PLAY", f_play, C_ON_ACCENT, w.r, AL_C);
            }
        }
    }

    // ---- dropdown list (on top of everything) ----
    if (g_dd.open) {
        RectF lr = g_dd.list;
        { GraphicsPath p; round_rect(p, RectF(lr.X + SF(2), lr.Y + SF(4), lr.Width, lr.Height), SF(8));
          SolidBrush sh(Color(110, 0, 0, 0)); g.FillPath(&sh, &p); }
        fill_rr(g, lr, SF(8), Color(255, 44, 47, 53));
        stroke_rr(g, lr, SF(8), C_BORDER, SF(1));
        const int n = dd_count(g_dd.kind, g_dd.idx), cur = dd_sel(g_dd.kind, g_dd.idx);
        for (int i = 0; i < n; i++) {
            RectF ir(lr.X + SF(4), lr.Y + SF(4) + i * g_dd.item_h, lr.Width - SF(8), g_dd.item_h);
            if (i == g_dd.hot) fill_rr(g, ir, SF(5), C_CTL_HOT);
            if (i == cur) fill_rr(g, RectF(ir.X + SF(4), ir.Y + ir.Height / 2 - SF(7), SF(3), SF(14)), SF(1.5), C_ACCENT);
            const bool rec = dd_recommended(g_dd.kind, g_dd.idx, i);
            const float tagw = rec ? SF(96) : 0;
            text(g, W(dd_label(g_dd.kind, g_dd.idx, i)), f_body, i == cur ? C_TEXT : Color(255, 214, 216, 220),
                 RectF(ir.X + SF(16), ir.Y, ir.Width - SF(20) - tagw, ir.Height));
            if (rec) text(g, L"recommended", f_tiny, C_ACCENT, RectF(ir.X + ir.Width - SF(8) - tagw, ir.Y, tagw, ir.Height), AL_R);
        }
    }

    // ---- offline shader scan progress (on top of everything) ----
    if (g_scan.active) {
        std::string phase; unsigned d, t; bool ran;
        AcquireSRWLockShared(&g_scan_lock);
        phase = g_scan.phase; d = g_scan.done; t = g_scan.total; ran = g_scan.ran;
        ReleaseSRWLockShared(&g_scan_lock);
        if (ran || GetTickCount() - g_scan.t0 >= 400) {   // a quick "already done" check never flashes the panel
            SolidBrush dim(Color(175, 6, 8, 10)); g.FillRectangle(&dim, 0.f, 0.f, cw, ch);
            const float pw = std::min(cw - SF(80), SF(580)), ph = SF(196);
            RectF pr((cw - pw) / 2, (ch - ph) / 2, pw, ph);
            fill_rr(g, pr, SF(10), C_PANEL); stroke_rr(g, pr, SF(10), C_BORDER, SF(1));
            const float ix = pr.X + SF(24), iw = pr.Width - SF(48);
            const bool hd = g_scan.kind == SCAN_HDUI, rm = g_scan.kind == SCAN_HDUI_REMOVE;
            text(g, rm ? L"Removing the HD UI pack" : hd ? L"Creating the HD UI pack" : L"Preparing shaders from your game files",
                 f_h2, C_TEXT, RectF(ix, pr.Y + SF(18), iw, SF(28)));
            std::string sub = !ran ? std::string("Checking the shader cache...")
                            : t ? phase + "  " + std::to_string(std::min(d, t)) + " / " + std::to_string(t)
                                : (phase.empty() ? std::string("scan") : phase) + "...";
            if (hd) {
                unsigned eta;
                AcquireSRWLockShared(&g_scan_lock); eta = g_scan.eta; ReleaseSRWLockShared(&g_scan_lock);
                sub = phase == "upscale" && t ? "Upscaling  " + std::to_string(std::min(d, t)) + " / " + std::to_string(t)
                    : phase == "download" ? std::string("Downloading the AI model (first time only)...")
                    : phase == "gpu" ? std::string("Checking the graphics card...")
                    : phase == "check" ? std::string("Testing the AI upscaler...")
                    : std::string("Reading the menu / HUD textures from your game files...");
                if (phase == "upscale" && eta && d < t) {
                    char b[64];
                    if (eta >= 3600) snprintf(b, sizeof b, "   about %u h %02u min left", eta / 3600, eta / 60 % 60);
                    else snprintf(b, sizeof b, "   about %u min left", std::max(1u, (eta + 59) / 60));
                    sub += b;
                }
            }
            if (rm) sub = "Removing...";
            text(g, W(sub), f_body, C_DIM, RectF(ix, pr.Y + SF(52), iw, SF(22)));
            RectF br(ix, pr.Y + SF(84), iw, SF(8));
            fill_rr(g, br, SF(4), C_CTL);
            if (t) fill_rr(g, RectF(br.X, br.Y, std::max(SF(8), br.Width * std::min(d, t) / t), br.Height), SF(4), C_ACCENT);
            else {   // total not known yet: a moving segment
                const float seg = br.Width / 4, pos = (float)((GetTickCount() / 8) % 1000) / 1000.f * (br.Width + seg) - seg;
                const float l = std::max(br.X, br.X + pos), r = std::min(br.X + br.Width, br.X + pos + seg);
                if (r > l) fill_rr(g, RectF(l, br.Y, r - l, br.Height), SF(4), C_ACCENT);
            }
            text(g, rm ? L"mods\\hd_ui is deleted; the game goes back to its own menu / HUD textures. "
                         L"This cannot be cancelled and takes a moment with a large pack."
                  : hd ? L"The menu and HUD textures are upscaled 2-4x by an AI model on the graphics card (the CPU if that fails) into mods\\hd_ui. "
                         L"Cancel keeps what is done; Create HD UI pack again continues from there."
                       : L"Once per install and after Rebuild shader cache: the shaders in your game files are added to the "
                         L"shader cache, so Compile shaders before playing covers the whole game. The game starts when done.",
                 f_small, C_FAINT, RectF(ix, pr.Y + SF(102), iw, SF(40)), AL_L, false, true);
            if (rm) g_scan.skip_btn = RectF();
            else {
                g_scan.skip_btn = RectF(pr.X + pr.Width - SF(24) - SF(150), pr.Y + ph - SF(50), SF(150), SF(34));
                fill_rr(g, g_scan.skip_btn, SF(7), C_CTL); stroke_rr(g, g_scan.skip_btn, SF(7), C_BORDER, SF(1));
                text(g, hd ? L"Cancel" : L"Skip for now", f_btn, C_TEXT, g_scan.skip_btn, AL_C);
            }
        } else g_scan.skip_btn = RectF();
    }

    present_backbuf(hdc, g, bmp);
}

// ---- interaction ----------------------------------------------------------
static void invalidate() { InvalidateRect(g_hw, NULL, FALSE); }

static void open_dropdown(const Widget& w)
{
    RECT cr; GetClientRect(g_hw, &cr);
    RectF a = wr(w);
    g_dd.open = true; g_dd.kind = w.id; g_dd.idx = w.sub; g_dd.anchor = a;
    g_dd.item_h = SF(32);
    const int n = dd_count(w.id, w.sub);
    const float h = n * g_dd.item_h + SF(8);
    // over the box, with the current choice where the box is (like a Windows menu)
    const int cur = dd_sel(w.id, w.sub);
    float y = a.Y + (a.Height - g_dd.item_h) / 2 - SF(4) - cur * g_dd.item_h;
    y = std::max(SF(8), std::min(y, (float)cr.bottom - SF(8) - h));
    g_dd.list = RectF(a.X, y, a.Width, h);
    g_dd.hot = dd_sel(w.id, w.sub);
}
static void close_dropdown() { g_dd.open = false; g_dd.hot = -1; }
static int dd_hit(float x, float y)
{
    const RectF& lr = g_dd.list;
    if (x < lr.X || x >= lr.X + lr.Width || y < lr.Y + SF(4) || y >= lr.Y + lr.Height - SF(4)) return -1;
    const int i = (int)((y - lr.Y - SF(4)) / g_dd.item_h);
    return i < dd_count(g_dd.kind, g_dd.idx) ? i : -1;
}

static void slider_set(int id, float x)
{
    const SliderSpec s = slider_spec(id);
    for (const Widget& w : g_w) if (w.t == W_SLIDER && w.id == id) {
        RectF r = wr(w);
        const float tx = r.X + SF(8), tw = r.Width - SF(100);
        float f = (x - tx) / tw; f = std::max(0.0f, std::min(1.0f, f));
        int st = (int)lround((s.lo + f * (s.hi - s.lo)) * 20);
        const int lo_st = (int)lround(s.lo * 20), hi_st = (int)lround(s.hi * 20);
        *s.val = std::max(lo_st, std::min(hi_st, st)) / 20.0;
    }
}
static void slider_commit(int) { ctl_save(); }

static void capture_done(const char* key)
{
    if (g_cap_a == -1) return;
    if (key) {
        if (g_cap_a == -2) { g_mrelease = key; }
        else {
            // one key, one action: a key taken from another action moves here
            std::string from; int from_a = -1;
            for (int a = 0; a < NACT; a++) for (int k = 0; k < NSLOT; k++)
                if (!_stricmp(g_bind[a][k].c_str(), key) && !(a == g_cap_a && k == g_cap_k)) {
                    g_bind[a][k].clear(); if (!g_acts[a].hidden) { from = g_acts[a].name; from_a = a; } }
            g_bind[g_cap_a][g_cap_k] = key;
            if (!from.empty()) toast(pretty(key) + " was removed from \"" + from + "\" and now does \"" + g_acts[g_cap_a].name + "\"."
                                     + (from_a >= 0 && act_required(from_a) && !act_keys(from_a)
                                        ? " \"" + from + "\" has no key now: right-click its box to restore it." : std::string()));
            else if (!_stricmp(key, g_mrelease.c_str()))
                toast("Note: " + pretty(key) + " also frees the mouse cursor in game.");
        }
        ctl_save();
    }
    g_cap_a = g_cap_k = -1;
    invalidate();
}

static const char* g_cmd = nullptr;     // command line (the --sim-* test hooks apply to re-detection too)

// Steam Deck (r2ac::detect_platform: SteamDeck=1, the APU name or the Jupiter / Galileo board): the 40 fps and 1280 x 800
// choices, larger PC menus / overlay for the 7-inch screen and Xbox button prompts (Steam Input's controller).
// The preset also picks 40 fps (the Deck's 40 Hz mode) and 30 fps menus to save battery.
static void deck_defaults(bool preset)
{
    if (!g_hwi.deck) return;
    dist_add_choice("fps", "30", "40  (Steam Deck at 40 Hz)", "40");
    dist_add_choice("window", "1280x720", "1280 x 800  (Steam Deck)", "1280x800");
    pick(S_WINDOW, "1280x800");
    auto pick_key = [](const char* key, const char* v) { if (Setting* s = dist_setting(key)) pick((int)(s - g_set.data()), v); };
    pick_key("uiscale", "150");
    pick_key("padglyphs", "xbox");
    if (preset) { pick(S_FPS, "40"); pick_key("menufps", "30"); }
}
static void deck_preset()
{
    g_force_deck = true;
    detect_hardware(g_cmd);
    g_force_deck = false;
    deck_defaults(true);
    for (auto& s : g_set) s.sel = s.def;
    save_settings();
    toast("Steam Deck preset: " + g_rec_desc + ", 40 fps, 1280 x 800, UI 150%");
}
// Remaster: handheld preset (any handheld PC): the Deck preset's choices, then FSR 3.1 Quality at the 720p render
// resolution and 60 or 40 fps. Uses existing settings only.
static void handheld_preset()
{
    const int r = MessageBoxA(g_hw, "Handheld preset (1280 x 800, FSR 3.1 Quality).\n\nYes = 60 fps (60 Hz screen).\n"
                              "No = 40 fps (40 Hz mode, longer battery life).", "Preset: Handheld 800p",
                              MB_YESNOCANCEL | MB_ICONQUESTION);
    if (r == IDCANCEL) return;
    g_force_deck = true;
    detect_hardware(g_cmd);
    g_force_deck = false;
    deck_defaults(true);
    pick(S_RES, "1"); pick(S_FSR, "1"); pick(S_UPSCALE, "0.667"); pick(S_FPS, r == IDYES ? "60" : "40");
    for (auto& s : g_set) s.sel = s.def;
    save_settings();
    toast("Handheld preset: " + g_rec_desc + ", FSR 3.1 Quality, " + (r == IDYES ? "60" : "40") +
          " fps, 1280 x 800, UI 150%");
}
static void restore_graphics()
{
    detect_hardware(g_cmd);
    deck_defaults(false);
    for (auto& s : g_set) s.sel = s.def;
    save_settings();
    toast("Recommended for your PC: " + g_rec_desc);
}

// CPU pass: x86-64-v3 (AVX2/FMA/BMI2/MOVBE/LZCNT/F16C) with OS AVX state
// support -- what the shipped build needs. Without it run.bat starts
// build_baseline\Resistance2.exe when that build exists (build_cpu.bat baseline).
static bool cpu_is_x86_64_v3()
{
    int r[4];
    __cpuid(r, 0); if (r[0] < 7) return false;
    __cpuid(r, 1);
    const unsigned c1 = (unsigned)r[2];
    if (!(c1 >> 27 & 1) || !(c1 >> 28 & 1) || !(c1 >> 12 & 1) || !(c1 >> 22 & 1) || !(c1 >> 29 & 1)) return false;
    if ((_xgetbv(0) & 6) != 6) return false;
    __cpuidex(r, 7, 0);
    if (!((unsigned)r[1] >> 5 & 1) || !((unsigned)r[1] >> 8 & 1) || !((unsigned)r[1] >> 3 & 1)) return false;
    __cpuid(r, 0x80000001);
    return ((unsigned)r[2] >> 5 & 1) != 0;
}

// The checks run.bat makes before it starts the game: "" when it can start, else what is missing. run.bat always
// needs build\Resistance2.exe, then runs PORT_GAME_EXE (environment; relative to the port folder) or, on a CPU
// without AVX2, build_baseline\Resistance2.exe when that exists.
static std::string game_files_missing()
{
    auto exists = [](const std::string& p) { return GetFileAttributesA(p.c_str()) != INVALID_FILE_ATTRIBUTES; };
    if (!exists(path_of("build\\Resistance2.exe")))
        return "The game is not built yet (build\\Resistance2.exe is missing). Run Setup.bat first.";
    char exe[MAX_PATH] = "";
    const DWORD n = GetEnvironmentVariableA("PORT_GAME_EXE", exe, sizeof exe);
    if (n > 0 && n < sizeof exe) {
        const bool abs = (exe[0] && exe[1] == ':') || (exe[0] == '\\' && exe[1] == '\\');
        if (!exists(abs ? std::string(exe) : path_of(exe)))
            return std::string("PORT_GAME_EXE is set to ") + exe + ", which does not exist. Build it or clear PORT_GAME_EXE.";
    }
    for (const Setting& s : g_set)
        if (s.env && !strcmp(s.key, "t_pgo_train") && s.sel > 0 && s.sel < (int)s.choices.size()
            && !exists(path_of(s.choices[s.sel].value)))
            return std::string("Advanced > Testing > PGO training run is On, but ") + s.choices[s.sel].value +
                   " does not exist. Build it first (build_cpu.bat pgo-gen) or set that row back to Off.";
    if (!exists(path_of("game\\EBOOT.elf")))
        return "The game program game\\EBOOT.elf is missing. Run Setup.bat again to decrypt it from your copy.";
    int src = PORT_GF_DEFAULT;
    const std::string gf = gf_dir(&src), bad = port_gamefiles_problem(gf, k_gf_required);
    if (!bad.empty())
        return "Your game files were not found. " + bad + "\n\n" +
               (src == PORT_GF_ENV ? "This folder comes from the PS3_VFS_ROOT environment variable."
                : src == PORT_GF_SETTING ? "This folder is set in Saves & tools > Game files folder. Is its drive connected?"
                                         : "Run Setup.bat again, or set Saves & tools > Game files folder if you moved them.");
    return "";
}

static void play_launch()
{
    lx_auto_backup();                       // launcher_extra.inc
    SetEnvironmentVariableA("PORT_CPU_V3", cpu_is_x86_64_v3() ? "1" : "0");   // read by run.bat
    // run.bat runs hidden, so its own missing-file messages would never be seen (and must not wait for a key)
    SetEnvironmentVariableA("PORT_NOPAUSE", "1");
    const std::string missing = game_files_missing();
    if (!missing.empty()) {
        MessageBoxA(g_hw, missing.c_str(), "Launcher", MB_ICONERROR);
        return;
    }
    // The game is started by a hidden cmd after this window closes, so Windows would refuse its activation;
    // let it take the foreground (RSX_CLAIM_FOREGROUND=0 = old behaviour: no grant, and no in-game claim).
    // ASFW_ANY because the game is a grandchild (launcher -> cmd -> game): its PID does not exist yet, a grant
    // to cmd's PID does not pass on to the game, and the right is only usable while the launcher is in front.
    // The game then claims only when the desktop/launcher is in front or there was no input since it started.
    { char cf[8] = ""; GetEnvironmentVariableA("RSX_CLAIM_FOREGROUND", cf, sizeof cf);
      if (cf[0] != '0') AllowSetForegroundWindow(ASFW_ANY); }
    if ((INT_PTR)ShellExecuteA(g_hw, "open", path_of("run.bat").c_str(), NULL, g_dir, SW_HIDE) <= 32) {
        MessageBoxA(g_hw, "Could not start run.bat. Is the game built? (Run Setup.bat first.)", "Launcher", MB_ICONERROR);
        return;
    }
    DestroyWindow(g_hw);
}

// "Rebuild shader cache": deletes the driver-specific compiled caches, keeps the shader lists that say what to build
// (shadercache\rpcs3\shaders_cache\pipelines, raw, and the native renderer's variant / program lists). run.bat restores
// missing files from the %LOCALAPPDATA% backup, so the same files go there too.
#define SHC_GAME_EXE "Resistance2.exe"
#define SHC_BACKUP_DIR "Resistance2Port\\shadercache"
static const char* const g_shc_rebuild_files[] = {
    "rpcs3\\shaders_cache\\vk_pipeline_cache.bin",       // RPCS3 renderer: VkPipelineCache (driver blobs)
    "rpcs3\\shaders_cache\\vk_pipeline_cache.bin.tmp",
    "rpcs3\\shaders_cache\\r2_gpu_stamp.txt",            // which GPU / driver built it
    "rpcs3\\shaders_cache\\r2_pipelines.foz",            // Fossilize database (R2_FOSSILIZE)
    "rpcs3\\shaders_cache\\r3_pipelines.foz",
    "rpcs3\\shaders_cache\\shaderscan.stamp",         // offline shader scan done (runs again on the next Play)
    "vk_pipeline_cache.bin",                               // native Vulkan renderer: VkPipelineCache
};
static bool shc_game_running()
{
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe; pe.dwSize = sizeof pe;
    bool found = false;
    for (BOOL ok = Process32FirstW(snap, &pe); ok && !found; ok = Process32NextW(snap, &pe))
        found = _wcsicmp(pe.szExeFile, L"" SHC_GAME_EXE) == 0;
    CloseHandle(snap);
    return found;
}
static void rebuild_shader_cache()
{
    if (shc_game_running()) {
        MessageBoxA(g_hw, "The game is running. Close it first, then rebuild the shader cache.", "Rebuild shader cache", MB_ICONINFORMATION);
        return;
    }
    if (MessageBoxA(g_hw, "Delete the compiled shader caches for your graphics driver?\n\n"
                    "The list of shaders the game has used is kept: the next time you play, every shader is compiled again "
                    "(with \"Compile shaders before playing\" on, before play begins - this can take a minute).\n\n"
                    "Deleted from shadercache\\ and its backup in %LOCALAPPDATA%\\" SHC_BACKUP_DIR ":\n"
                    "  rpcs3\\shaders_cache\\vk_pipeline_cache.bin, r2_gpu_stamp.txt, *.foz\n"
                    "  vk_pipeline_cache.bin (native Vulkan renderer)\n\n"
                    "With shaderscan.exe installed, the game files are also scanned for shaders again before the next start.",
                    "Rebuild shader cache", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) return;
    std::vector<std::string> roots = { path_of("shadercache") };
    char la[MAX_PATH];
    if (GetEnvironmentVariableA("LOCALAPPDATA", la, MAX_PATH)) roots.push_back(std::string(la) + "\\" SHC_BACKUP_DIR);
    int n = 0, failed = 0; unsigned long long bytes = 0;
    for (const std::string& r : roots)
        for (const char* f : g_shc_rebuild_files) {
            const std::string p = r + "\\" + f;
            WIN32_FILE_ATTRIBUTE_DATA fa;
            if (!GetFileAttributesExA(p.c_str(), GetFileExInfoStandard, &fa)) continue;
            if (DeleteFileA(p.c_str())) { n++; bytes += ((unsigned long long)fa.nFileSizeHigh << 32) | fa.nFileSizeLow; }
            else failed++;
        }
    char b[200];
    if (failed) snprintf(b, sizeof b, "Shader cache: %d file(s) deleted, %d could not be deleted (in use?).", n, failed);
    else if (n) snprintf(b, sizeof b, "Shader cache cleared (%d file(s), %.0f MB). Shaders are rebuilt the next time you play.", n, bytes / 1048576.0);
    else snprintf(b, sizeof b, "The shader cache was already empty. Shaders are built the next time you play.");
    toast(b);
}

// ---- offline shader scan (shaderscan.exe; contract: scratch\shaderscan_launcher_contract.md) ----
// When shaderscan.exe is next to the launcher (or in tools\), Play first lets it add the shaders found in the game
// files to shadercache\rpcs3\shaders_cache (once: it leaves shaderscan.stamp there, which Rebuild shader cache
// deletes), then starts the game, whose start-up preload ("Compile shaders before playing") compiles them. The scan
// runs on a worker thread and the window keeps pumping messages; Skip for now kills it (it runs again next time).
static std::string shaderscan_exe()
{
    for (const char* p : { "shaderscan.exe", "tools\\shaderscan.exe" })
        if (GetFileAttributesA(path_of(p).c_str()) != INVALID_FILE_ATTRIBUTES) return path_of(p);
    return {};
}
static void scan_line(const std::string& l, FILE* log)
{
    if (l.empty()) return;
    char ph[32] = ""; unsigned d = 0, t = 0;
    const bool prog = sscanf(l.c_str(), "@progress %31s %u %u", ph, &d, &t) == 3 ||
                      sscanf(l.c_str(), "[%31[^]]] %u/%u", ph, &d, &t) == 3;
    bool changed = false;
    AcquireSRWLockExclusive(&g_scan_lock);
    if (prog) { changed = g_scan.phase != ph; g_scan.phase = ph; g_scan.done = d; g_scan.total = t; }
    else if (!strncmp(l.c_str(), "@error ", 7)) g_scan.error = l.substr(7);
    else if (!strncmp(l.c_str(), "@summary ", 9)) g_scan.summary = l.substr(9);
    else if (!strncmp(l.c_str(), "@eta ", 5)) g_scan.eta = (unsigned)strtoul(l.c_str() + 5, NULL, 10);
    else if (!strncmp(l.c_str(), "shaderscan: ", 12)) g_scan.error = l.substr(12);
    ReleaseSRWLockExclusive(&g_scan_lock);
    if (log && (!prog || changed || d == t)) { fprintf(log, "%s\n", l.c_str()); fflush(log); }
    if (prog) {
        static DWORD last = 0;
        const DWORD now = GetTickCount();
        if (changed || d == t || now - last >= 50) { last = now; PostMessageA(g_hw, WM_SCAN_PROGRESS, 0, 0); }
    }
}
// Runs one shaderscan command with stdout + stderr on a pipe; returns its exit code (-1: could not run / timed out).
static int scan_exec(std::string cl, DWORD timeout_ms, FILE* log)
{
    SECURITY_ATTRIBUTES sa = { sizeof sa, NULL, TRUE };
    HANDLE rd = NULL, wr = NULL;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return -1;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOA si = {}; si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES; si.hStdOutput = si.hStdError = wr;
    PROCESS_INFORMATION pi = {};
    if (log) { fprintf(log, "> %s\n", cl.c_str()); fflush(log); }
    if (!CreateProcessA(NULL, &cl[0], NULL, NULL, TRUE, CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS, NULL, g_dir, &si, &pi)) {
        if (log) fprintf(log, "could not start it (error %lu)\n", GetLastError());
        CloseHandle(rd); CloseHandle(wr); return -1;
    }
    CloseHandle(wr); CloseHandle(pi.hThread);
    AcquireSRWLockExclusive(&g_scan_lock);
    g_scan.proc = pi.hProcess;
    if (g_scan.cancel) TerminateProcess(pi.hProcess, 1);
    ReleaseSRWLockExclusive(&g_scan_lock);
    bool timed_out = false;
    if (timeout_ms != INFINITE && WaitForSingleObject(pi.hProcess, timeout_ms) == WAIT_TIMEOUT) {
        TerminateProcess(pi.hProcess, 1); timed_out = true;
    }
    std::string line; char buf[4096]; DWORD n = 0;
    while (ReadFile(rd, buf, sizeof buf, &n, NULL) && n)
        for (DWORD i = 0; i < n; i++) {
            if (buf[i] == '\r' || buf[i] == '\n') { scan_line(line, log); line.clear(); }
            else if (line.size() < 4096) line += buf[i];
        }
    scan_line(line, log);
    CloseHandle(rd);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1; GetExitCodeProcess(pi.hProcess, &code);
    AcquireSRWLockExclusive(&g_scan_lock);
    g_scan.proc = NULL;
    ReleaseSRWLockExclusive(&g_scan_lock);
    CloseHandle(pi.hProcess);
    if (log) { fprintf(log, "exit %d%s\n", (int)code, timed_out ? " (timed out)" : ""); fflush(log); }
    return timed_out ? -1 : (int)code;
}
static DWORD WINAPI scan_thread(LPVOID)
{
    const std::string exe = shaderscan_exe(), out = path_of("shadercache\\rpcs3\\shaders_cache");
    CreateDirectoryA(path_of("logs").c_str(), NULL);
    FILE* log = fopen(path_of("logs\\shaderscan.log").c_str(), "w");
    // --check: 0 = this version already seeded the cache, 1 = run it; anything else (or > 10 s) = skip this time
    int rc = scan_exec("\"" + exe + "\" --check --out \"" + out + "\"", 10000, log);
    bool cancelled;
    AcquireSRWLockShared(&g_scan_lock); cancelled = g_scan.cancel; ReleaseSRWLockShared(&g_scan_lock);
    if (rc == 1 && !cancelled) {
        AcquireSRWLockExclusive(&g_scan_lock); g_scan.ran = true; g_scan.phase = "scan"; ReleaseSRWLockExclusive(&g_scan_lock);
        PostMessageA(g_hw, WM_SCAN_PROGRESS, 0, 0);
        // a game files folder elsewhere (Saves & tools): shaderscan reads <--game>\gamefiles or <--game> itself, and the
        // program from <port>\game, given as --eboot when --game is that folder
        int gsrc = PORT_GF_DEFAULT;
        const std::string gf = gf_dir(&gsrc);
        const std::string game_arg = gsrc == PORT_GF_DEFAULT || port_gamefiles_same(gf, path_of("gamefiles"))
            ? "--game \"" + std::string(g_dir) + "\""
            : "--game \"" + gf + "\" --eboot \"" + path_of("game\\EBOOT.elf") + "\"";
        rc = scan_exec("\"" + exe + "\" " + game_arg + " --out \"" + out + "\" --progress", INFINITE, log);
    } else rc = 0;
    g_scan.exit_code = rc;
    if (log) fclose(log);
    PostMessageA(g_hw, WM_SCAN_DONE, 0, 0);
    return 0;
}
static void scan_cancel()
{
    if (g_scan.kind == SCAN_HDUI_REMOVE) return;   // never ended: after its rename the pack is gone, the rest is deleting
    AcquireSRWLockExclusive(&g_scan_lock);
    g_scan.cancel = true;
    if (g_scan.proc) TerminateProcess(g_scan.proc, 1);
    ReleaseSRWLockExclusive(&g_scan_lock);
}
static void scan_finish()
{
    if (g_scan.thread) { WaitForSingleObject(g_scan.thread, INFINITE); CloseHandle(g_scan.thread); g_scan.thread = NULL; }
    KillTimer(g_hw, 2);
    taskbar::clear(g_hw);
    g_scan.active = false;
    if (g_scan.kind == SCAN_HDUI_REMOVE) {
        const bool ok = g_scan.exit_code == 0 && !hdui_have_pack();
        for (auto& s : g_set)
            if (!strcmp(s.key, "hdui")) s.sel = 0;
        save_settings();
        if (g_scan.quit) { DestroyWindow(g_hw); return; }
        InvalidateRect(g_hw, NULL, FALSE);
        if (ok) toast("HD UI pack removed; HD UI pack is off.");
        else MessageBoxA(g_hw, ("mods\\hd_ui could not be removed:\n\n" +
                                (g_scan.error.empty() ? std::string("unknown error (exit ") + std::to_string(g_scan.exit_code) + "; is the game running?)"
                                                      : g_scan.error) +
                                "\n\nHD UI pack is off. Details: logs\\hd_ui_remove.log.").c_str(),
                         "HD UI pack", MB_OK | MB_ICONWARNING);
        return;
    }
    if (g_scan.quit) { DestroyWindow(g_hw); return; }
    if (g_scan.kind == SCAN_HDUI) {
        InvalidateRect(g_hw, NULL, FALSE);
        if (g_scan.cancel) {
            toast(hdui_have_pack() ? "Cancelled: the HD UI pack keeps what was done (Create HD UI pack continues it)."
                                   : "Cancelled.");
            return;
        }
        if (g_scan.exit_code == 0) {
            for (auto& s : g_set)
                if (!strcmp(s.key, "hdui"))
                    for (size_t i = 0; i < s.choices.size(); i++) if (!strcmp(s.choices[i].value, "1")) s.sel = (int)i;
            save_settings();
            MessageBoxA(g_hw, ((g_scan.summary.empty() ? std::string("The HD UI pack is ready.") : g_scan.summary) +
                               "\n\nHD UI pack is now on (Advanced > HD UI pack). Your own copy: don't share mods\\hd_ui.").c_str(),
                        "HD UI pack", MB_OK | MB_ICONINFORMATION);
        } else {
            MessageBoxA(g_hw, ("The HD UI pack could not be made:\n\n" +
                               (g_scan.error.empty() ? std::string("unknown error (exit ") + std::to_string(g_scan.exit_code) + ")"
                                                     : g_scan.error) +
                               "\n\nDetails: logs\\hd_ui_pack.log. The game is unchanged.").c_str(),
                        "HD UI pack", MB_OK | MB_ICONWARNING);
        }
        return;
    }
    play_launch();    // the game starts also when the scan failed or was skipped (logs\shaderscan.log has the details)
}

// ---- HD UI pack (Saves & tools > Create HD UI pack): HDUIPack.exe (project\\hd_ui_pack.cpp) reads the menu / HUD
// textures from the game's archives, upscales them with Real-ESRGAN on the graphics card, the CPU if that fails (tools\hdui_upscaler, SHA-256 checked) and
// writes mods\\hd_ui, which the renderer loads with RSX_HD_UI=1. Same progress panel as the shader scan.
static std::string hdui_exe() { return path_of("HDUIPack.exe"); }
static bool hdui_have_pack()
{
    return GetFileAttributesA(path_of("mods\\hd_ui\\pack.tsv").c_str()) != INVALID_FILE_ATTRIBUTES;
}
// "HDUIPack.exe --status" (reads two small files, starts nothing on the GPU): where the next run upscales: "gpu" (the
// graphics card; what it does not make, on the CPU) or "cpu" (an earlier run failed on the graphics card:
// tools\upscaler\gpu_fault.txt) ("" = could not ask); note: why.
static std::string hdui_gpu_status(std::string& note)
{
    note.clear();
    std::string cl = "\"" + hdui_exe() + "\" --status", out;
    SECURITY_ATTRIBUTES sa = { sizeof sa, NULL, TRUE };
    HANDLE rd = NULL, wr = NULL;
    if (!CreatePipe(&rd, &wr, &sa, 1 << 16)) return "";
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOA si = {}; si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES; si.hStdOutput = si.hStdError = wr;
    PROCESS_INFORMATION pi = {};
    const BOOL ok = CreateProcessA(NULL, &cl[0], NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, g_dir, &si, &pi);
    CloseHandle(wr);
    if (ok) {
        if (WaitForSingleObject(pi.hProcess, 5000) == WAIT_TIMEOUT) TerminateProcess(pi.hProcess, 1);
        char buf[4096]; DWORD n = 0;
        while (out.size() < 65536 && ReadFile(rd, buf, sizeof buf, &n, NULL) && n) out.append(buf, n);
        CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    }
    CloseHandle(rd);
    const size_t at = out.find("@gpu ");
    if (at == std::string::npos) return "";
    std::string l = out.substr(at + 5, out.find_first_of("\r\n", at) - at - 5);
    const size_t sp = l.find(' ');
    if (sp != std::string::npos) note = l.substr(sp + 1);
    return l.substr(0, sp);
}
static DWORD WINAPI hdui_thread(LPVOID)
{
    CreateDirectoryA(path_of("logs").c_str(), NULL);
    FILE* log = fopen(path_of("logs\\hd_ui_pack.log").c_str(), "w");
    AcquireSRWLockExclusive(&g_scan_lock); g_scan.ran = true; g_scan.phase = "read"; ReleaseSRWLockExclusive(&g_scan_lock);
    PostMessageA(g_hw, WM_SCAN_PROGRESS, 0, 0);
    int gsrc = PORT_GF_DEFAULT;
    const std::string gf = gf_dir(&gsrc);     // a game files folder elsewhere (Saves & tools): tell HDUIPack where
    g_scan.exit_code = scan_exec("\"" + hdui_exe() + "\"" + (gsrc == PORT_GF_DEFAULT ? std::string() : " --game \"" + gf + "\""),
                                 INFINITE, log);
    // Cancel ended it (and with it the upscaler) on purpose: its "upscaler running" marker must not read as a PC that
    // froze while upscaling once the PC restarts
    if (g_scan.cancel) DeleteFileA(path_of("tools\\upscaler\\upscaler_running.txt").c_str());
    if (log) fclose(log);
    PostMessageA(g_hw, WM_SCAN_DONE, 0, 0);
    return 0;
}
// The shared start of the progress panel's worker (shader scan, HD UI pack create / remove): nothing of an earlier
// run (a Cancel, its summary or error) carries over.
static void scan_begin(int kind, LPTHREAD_START_ROUTINE fn)
{
    g_scan.kind = kind;
    AcquireSRWLockExclusive(&g_scan_lock);
    g_scan.cancel = g_scan.ran = g_scan.quit = false;
    g_scan.phase.clear(); g_scan.error.clear(); g_scan.summary.clear(); g_scan.done = g_scan.total = g_scan.eta = 0;
    ReleaseSRWLockExclusive(&g_scan_lock);
    g_scan.exit_code = 0;
    g_scan.t0 = GetTickCount();
    g_scan.active = true;
    g_scan.thread = CreateThread(NULL, 0, fn, NULL, 0, NULL);
    if (g_scan.thread) { SetTimer(g_hw, 2, 100, NULL); InvalidateRect(g_hw, NULL, FALSE); return; }
    g_scan.active = false;
}
static void hdui_start()
{
    if (g_scan.active) return;
    if (GetFileAttributesA(hdui_exe().c_str()) == INVALID_FILE_ATTRIBUTES) {
        MessageBoxA(g_hw, "HDUIPack.exe is missing next to the launcher (build.bat makes it).", "HD UI pack", MB_OK | MB_ICONWARNING);
        return;
    }
    // the upscaler keeps the CPU busy: never next to the game
    if (shc_game_running()) {
        MessageBoxA(g_hw, "The game is running. Close it first, then create the HD UI pack: the AI upscaler keeps the "
                          "graphics card and CPU busy.", "HD UI pack", MB_OK | MB_ICONINFORMATION);
        return;
    }
    std::string note;
    const std::string mode = hdui_gpu_status(note);
    std::string msg = hdui_have_pack()
        ? "Update the HD UI pack?\n\nOnly textures that are not in mods\\hd_ui yet are made."
        : "Create the HD UI pack?\n\nThe menu and HUD textures in your game files are upscaled 2-4x by an AI model "
          "(Real-ESRGAN; its 45 MB download the first time) on the graphics card, usually in a few minutes, and needs several GB of disk "
          "(mods\\hd_ui). You can cancel at any time and continue later.";
    msg += mode == "cpu"
        ? "\n\nIt runs on the CPU (about 1 hour on a 6-core CPU), at low priority: the PC stays usable, only slower."
        : "\n\nIf the graphics card fails (a driver error or reset), the AI upscaler is stopped at once and the rest is made "
          "on the CPU (slower); later runs then use the CPU.";
    if (!note.empty()) msg += "\n\nNote: " + note;
    if (MessageBoxA(g_hw, msg.c_str(), "HD UI pack", MB_OKCANCEL | (mode == "cpu" && !note.empty() ? MB_ICONWARNING : MB_ICONINFORMATION)) != IDOK) return;
    save_settings();
    scan_begin(SCAN_HDUI, hdui_thread);
}
// Remove runs on the worker too (a multi-GB pack takes a while to delete) and has no Cancel: HDUIPack --remove first
// renames mods\hd_ui away, so ending it later would only leave files behind.
static DWORD WINAPI hdui_remove_thread(LPVOID)
{
    CreateDirectoryA(path_of("logs").c_str(), NULL);
    FILE* log = fopen(path_of("logs\\hd_ui_remove.log").c_str(), "w");
    AcquireSRWLockExclusive(&g_scan_lock); g_scan.ran = true; g_scan.phase = "remove"; ReleaseSRWLockExclusive(&g_scan_lock);
    PostMessageA(g_hw, WM_SCAN_PROGRESS, 0, 0);
    if (GetFileAttributesA(hdui_exe().c_str()) != INVALID_FILE_ATTRIBUTES)
        g_scan.exit_code = scan_exec("\"" + hdui_exe() + "\" --remove", INFINITE, log);
    else { lx_delete_tree(path_of("mods\\hd_ui")); g_scan.exit_code = 0; }
    if (log) fclose(log);
    PostMessageA(g_hw, WM_SCAN_DONE, 0, 0);
    return 0;
}
static void hdui_remove()
{
    if (g_scan.active) return;
    if (MessageBoxA(g_hw, "Remove the HD UI pack (mods\\hd_ui)?\n\nThe game goes back to its own menu / HUD textures. "
                          "Making it again takes the full time.", "HD UI pack", MB_YESNO | MB_ICONQUESTION) != IDYES) return;
    scan_begin(SCAN_HDUI_REMOVE, hdui_remove_thread);
}

static void play()
{
    if (g_scan.active) return;
    save_settings(); ctl_refresh(); ctl_save();
    if (!g_scan.checked && !shaderscan_exe().empty()) {
        g_scan.checked = true;
        scan_begin(SCAN_SHADERS, scan_thread);
        if (g_scan.active) return;
    }
    play_launch();
}

static void click(int i, float x, float y)
{
    const Widget& w = g_w[i];
    if (w.disabled) return;
    switch (w.t) {
    case W_NAV: if (g_page != w.id) { g_page = w.id; close_dropdown(); } break;
    case W_PLAY: play(); return;
    case W_DROP: open_dropdown(w); break;
    case W_SLIDER: g_drag = w.id; SetCapture(g_hw); slider_set(w.id, x); break;
    case W_TOGGLE: if (w.id == TG_INVERT) { g_minv = !g_minv; ctl_save(); } break;
    case W_KEY: g_cap_a = w.id; g_cap_k = w.sub; break;
    case W_BUTTON:
        if (extra_click(w.id, w.sub)) break;    // launcher_extra.inc
        if (w.id == BT_RESET_CTL) {
            if (MessageBoxA(g_hw, "Put every key, mouse and controller option back to its default?", "Controls",
                            MB_YESNO | MB_ICONQUESTION) == IDYES) { ctl_defaults(); ctl_save(); toast("Controls restored to their defaults."); }
        } else if (w.id == BT_RESET_GFX) restore_graphics();
        else if (w.id == BT_DECK) deck_preset();
        else if (w.id == BT_HOME_PLAY) { play(); return; }
        else if (w.id == BT_HOME_UPDATE) dist_offer_update();
        else if (w.id == BT_HOME_SETTINGS) { g_page = P_DISPLAY; close_dropdown(); }
        else if (w.id == BT_HANDHELD) handheld_preset();
        else if (w.id == BT_FOLDER) ShellExecuteA(g_hw, "open", g_dir, NULL, NULL, SW_SHOWNORMAL);
        else if (w.id == BT_REPORT) port_report_ui(g_hw);
        else if (w.id == BT_SHARE_COPY) sharecode::copy_ui();
        else if (w.id == BT_SHARE_PASTE) sharecode::paste_ui();
        else if (w.id == BT_ADD_STEAM) {
            const std::string m = steamsc::add("Resistance 2");
            MessageBoxA(g_hw, m.c_str(), "Add to Steam", MB_OK | MB_ICONINFORMATION);
        }
        else if (w.id == BT_COMPENDIUM) {
            const std::string c = path_of("compendium\\index.html");
            if (GetFileAttributesA(c.c_str()) != INVALID_FILE_ATTRIBUTES) ShellExecuteA(g_hw, "open", c.c_str(), NULL, NULL, SW_SHOWNORMAL);
            else MessageBoxA(g_hw, "The Compendium is made by Setup from your own game files, after the build.\n\nRun Setup again to make it (the game is not rebuilt when nothing changed).", "Compendium", MB_OK | MB_ICONINFORMATION);
        }
        else if (w.id == BT_LOGS) { CreateDirectoryA(path_of("logs").c_str(), NULL);
                                    ShellExecuteA(g_hw, "open", path_of("logs").c_str(), NULL, NULL, SW_SHOWNORMAL); }
        else if (w.id == BT_CONTROLS_TXT) { ctl_save(); ShellExecuteA(g_hw, "open", "notepad.exe", path_of("controls.txt").c_str(), NULL, SW_SHOWNORMAL); }
        else if (w.id == BT_SAVES) {
            const char* p = getenv("PS3_GAMEDATA_ROOT");
            std::string d = (p && *p) ? std::string(p) : path_of("gamedata");
            for (const char* part : { "\\dev_hdd0", "\\home", "\\00000001", "\\savedata" }) {
                d += part; CreateDirectoryA(d.c_str(), NULL);
            }
            ShellExecuteA(g_hw, "open", d.c_str(), NULL, NULL, SW_SHOWNORMAL);
        } else if (w.id == BT_SHOTS) { CreateDirectoryA(path_of("screenshots").c_str(), NULL);
                                       ShellExecuteA(g_hw, "open", path_of("screenshots").c_str(), NULL, NULL, SW_SHOWNORMAL); }
        else if (w.id == BT_REBUILD_SHADERS) rebuild_shader_cache();
        else if (w.id == BT_RESET_ALL) {
            if (MessageBoxA(g_hw, "Put every launcher setting (display, graphics, PC options, keys and mouse) back to its "
                            "default? Saved games are not touched.", "Reset", MB_YESNO | MB_ICONQUESTION) == IDYES) {
                ctl_defaults(); ctl_save(); restore_graphics(); toast("Everything reset to defaults.");
            }
        }
        break;
    default: break;
    }
    (void)y;
    invalidate();
}

static void set_hot(int i)
{
    if (i == g_hot) return;
    g_hot = i; invalidate();
}

static void scroll_by(float d)
{
    if (g_content_h <= g_view.Height) return;
    g_scroll[g_page] = std::max(0.0f, std::min(g_scroll[g_page] + d, g_content_h - g_view.Height));
    invalidate();
}

static void make_scale(HWND hw)
{
    UINT dpi = 96;
    typedef UINT (WINAPI *GetDpiForWindowFn)(HWND);
    static GetDpiForWindowFn fn = (GetDpiForWindowFn)(void*)GetProcAddress(GetModuleHandleA("user32.dll"), "GetDpiForWindow");
    if (fn && hw) dpi = fn(hw);
    else { HDC dc = GetDC(NULL); dpi = GetDeviceCaps(dc, LOGPIXELSX); ReleaseDC(NULL, dc); }
    g_s = dpi / 96.0;
    make_fonts();
}

static LRESULT CALLBACK wndproc(HWND hw, UINT msg, WPARAM wp, LPARAM lp)
{
    if (g_scan.active) {   // offline shader scan running: only Skip for now / closing the window
        switch (msg) {
        case WM_LBUTTONDOWN:
            if (g_scan.skip_btn.Contains((float)GET_X_LPARAM(lp), (float)GET_Y_LPARAM(lp))) scan_cancel();
            return 0;
        case WM_KEYDOWN: if (wp == VK_ESCAPE) scan_cancel(); return 0;
        case WM_MOUSEMOVE: case WM_RBUTTONDOWN: case WM_MBUTTONDOWN: case WM_XBUTTONDOWN: case WM_LBUTTONUP:
        case WM_MOUSEWHEEL: case WM_CHAR: return 0;
        case WM_CLOSE: g_scan.quit = true; scan_cancel(); return 0;
        case WM_QUERYENDSESSION: return TRUE;
        case WM_ENDSESSION:
            // Windows signs out / shuts down / restarts cleanly: the HD UI pack run is ended now, and its marker
            // (tools\upscaler\upscaler_running.txt) removed, so the next run does not take this for a crash
            if (wp && g_scan.kind == SCAN_HDUI) {
                scan_cancel();
                if (g_scan.thread) WaitForSingleObject(g_scan.thread, 5000);
                DeleteFileA(path_of("tools\\upscaler\\upscaler_running.txt").c_str());
            }
            return 0;
        default: break;
        }
    }
    switch (msg) {
    case WM_SCAN_PROGRESS: invalidate(); return 0;
    case WM_SCAN_DONE: scan_finish(); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps; HDC dc = BeginPaint(hw, &ps); paint(dc); EndPaint(hw, &ps); return 0; }
    case WM_SIZE: invalidate(); return 0;
    case WM_ACTIVATEAPP:
        if (wp && ctl_refresh()) invalidate();   // the game's key binding page may have changed controls.txt
        break;
    case WM_GETMINMAXINFO: {
        MINMAXINFO* mi = (MINMAXINFO*)lp;
        mi->ptMinTrackSize.x = S(860); mi->ptMinTrackSize.y = S(600); return 0; }
    case 0x02E0: {   // WM_DPICHANGED
        g_s = HIWORD(wp) / 96.0; make_fonts();
        RECT* r = (RECT*)lp;
        SetWindowPos(hw, NULL, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        invalidate(); return 0; }
    case WM_TIMER:
        if (wp == 2) {   // shader scan progress animation, and the taskbar button's bar
            AcquireSRWLockShared(&g_scan_lock); const unsigned d = g_scan.done, t = g_scan.total; ReleaseSRWLockShared(&g_scan_lock);
            taskbar::show(hw, d, t); invalidate(); return 0; }
        KillTimer(hw, 1); g_toast.clear(); invalidate(); return 0;
    case WM_MOUSEMOVE: {
        const float x = (float)GET_X_LPARAM(lp), y = (float)GET_Y_LPARAM(lp);
        TRACKMOUSEEVENT tme = { sizeof tme, TME_LEAVE, hw, 0 }; TrackMouseEvent(&tme);
        if (g_drag) { slider_set(g_drag, x); invalidate(); return 0; }
        if (g_dd.open) { const int h = dd_hit(x, y); if (h != g_dd.hot) { g_dd.hot = h; invalidate(); } return 0; }
        layout(); set_hot(hit(x, y));
        return 0; }
    case WM_MOUSELEAVE: if (!g_drag) set_hot(-1); return 0;
    case WM_LBUTTONDOWN: case WM_RBUTTONDOWN: case WM_MBUTTONDOWN: case WM_XBUTTONDOWN: {
        const float x = (float)GET_X_LPARAM(lp), y = (float)GET_Y_LPARAM(lp);
        layout();
        if (g_cap_a != -1) {
            // a click on the box being set binds that button; a click anywhere else cancels
            int i = hit(x, y);
            const bool on_box = i >= 0 && g_w[i].t == W_KEY && g_w[i].id == g_cap_a && g_w[i].sub == g_cap_k;
            if (!on_box && msg == WM_LBUTTONDOWN) { g_cap_a = g_cap_k = -1; invalidate(); return 0; }
            capture_done(msg == WM_LBUTTONDOWN ? "MOUSE1" : msg == WM_RBUTTONDOWN ? "MOUSE2" : msg == WM_MBUTTONDOWN ? "MOUSE3"
                         : GET_XBUTTON_WPARAM(wp) == XBUTTON1 ? "MOUSE4" : "MOUSE5");
            return msg == WM_XBUTTONDOWN ? TRUE : 0;
        }
        if (g_dd.open) {
            const int h = dd_hit(x, y);
            if (h >= 0 && msg == WM_LBUTTONDOWN) dd_set(g_dd.kind, g_dd.idx, h);
            close_dropdown(); invalidate(); return 0;
        }
        const int i = hit(x, y);
        if (msg == WM_RBUTTONDOWN && i >= 0 && g_w[i].t == W_KEY) {     // right-click clears
            if (g_w[i].id == -2) { g_mrelease = "F8"; toast("The cursor key can't be empty: it's back to F8."); }
            else {
                const int a = g_w[i].id, k = g_w[i].sub;
                const std::string nm = g_acts[a].name;
                if (g_bind[a][k].empty()) {
                    if (!act_keys(a)) {
                        if (act_restore(a)) toast("\"" + nm + "\" has its default key back.");
                        else toast("\"" + nm + "\": its default key does something else now. Click the box to choose a key.");
                    }
                } else if (act_required(a) && act_keys(a) == 1)
                    toast("\"" + nm + "\" needs a key. Click the box to choose another one.");
                else g_bind[a][k].clear();
            }
            ctl_save(); invalidate(); return 0;
        }
        if (msg == WM_LBUTTONDOWN && i >= 0) {
            if (g_w[i].t == W_PLAY || (g_w[i].t == W_BUTTON && g_w[i].id == BT_HOME_PLAY)) { g_press = i; SetCapture(hw); invalidate(); return 0; }
            click(i, x, y);
        }
        return 0; }
    case WM_LBUTTONUP: {
        const float x = (float)GET_X_LPARAM(lp), y = (float)GET_Y_LPARAM(lp);
        if (g_drag) { const int d = g_drag; g_drag = 0; ReleaseCapture(); slider_commit(d); invalidate(); return 0; }
        if (g_press >= 0) {
            const int p = g_press; g_press = -1; ReleaseCapture(); layout();
            if (hit(x, y) == p) { click(p, x, y); return 0; }
            invalidate();
        }
        return 0; }
    case WM_MOUSEWHEEL: {
        const int d = GET_WHEEL_DELTA_WPARAM(wp);
        if (g_cap_a != -1) { capture_done(d > 0 ? "WHEELUP" : "WHEELDOWN"); return 0; }
        if (g_dd.open) return 0;
        scroll_by(-d / 120.0f * SF(60));
        POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) }; ScreenToClient(hw, &pt);
        layout(); set_hot(hit((float)pt.x, (float)pt.y));
        return 0; }
    case WM_KEYDOWN: case WM_SYSKEYDOWN: {
        if (g_cap_a != -1) {
            const char* n = vk_name((int)wp);
            if (n) capture_done(n);
            return 0;
        }
        if (wp == VK_ESCAPE && g_dd.open) { close_dropdown(); invalidate(); return 0; }
        if (wp == VK_PRIOR) { scroll_by(-g_view.Height * 0.8f); return 0; }
        if (wp == VK_NEXT)  { scroll_by(g_view.Height * 0.8f); return 0; }
        if (wp == VK_HOME)  { scroll_by(-1e6f); return 0; }
        if (wp == VK_END)   { scroll_by(1e6f); return 0; }
        if (wp == VK_RETURN && !g_dd.open) { play(); return 0; }
        if (msg == WM_SYSKEYDOWN) break;
        return 0; }
    case WM_SYSKEYUP: case WM_SYSCHAR: if (g_cap_a != -1) return 0; break;
    case WM_SYSCOMMAND: if ((wp & 0xFFF0) == SC_KEYMENU && g_cap_a != -1) return 0; break;   // F10 / Alt while capturing
    case WM_KILLFOCUS: if (g_cap_a != -1) { g_cap_a = g_cap_k = -1; invalidate(); } if (g_dd.open) { close_dropdown(); invalidate(); } return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcA(hw, msg, wp, lp);
}

static void dark_titlebar(HWND hw)
{
    BOOL on = TRUE;
    if (FAILED(DwmSetWindowAttribute(hw, 20, &on, sizeof on)))   // DWMWA_USE_IMMERSIVE_DARK_MODE
        DwmSetWindowAttribute(hw, 19, &on, sizeof on);            // older Windows 10 builds
    COLORREF cap = RGB(17, 18, 20);
    DwmSetWindowAttribute(hw, 35, &cap, sizeof cap);              // DWMWA_CAPTION_COLOR (Windows 11)
}

// RecompLauncher updates replace the port's files but never run the build again, so the game stayed on the old build
// (Resistance-Fall-of-Man-Recomp#52). build.bat writes VERSION into build\built_version.txt when it succeeds; when that
// differs (or is missing), --play first runs the same rebuild as "Update now" (setup.ps1 -Unattended) with a progress window.
static std::string read_first_line(const std::string& p)
{
    FILE* f = fopen(p.c_str(), "rb");
    if (!f) return std::string();
    char b[128] = {};
    fread(b, 1, sizeof b - 1, f);
    fclose(f);
    std::string s = b;
    const size_t e = s.find_first_of("\r\n");
    if (e != std::string::npos) s.resize(e);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.pop_back();
    return s;
}
static bool rebuild_if_stale()
{
    const std::string want = read_first_line(path_of("VERSION"));
    const std::string stamp = path_of("build\\built_version.txt");
    if (want.empty() || read_first_line(stamp) == want) return true;
    std::string cl = "powershell.exe -NoProfile -ExecutionPolicy Bypass -File \"" + path_of("setup.ps1") + "\" -Unattended";
    std::string title = "Building the update to " + want + " (a few minutes; the game starts when it is done)";
    int pc = pg_console_only() ? -1 : pg_run(cl, title, "logs\\setup_script.log");   // launcher_progress.inc
    if (pc >= 0) {
        if (pc) return false;
        if (FILE* f = fopen(stamp.c_str(), "wb")) { fputs(want.c_str(), f); fclose(f); }
        return true;
    }
    STARTUPINFOA si = { sizeof si };
    si.lpTitle = &title[0];
    PROCESS_INFORMATION pi = {};
    if (!CreateProcessA(NULL, &cl[0], NULL, NULL, FALSE, CREATE_NEW_CONSOLE, NULL, g_dir, &si, &pi)) return false;
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    if (code) return false;
    if (FILE* f = fopen(stamp.c_str(), "wb")) { fputs(want.c_str(), f); fclose(f); }   // setup found nothing to build
    return true;
}

// "Launcher.exe --play" (RecompLauncher, recomplauncher.json): no window. Rewrites settings.bat from settings.ini (the
// RecompLauncher may have changed it), runs the shader scan, starts run.bat hidden and waits until the game has closed.
// Exit codes: 0 = played, 3 = not built yet, game\EBOOT.elf or the game files missing (run Setup, or check the game
// files folder), 4 = run.bat could not start, 5 = rebuilding after an update failed (logs\setup_script.log).
static int play_headless()
{
    load_settings();
    save_settings();
    ctl_load();
    if (g_ctl_migrated) ctl_save();
    if (!game_files_missing().empty()) return 3;
    if (!rebuild_if_stale()) return 5;
    SetEnvironmentVariableA("PORT_NOPAUSE", "1");   // run.bat is hidden: never wait for a key
    if (!shaderscan_exe().empty()) scan_thread(NULL);
    lx_auto_backup();
    SetEnvironmentVariableA("PORT_CPU_V3", cpu_is_x86_64_v3() ? "1" : "0");   // read by run.bat
    SHELLEXECUTEINFOA se = { sizeof se };
    se.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    se.lpVerb = "open";
    const std::string bat = path_of("run.bat");
    se.lpFile = bat.c_str();
    se.lpDirectory = g_dir;
    se.nShow = SW_HIDE;
    if (!ShellExecuteExA(&se) || !se.hProcess) return 4;
    WaitForSingleObject(se.hProcess, INFINITE);   // run.bat waits for the game, then backs up the shader cache
    CloseHandle(se.hProcess);
    return 0;
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE, LPSTR cmd, int show)
{
    // per-monitor DPI awareness, so text is sharp at 125% / 150% scaling
    typedef BOOL (WINAPI *SetCtx)(HANDLE);
    if (SetCtx f = (SetCtx)(void*)GetProcAddress(GetModuleHandleA("user32.dll"), "SetProcessDpiAwarenessContext"))
        f((HANDLE)-4);   // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
    else SetProcessDPIAware();

    GetModuleFileNameA(NULL, g_dir, MAX_PATH);
    if (char* sl = strrchr(g_dir, '\\')) *sl = 0;
    g_cmd = cmd;
    if (cmd && strstr(cmd, "--update-progress")) return pg_update_main();   // launcher_progress.inc (a copy in %TEMP%)
    register_options();
    register_pc_options();
    register_input_options();
    register_extra_options();               // launcher_extra.inc
    dist_init();                            // launcher_dist.inc: "updates" option, Wine / Deck choices
    cat_mark_hidden();                      // launcher_cats.inc: rows on no page keep their defaults
    detect_hardware(cmd);
    deck_defaults(false);
    lx_framegen_filter();                   // launcher_extra.inc: Frame Generation choices for this GPU
    // non-interactive: "Launcher.exe --detect [--sim-gpu "name" --sim-vram GB --sim-cores N --sim-threads N
    // --sim-screen WxH --sim-hz N]" prints what was detected and recommended; "--table" prints the mapping for
    // a set of example PCs. Nothing is saved and no window opens.
    if (cmd && (strstr(cmd, "--detect") || strstr(cmd, "--table"))) {
        FILE* out = stdout;
        if (!GetStdHandle(STD_OUTPUT_HANDLE) || GetFileType(GetStdHandle(STD_OUTPUT_HANDLE)) == FILE_TYPE_UNKNOWN) {
            if (AttachConsole(ATTACH_PARENT_PROCESS)) freopen_s(&out, "CONOUT$", "w", stdout);
        }
        if (strstr(cmd, "--table")) {
            struct Ex { const char* gpu; double vram; int cores, threads, w, h, hz; };
            static const Ex ex[] = {
                { "Intel(R) UHD Graphics 620", 0.5, 4, 4, 1920, 1080, 60 },
                { "Intel(R) UHD Graphics 770", 0.5, 4, 8, 1920, 1080, 60 },
                { "AMD Radeon(TM) 780M Graphics", 2, 8, 16, 1920, 1200, 120 },
                { "NVIDIA GeForce GTX 1050 Ti", 4, 4, 4, 1920, 1080, 60 },
                { "NVIDIA GeForce GTX 1650", 4, 4, 8, 1920, 1080, 60 },
                { "AMD Radeon RX 580", 8, 6, 12, 1920, 1080, 60 },
                { "NVIDIA GeForce GTX 1070", 8, 6, 12, 2560, 1440, 144 },
                { "NVIDIA GeForce RTX 3050", 8, 6, 12, 1920, 1080, 144 },
                { "NVIDIA GeForce RTX 2060", 6, 6, 12, 1920, 1080, 144 },
                { "NVIDIA GeForce RTX 3060", 12, 6, 12, 2560, 1440, 144 },
                { "NVIDIA GeForce RTX 3070", 8, 8, 16, 2560, 1440, 165 },
                { "AMD Radeon RX 6700 XT", 12, 8, 16, 2560, 1440, 144 },
                { "NVIDIA GeForce RTX 4060", 8, 8, 16, 1920, 1080, 144 },
                { "NVIDIA GeForce RTX 4070", 12, 8, 16, 1920, 1080, 144 },
                { "NVIDIA GeForce RTX 4070 SUPER", 12, 8, 16, 2560, 1440, 165 },
                { "NVIDIA GeForce RTX 4080", 16, 8, 16, 2560, 1440, 240 },
                { "NVIDIA GeForce RTX 3080", 10, 8, 16, 3840, 2160, 60 },
                { "NVIDIA GeForce RTX 4090", 24, 16, 32, 3840, 2160, 144 },
                { "AMD Radeon RX 7900 XTX", 24, 8, 16, 3840, 2160, 144 },
                { "Intel(R) Arc(TM) A770 Graphics", 16, 6, 12, 2560, 1440, 60 },
            };
            for (const Ex& e : ex) {
                r2ac::Hardware h;
                strcpy_s(h.gpu, e.gpu);
                h.vendor = r2ac::has(e.gpu, "NVIDIA") ? 0x10DE : r2ac::has(e.gpu, "AMD") ? 0x1002 : 0x8086;
                h.vram_gb = e.vram; h.cores = e.cores; h.threads = e.threads; h.ram_gb = 16;
                h.screen_w = e.w; h.screen_h = e.h; h.refresh = e.hz;
                r2ac::classify(h);
                r2ac::Settings s = r2ac::recommend(h);
                char a[512], b[512];
                r2ac::describe_hw(h, a, sizeof a); r2ac::describe(s, b, sizeof b);
                fprintf(out, "%s\n    -> %s\n    [fps=%s res=%s fsr=%s upscale=%s aniso=%s filter=%s sharpen=%s cpu=%s shader=%s]\n",
                        a, b, s.fps, s.res, s.fsr, s.upscale, s.aniso, s.filter, s.sharpen, s.cpu, s.shader);
            }
        } else {
            for (auto& s : g_set) s.sel = s.def;
            fprintf(out, "Detected:    %s\nRecommended: %s\n\nsettings.bat:\n", g_hw_desc.c_str(), g_rec_desc.c_str());
            write_env(out);
        }
        fflush(out);
        return 0;
    }
    // test hook: "Launcher.exe --resave" reads settings.ini and writes settings.ini and settings.bat again (no window)
    if (cmd && strstr(cmd, "--resave")) { load_settings(); ctl_load(); return (save_settings() && (!g_ctl_migrated || ctl_save())) ? 0 : 1; }
    if (cmd && strstr(cmd, "--play")) return play_headless();
    load_settings();
    // keep settings.bat in step with what the window shows: a settings.bat restored on its own (Saved Games
    // backup, run.bat) or left by an older build could hold other values (a user had shaders=sync in
    // settings.bat while the launcher showed Asynchronous) until something was changed
    save_settings();
    ctl_load();
    if (g_ctl_migrated) ctl_save();

    GdiplusStartupInput gsi; GdiplusStartup(&g_gdip, &gsi, NULL);
    g_no_key_art = cmd && strstr(cmd, "--sim-noart");
    load_art();

    WNDCLASSEXA wc = { sizeof wc };
    wc.lpfnWndProc = wndproc; wc.hInstance = inst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hIcon = LoadIcon(inst, MAKEINTRESOURCE(1)); if (!wc.hIcon) wc.hIcon = LoadIcon(NULL, IDI_APPLICATION);
    wc.lpszClassName = "PortLauncher2";
    RegisterClassExA(&wc);

    make_scale(NULL);
    // 940 x 640 (logical), shrunk to fit the work area
    RECT wa; SystemParametersInfoA(SPI_GETWORKAREA, 0, &wa, 0);
    const DWORD style = WS_OVERLAPPEDWINDOW;
    RECT r = { 0, 0, S(940), S(640) };
    AdjustWindowRect(&r, style, FALSE);
    int ww = r.right - r.left, wh = r.bottom - r.top;
    ww = std::min(ww, (int)(wa.right - wa.left)); wh = std::min(wh, (int)(wa.bottom - wa.top));
    g_hw = CreateWindowExA(0, wc.lpszClassName, "Resistance 2", style,
                           wa.left + (wa.right - wa.left - ww) / 2, wa.top + (wa.bottom - wa.top - wh) / 2,
                           ww, wh, NULL, NULL, inst, NULL);
    make_scale(g_hw);
    dark_titlebar(g_hw);
    // test hook: "Launcher.exe --page N" opens on that page (used for screenshots)
    if (cmd && strstr(cmd, "--page ")) { int p = atoi(strstr(cmd, "--page ") + 7); if (p >= 0 && p < P_COUNT) g_page = p; }
    if (cmd && strstr(cmd, "--scroll ")) g_scroll[g_page] = (float)atof(strstr(cmd, "--scroll ") + 9);
    ShowWindow(g_hw, show);
    UpdateWindow(g_hw);
    ctl_note_old_swap();
    dist_start(g_hw);                       // launcher_dist.inc: update check, Deck controller
    port_report_start(g_hw, g_dir);         // port_report.cpp

    MSG m;
    while (GetMessageA(&m, NULL, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageA(&m); }
    delete g_art_scaled; delete g_art; delete g_banner_scaled; delete g_side_art;
    GdiplusShutdown(g_gdip);
    return 0;
}
