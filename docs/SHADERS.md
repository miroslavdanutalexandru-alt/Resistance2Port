# Shaders: the shared shader list and shaderscan

## In plain words

A *shader* is a small program the graphics card runs to draw things. The first time the game needs one, it has to be
compiled for your card, and that can cause a short stutter ("shader-compile stutter"). The port works hard to do
all of this **before** you play, so levels run smoothly from the first visit:

1. **shaderscan** (a separate free tool, downloaded by Setup) reads **your own game files** and pulls out every
   shader the game has. The launcher runs it once before the first Play (you see a progress panel; you can skip it).
2. **Compile shaders before playing** (launcher, on by default) then builds all of those shaders behind a
   *Compiling shaders N / M* panel when the game starts. After a driver update this takes a minute or two; later
   starts take a few seconds.
3. **The shared shader list** (`tools\pipeline_seed.bin`, new in 0.4.0-beta) covers the rest. Some shader
   combinations only appear while you play (a certain effect in a certain place). Testers played through the game
   and recorded those combinations; the list now holds about 1,960 of them, from every chapter that has been
   played so far (including a full shaderscan run over all 549 of the game's shaders). They are built together with
   the others at start-up, so a first visit to a new area doesn't hitch.

**No game data is shared.** The list holds only identifiers and settings (which shaders go together and how they
are drawn), never the shaders themselves. The shaders always come from your own game files, through shaderscan.
If a shader isn't on your PC, that entry is simply skipped.

## How you can help: send in your shader list

If you play areas that still stutter the first time, you can help make the list better for everyone:

1. Play as usual (later chapters help most).
2. In the launcher, open **Saves & tools** and click **Export discovered shader pipelines**. It writes
   `shadercache\my_pipeline_seed.bin` in the port folder (no shader code, no game data).
3. Send that file in with a GitHub issue (see [REPORTING.md](REPORTING.md)). Nothing is ever uploaded automatically.

Testers can also turn on *Advanced > Testing (new fixes) > Record shaders built during play (for the shared list)*,
which writes `shadercache\recorded_pipelines.txt` with only the pipelines a new player would still be missing.

## Where things are

| What | Where |
|---|---|
| Shared shader list (ships with the port) | `tools\pipeline_seed.bin` |
| Launcher option | *Performance > Shader cache > Shared shader list (preload shaders other players recorded)*, on by default |
| Export your discovered pipelines | launcher *Saves & tools > Export discovered shader pipelines* (runs `scripts\export_pipeline_seed.ps1`) |
| Merge recordings into the list (maintainers) | `scripts\make_shader_seed.ps1`, `scripts\export_pipeline_seed.ps1 -Merge` / `-ScanManifest` |
| shaderscan download and version check | `tools\get_shaderscan.ps1`, pinned version and SHA-256 in `tools\shaderscan.version` |
| shaderscan itself | its own repository: [github.com/miroslavdanutalexandru-alt/shaderscan](https://github.com/miroslavdanutalexandru-alt/shaderscan) (GPL-2.0); notes in `ps3recomp\docs\SHADERSCAN.md` |
| Your shader cache | `shadercache\rpcs3\` (the launcher's *Rebuild shader cache* button clears the driver part) |

## Full reference

The rest of this page is the detailed reference that used to be in the README.

## Shader precompile and rebuilding the shader cache

Shader caches are never shipped with the port: they are built on your PC, from the shaders your game uses, the first time each one is seen. Launcher, Performance page, **SHADER CACHE**:

- **Compile shaders before playing** (default On, `PORT_SHADER_PRELOAD=1`, which means `R2_PRELOAD_BOOT=-1`; an explicit `R2_PRELOAD_BOOT` still wins): at start-up the Compatible renderer builds every pipeline in its disk cache before the game gets its first frame (the game's RSX context waits for it), so nothing seen before compiles during play. Progress: a centred **Compiling shaders N / M** panel with a progress bar, drawn into the game image (`R2_PRELOAD_OSD=0` uses a separate window, not shown over exclusive fullscreen) and log lines `[r2rsx] shader preload: compiling every cached pipeline before the game starts on N threads`, `compiling n/N pipelines`, then `done, every cached pipeline is ready`. A few seconds with a warm driver cache, a minute or two after a driver update or a rebuild. Off (`PORT_SHADER_PRELOAD=0`): nothing is built at start-up, in the background or replayed from the Fossilize database; each pipeline is built when the game first draws with it (can hitch briefly; log `[r2rsx] shader preload: off`). Pipeline creation is SEH-guarded everywhere (boot and background preload, Fossilize replay, render and compiler threads; `PORT_PRELOAD_SEH=0` disables): a driver fault skips that pipeline and its draw, stops the preload and replay, and the preload pipeline is quarantined. On AMD GPUs pipelines are created one at a time (`PORT_PIPE_SERIAL`, default 1 on AMD, 0 elsewhere). The launcher's **Compile shaders before playing** sets `PORT_SHADER_PRELOAD` (the same switch in all three Resistance ports, default on; `off`/`0`/`false`/`no` turns it off). Every start logs `[shaders] loaded N cached pipelines in X ms (...)` once the cached pipelines are built (with the option off, `0 ... (preload off, on demand)`). `PORT_SHADER_PRELOAD_BUDGET=<seconds>` (old name `R2_PRELOAD_BOOT_BUDGET`, used when the new one is unset or not a number; default 0 = no limit, negative counts as 0) stops the preload after that long, as if skipped.
- **Shader compile threads** (`R2_PRELOAD_BOOT_THREADS`, default Auto = every logical core but one, 1 to 64): the threads that build the pipelines before the game starts.
- **Shader interpreter while compiling** (`R2_SHADER_INTERP=1`, default Off): RPCS3's "Async with Shader Interpreter": a shader that isn't compiled yet is drawn by the interpreter instead of being skipped (no briefly invisible geometry on a cache miss; slower frames while it is active). **Not used on AMD GPUs** (RPCS3 #20025 / #16587: the interpreter and its shader preload hang or crash AMD drivers): on a PCI vendor 0x1002 GPU this setting, `R2_SHADER_MODE=interp` and `R2_SHADER_MODE=interpreter` fall back to the asynchronous / synchronous recompiler, logged as `[r2rsx] shaders: AMD GPU ...: shader interpreter disabled`. `RSX_AMD_SHADER_INTERP=1` (old name `R2_AMD_SHADER_INTERP`) keeps the interpreter on AMD.
- **Renderer helper threads** (Performance > Processor, `RSX_HELPER_THREADS`, default On; `0` = Off): the Vulkan command recording thread (`RSX_RECORD_THREAD`), the two-stage per-draw split (`RSX_PIPE_SPLIT`) and the transform-constant fill worker (`RSX_SPLIT2`), all on since 0.3.2 (WAT3, issue #27 water slowdown: water areas draw the level twice, 3000-4300 draws a frame, and the graphics thread spent ~4-5 ms a frame writing Vulkan commands). Each of the three variables still wins when set by hand. Their periodic `[rec]` / `[split2]` lines are off unless `RSX_RECORD_STATS=1` / `RSX_SPLIT2_STATS=1`.
- **Rebuild shader cache** (button, asks first; refused while `Resistance2.exe` is running) deletes the compiled, driver-specific part and keeps the list of shaders and pipelines to build, so the next start with Compile shaders before playing on rebuilds all of them. Deleted, from `shadercache\` and from its backup in `%LOCALAPPDATA%\Resistance2Port\shadercache` (`run.bat` restores missing files from there):
  - `rpcs3\shaders_cache\vk_pipeline_cache.bin` (and `.bin.tmp`): the Vulkan driver's pipeline cache (driver blobs; saved with a size + checksum trailer, and a file that is damaged, too large or from another GPU is ignored at start-up: `[r2rsx] vk pipeline cache: ... is <why>, starting empty`)
  - `rpcs3\shaders_cache\r2_gpu_stamp.txt`: the GPU and driver that cache was built for
  - `rpcs3\shaders_cache\shaderscan.stamp`: makes the launcher run shaderscan again on the next Play (see below)
  - `rpcs3\shaders_cache\r2_pipelines.foz`, `r3_pipelines.foz`: Fossilize databases (`R2_FOSSILIZE`)
  - `vk_pipeline_cache.bin`: the native renderer's Vulkan pipeline cache

  Kept: `rpcs3\shaders_cache\pipelines\vulkan\...\*.bin` and `raw\*.vp` / `*.fp` (RPCS3's pipeline list and shader programs: what gets rebuilt) and the native renderer's `vk_pipeline_variants.bin`, `rsx_engine_programs.bin` and `pipelines_*.db` lists.
- **GPU or driver change:** `r2_gpu_stamp.txt` records vendor, device, driver version, pipeline cache UUID and GPU name when the driver cache is saved. When they differ at start-up the log says `[r2rsx] vk pipeline cache: GPU or driver changed since the cache was built (was: ..., now: ...)`, the old `vk_pipeline_cache.bin` is deleted and every pipeline is rebuilt from the kept list (before play with the option on).
- **Offline shader scan:** [shaderscan](https://github.com/miroslavdanutalexandru-alt/shaderscan) (GPL-2.0, its own repository) is downloaded by Setup / `build.bat` into `tools\shaderscan.exe`: `tools\get_shaderscan.ps1` fetches the release pinned in `tools\shaderscan.version` and checks its SHA-256 (offline: skipped; set `SHADERSCAN_EXE=<path>` to use your own build). It is not part of the port's source or Setup, and the launcher works without it. When `shaderscan.exe` is next to `Launcher.exe` (or in `tools\`), Play first runs `shaderscan --check --out shadercache\rpcs3\shaders_cache`; if that says the cache isn't seeded (first launch, a new shaderscan version, or after Rebuild shader cache), it runs `shaderscan --game <folder> --out ... --progress`, which extracts every RSX shader from your game files into the cache so Compile shaders before playing covers the whole game without a playthrough. The launcher shows a progress panel (Esc or **Skip for now** stops it; the game starts either way) and logs the tool's output to `logs\shaderscan.log`. It runs at most once per launcher session.
- **Shared shader list (pipeline seed):** `tools\pipeline_seed.bin` lists the shader pipelines the game only creates in play, recorded by testers in every chapter (shader hashes and render state, no shader code and no game data). At start-up they join *Compile shaders before playing* in memory (nothing is copied into `shadercache`), so a first visit to an area neither hitches nor skips draws while they compile. Their shaders come from your own game files through shaderscan; an entry whose shaders are not there is skipped. Launcher *Performance › Shader cache › Shared shader list (preload shaders other players recorded)*, `PORT_SHADER_SEED=0` turns it off (on by default when the file exists; `PORT_SHADER_SEED_FILE=<path>` uses another file). `logs\run.log` shows `[shaders] shared list: N pipelines ...`.
- **Recording the shared list:** Launcher *Advanced › Testing (new fixes) › Record shaders built during play (for the shared list)* (`PORT_SHADER_RECORD=1`, off by default). Every pipeline the game uses in play that a new player's preload would not have (not made by shaderscan, not in the shared list) is appended once to `shadercache\recorded_pipelines.txt`: name, level, flags (`P` built in this session / `C` from this PC's cache; `S` = both shaders come from shaderscan, so it can be rebuilt from the identifiers alone on any PC) and the record as hex (no shader code). `logs\run.log` gets one `[shaders] record: level <name>: N new pipelines ...` line per level. `powershell -NoProfile -File scripts\make_shader_seed.ps1 -Recorded <files or folders>` merges recordings (deduplicated) into `tools\pipeline_seed.bin` and reports per-level counts and how many are rebuildable (`-Cache <shaders_cache>` re-checks against a shaderscan manifest, `-All` also takes the others, `-WhatIf` only reports). `scripts\export_pipeline_seed.ps1 -Merge` still adds a whole cache.
