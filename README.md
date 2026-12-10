# Resistance 2 — native PC port/recomp (work in progress)

A static recompilation of the PS3 game *Resistance 2* into a native Windows program. No emulation of the CPU: the game's PowerPC and SPU code is translated to C/C++ and compiled for your PC. Graphics go through RPCS3's Vulkan renderer, with NVIDIA DLSS / AMD FSR upscaling, 60 fps, keyboard and mouse controls, and higher resolutions.

> ⚠️ **Beta.** Every chapter has been played on my PC, but the campaign hasn't been completed in one run yet. Some crashes or freezes may still happen: please [report them](docs/REPORTING.md).

**Performance on my PC** (Ryzen 5 5600X, GeForce RTX 5070, 32 GB RAM, Windows 11, 1080p): a steady **60 fps** in most places; the biggest fights are limited by the CPU and can drop to the high 30s, and level streaming can dip briefly lower.

> **No game files are included.** You need your own copy of the game. Setup builds the game on your PC from your copy; the generated code and the built game never leave your PC, and no prebuilt game is released. (Full notice: [docs/FAQ.md](docs/FAQ.md#about-game-files).)

**New in 0.4.1-beta:** the Compendium (weapons, enemies and intel from your own game files, on the launcher's Extras page), a Setup time estimate for your PC and fewer antivirus false alarms. See the [changelog](docs/CHANGELOG.md).

## What you need

- A PC running Windows 10 or 11 (64-bit).
- A CPU with AVX2: Intel 4th gen or newer, or any AMD Ryzen. Older CPUs get the slower variant without AVX2 (`build_baseline\`, built by setup); its minimum is SSE4.1 (Intel Core 2 Penryn / 45 nm or newer, AMD Bulldozer / FX or newer). On a CPU below that, the game says the processor is below the minimum (SSE4.1) and exits; setup skips the variant without AVX2 only when Windows reports SSE4.1 as missing (older Windows 10 versions can't tell, and then it is built as usual).
- A Vulkan 1.3 GPU. DLSS needs a GeForce RTX card; everything else (including FSR) works on AMD, NVIDIA and Intel. Only tested on NVIDIA so far.
- Your own dump of **Resistance 2, EU disc (BCES00226), version 1.00**. This is the folder that contains `PS3_GAME`, the same kind of folder RPCS3 uses. Other regions and patched versions are not supported yet.
- About 35 GB of free disk space: ~22 GB for the game files and the rest for the build tools and the build.
- An internet connection for the setup.

## Install

1. Download the release from the [Releases page](https://github.com/miroslavdanutalexandru-alt/Resistance2Port/releases) and unzip **all** of it to a folder with no spaces in the path, for example `C:\Games\Resistance2Port` (or run the `-Setup-<version>.exe` installer).
2. Run **`Setup.exe`**. It is not code-signed: if Windows says *"Windows protected your PC"*, click **More info → Run anyway**.
3. Pick your game: **ISO...** or **Folder...**. Setup checks it and tells you what to do if it can't be used.
4. Click **Install** and wait. Setup asks before installing the free build tools it needs, copies your game and builds it. The first time takes about 30-75 minutes; you can keep using the PC.
5. Play with the **launcher** (Start menu or desktop shortcut).

More details, requirements, manual install, Steam Deck / Linux and troubleshooting: [docs/INSTALL.md](docs/INSTALL.md). Common questions: [docs/FAQ.md](docs/FAQ.md).

## Updating

The launcher updates itself: when a new version is out it downloads it, rebuilds only what changed and keeps your settings, saves and game copy. If anything fails, the old files are put back. Prefer to be asked first? Set **Updates** to **Notify** (or **Off**) in the launcher. You can also run the new Setup over your old install, in the same folder. Your settings are also backed up in `Saved Games\Resistance 2\config`. Details: [docs/FAQ.md](docs/FAQ.md#updates-settings-backup-and-first-launch).

## Playing

- Start the game from the **launcher**. It has all the settings and key bindings, and **Recommended for this PC** picks settings for you.
- The first start prepares and compiles the shaders (a progress panel), so levels play smoothly from the first visit. See [docs/SHADERS.md](docs/SHADERS.md).
- **Keyboard and mouse:** WASD, mouse look, Mouse1 fire, Mouse2 aim, R reload, G grenade, E use, V / Mouse4 melee, Q / wheel switch weapon, T flashlight, M map, Esc pause. Every key can be changed.
- **Controllers:** Xbox, PlayStation (DualShock 4, DualSense), Switch Pro and others work out of the box. Button prompts follow the device you used last.
- **PC keys:** F10 PC menu (or hold View + Menu), F9 more PC options, F3 performance overlay, F12 / PrtScn screenshot, F7 photo mode, Alt+Enter fullscreen / window.

Full controls, gyro aiming, local co-op and online: [docs/CONTROLS.md](docs/CONTROLS.md). Every option: [docs/SETTINGS.md](docs/SETTINGS.md).

## Features

- Runs natively on Windows (no CPU emulation), at **60 fps** by default (30 on PS3), up to uncapped.
- **NVIDIA DLSS**, **AMD FSR 3.1** and **Intel XeSS** (experimental) upscaling; resolutions up to 4K.
- **Frame Generation** (experimental): DLSS on RTX 40/50, FSR 3 on other cards. NVIDIA Reflex.
- Ultrawide, field of view, HDR output, colour-blind filters, sharper shadows and longer detail distances.
- Raw mouse aiming, key rebinding, controller support with gyro aiming, local split-screen co-op.
- PC menus in game, screenshots, photo mode, local trophies, Discord status, save backups and RPCS3 save import.
- Optional **PC remaster** features (off by default): HD texture-pack support (for packs made by modders; none included yet), motion blur, colour grading, headphone 3D audio, full dynamic range, Sixaxis motion, DualSense adaptive triggers, water reflections, soft shadows.
- **Shared shader list** and **shaderscan** for fewer shader stutters ([docs/SHADERS.md](docs/SHADERS.md)).
- Mods folder ([docs/MODDING.md](docs/MODDING.md)), built-in benchmark and automatic updates.

## How it works

- Setup decrypts the game's program from your copy and translates its PowerPC (PPU) and SPU code into C/C++ (static recompilation), re-applies this port's own fixes to that code, and compiles it into a normal Windows program with clang. Nothing is emulated at run time.
- [ps3recomp](https://github.com/sp00nznet/ps3recomp) (by sp00nznet, modified here) replaces the PS3 system: memory, threads, file system, audio, input and SPU scheduling.
- Graphics: the game's RSX command stream goes to RPCS3's RSX core and **Vulkan** renderer, built in as a library with this port's patch (DLSS / FSR upscaling, display modes, fixes for running outside the emulator). Setup downloads RPCS3's source and applies the patch.

### Insomniac engine quirks

- **Built around SPU jobs.** The main game thread hands collision, particles, animation and other work to the PS3's SPU co-processors and waits for the answers. On a PC those jobs run as translated code on ordinary CPU threads, so in heavy fights the frame rate is set by the main thread and those jobs, which is why a fast CPU helps most.
- **Made for 30 fps.** The game clock has minimum frame times, and some movement code assumes a 30 fps step: above about 75 fps the hero could not start walking. The port patches these so 60 fps and higher work.
- **Waits on the GPU.** The game asks the graphics chip how many pixels of an object were visible (occlusion / ZCULL queries) and uses the answers to hide things. On a PC, waiting for those answers stalled the renderer, and with upscalers the counts wobble, which made characters blink out (fixed).
- **Shaders are made on the fly.** Every PS3 shader has to be translated and compiled for your graphics card the first time it is seen, which causes stutters. A shared list of the shaders seen in full playthroughs, plus [shaderscan](https://github.com/miroslavdanutalexandru-alt/shaderscan), compiles them before you play.

### Why not a native renderer?

A renderer written just for this game would still have to translate the same PS3 graphics commands and shaders, so most of the work stays. And the renderer is not what limits the frame rate: after the render-thread fixes (in Resistance 2's first helicopter level it went from about 30 to about 54 fps; it now needs about 9 µs per draw), the game's own main thread and SPU jobs are the limit. A new renderer would also throw away the accuracy RPCS3 has built up over many years. So the work goes into the CPU side instead. A native renderer is still being researched (`R2_NATIVE`, off by default), but it isn't expected to raise the frame rate much.

The full technical notes are in [docs/TECHNICAL.md](docs/TECHNICAL.md).

## Known issues

- Every chapter has been played on my PC, but not the whole campaign in one run. Occasional freezes can still happen.
- Lighting and bloom can look brighter in some spots at 60 fps. Use 30 fps if it bothers you.
- With DLSS, some foliage and wire fences can still shimmer.
- The biggest fights are CPU-bound (high 30s on a mid-range CPU).
- Frame Generation is experimental; changing it in game applies at the next start.
- Exclusive fullscreen can give black F12 screenshots. Borderless avoids it.
- Harmless "open FAIL" lines in the log for files the EU disc doesn't have.

The full list, with explanations: [docs/FAQ.md](docs/FAQ.md#known-issues-full-list).

## Future plans

No dates; priorities depend on what testers report (details in [docs/ROADMAP.md](docs/ROADMAP.md)).

- Fix the remaining freezes.
- Ambient occlusion that works with DLSS, and less shimmer on foliage and fences.
- A reliable ultrawide HUD.
- **Online co-op** through community servers.
- Possibly one launcher for all three Resistance ports.

**PC remaster ideas** (optional, like the remaster options already in; some need a lot of research and may not turn out possible):

- Free-camera **photo mode**.
- **Contact shadows** and **volumetric fog / god rays**.
- Full-rate animation for far-away characters.
- Subtitle background box and a recolourable crosshair.
- **Weapon hotkeys 1-9** on the keyboard.
- **Ray-traced shadows and reflections** (a big project).
- **Two-monitor split-screen**.

## Reporting problems

If something goes wrong, please tell me how to reproduce it and send the session's log from the `logs\` folder (the launcher has a button for it). How to make a good report: [docs/REPORTING.md](docs/REPORTING.md).

## More documentation

| Page | What's in it |
|---|---|
| [docs/CHANGELOG.md](docs/CHANGELOG.md) | What changed in each version |
| [docs/INSTALL.md](docs/INSTALL.md) | Install details, manual install, Steam Deck / Linux, troubleshooting |
| [docs/FAQ.md](docs/FAQ.md) | Setup questions, updates, the full known-issues list |
| [docs/CONTROLS.md](docs/CONTROLS.md) | Keyboard, mouse, controllers, gyro, local co-op, online |
| [docs/SETTINGS.md](docs/SETTINGS.md) | Every launcher option and switch, graphics, audio |
| [docs/SHADERS.md](docs/SHADERS.md) | Shader cache, the shared shader list, shaderscan |
| [docs/TECHNICAL.md](docs/TECHNICAL.md) | How it works, renderer and performance internals |
| [docs/MODDING.md](docs/MODDING.md) | Mods and texture packs |
| [docs/ROADMAP.md](docs/ROADMAP.md) | Plans |
| [docs/RELEASE_HISTORY.md](docs/RELEASE_HISTORY.md) | Detailed notes of every release |

## Credits and licences

- [Resistance: Fall of Man PC port](https://github.com/Psyykosis/Resistance-Fall-of-Man-Recomp): this port builds on its runtime, tools and research (SPURS/SPU job handling, frame pacing, input, audio and video fixes).
- ps3recomp, by Ned Heller / sp00nznet: MIT.
- SoundTouch 2.4.1 by Olli Parviainen (audio time stretching), in `ps3recomp/third_party/soundtouch/`: LGPL-2.1 (`COPYING.TXT` there).
- at3_standalone, FFmpeg's ATRAC3 / ATRAC3plus decoders made standalone by the PPSSPP project (PPSSPP commit `ebc151f`), in `ps3recomp/third_party/at3_standalone/`: LGPL-2.1-or-later (`COPYING.LGPLv2.1` there). Like SoundTouch it is linked statically; this repository is the source you need to relink it with a modified version.
- Valve Fossilize (Vulkan pipeline recording and replay, `R2_FOSSILIZE`), with RapidJSON, miniz and dirent for Windows, in `ps3recomp/third_party/fossilize/`: MIT (`LICENSE` there, RapidJSON and dirent licences in their folders).
- RPCS3 (RSX core and Vulkan renderer), downloaded during setup and patched: GPL-2.0. Because the built game links RPCS3 code, **the built program is distributed under the GPL-2.0**; the patch in this repository is GPL-2.0 too.
- AMD FidelityFX SDK (FSR 3.1): MIT, © Advanced Micro Devices.
- NVIDIA DLSS SDK v310.9.16, downloaded during setup into `tools/dlss/` only after you accept NVIDIA's licence: NVIDIA RTX SDK licence (`tools/dlss/LICENSE.txt`), not part of this repository. It is used only by the separate DLSS bridge DLL that build.bat builds on your PC. This port uses NVIDIA DLSS; NVIDIA, GeForce RTX and NVIDIA DLSS are trademarks of NVIDIA Corporation.
- Intel XeSS SDK 2.1.1 (runtime `libxess.dll` and headers), downloaded during setup into `tools/xess/` only after you accept Intel's licence, and not part of this repository: Intel Simplified Software License (`tools/xess/LICENSE.txt`, third-party notices in `tools/xess/third-party-programs.txt`). `build.bat` copies the unmodified `libxess.dll` next to the game; reverse engineering it is not allowed. Needs the Visual C++ 2015-2022 runtime (14.40 or newer).
- NVIDIA Streamline SDK 2.14.16 (headers, `sl.*.dll`, `nvngx_dlssg.dll`, `NvLowLatencyVk.dll`), downloaded during setup into `tools/streamline/` only after you accept NVIDIA's licence, and not part of this repository. Headers: MIT (`tools/streamline/license.txt`); the DLLs are NVIDIA RTX SDK / Reflex redistributables (`tools/streamline/nvngx_dlss.license.txt`, `reflex.license.txt`, `3rd-party-licenses.md`). `build.bat` copies them unmodified next to the game.
- FFmpeg 7.1 (the BtbN `win64-lgpl-shared-7.1` build: unmodified `avcodec-61`, `avutil-59` and `swresample-5` DLLs), downloaded during setup into `tools/ffmpeg_bin/` for the game's videos and audio (the H.264, MPEG-2 video and AC-3 decoders): LGPL-3.0-or-later (`tools/ffmpeg_bin/LICENSE.txt`; `tools/ffmpeg_bin/SOURCE.txt` says where it came from and where its source is). It is loaded at run time and is not part of this repository. The FFmpeg headers in `ffmpeg/include/` are LGPL-2.1-or-later (see each file).
- RPCS3's `key_vault.cpp`, downloaded during setup and used only to decrypt your own copy.
- The port's own code: MIT, see `LICENSE`.

## Support

This port is free and always will be: no paid builds, no early access and no perks. It is a fan project made in my spare time.
If you enjoy it and feel like buying me a coffee, it's genuinely appreciated and keeps the late-night debugging going ☕
[buymeacoffee.com/damiro98](https://buymeacoffee.com/damiro98)

A tip supports my own time and tools, such as [shaderscan](https://github.com/miroslavdanutalexandru-alt/shaderscan). It is not a payment for the game or this port, and nothing is unlocked by it. You still need your own copy of the game.
The projects in the credits above, ps3recomp and RPCS3 especially, deserve the support just as much.

*Resistance 2* is © Sony Interactive Entertainment, developed by Insomniac Games. This is an unofficial fan project, not affiliated with or endorsed by Sony or Insomniac. Please own the game you play.
