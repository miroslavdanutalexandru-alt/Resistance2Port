# Changelog

Short, plain-language list of what changed in each release. The long, technical notes are in
[RELEASE_HISTORY.md](RELEASE_HISTORY.md); every switch is explained in [SETTINGS.md](SETTINGS.md).

## Next release
- R2: faster frames where water is on screen (Bay Area, Chicxulub). Each frame the game sends a batch of small SPU jobs to three job lists and waits for all of them at the end of the frame; a list finishes in order, and the slow water jobs (~12 ms here) sit at the front of the third list, so a third of the small jobs held the frame up to ~8 ms while the other SPUs were idle. Those jobs now go to the other two lists (same jobs, same results). Bay Area cp17: 50.9 -> 58.7 fps (1% low 27.8 -> 32.1); Bayou unchanged. `R2_QJOB_LIST2=0` = old.
- R2: the water-grid SPU job's row fill (c91a 0x6220) now runs as native AVX2 code (byte-exact: in-game self-check 140/140). Part of the native water-grid switch (on by default). Small gain (under 0.3 ms per frame on that job).

- **Faster grid job (+1.7 fps in Bay Area)**: the native PC version of the grid-marking step (job c91a, 0x93B0) is now on by default after checking exact on every call in game. Bay Area checkpoint 17, 4 runs each: 51.2 -> 52.9 fps, job 5.85 -> 5.18 ms. `R2_NATIVE_JOBS_C91A=0` turns it off.
- **Water job complex multiply on PC**: the water job's per-frame complex multiply (0x75C0) now also runs as AVX2 code, checked exact on ~55,000 calls. Water job ~0.2 ms shorter at Bay Area checkpoint 17 (5 runs each); fps change within noise. Part of `R2_NATIVE_JOBS_WATER`.
- **Faster water simulation (+3 fps in Bay Area)**: the water job's FFT stages (the SPU job the frame waits on longest) now run as AVX2 code on PC, generated from the same lifted code as the ocean job's and checked byte-exact on every call of a test run (~70,000 calls, no difference). 1080p, no upscaler, 3 runs each: Bay Area checkpoint 17 48.0 → 51.1 fps (1% low 29 → 33), water job 8.8 → 7.4 ms. Always on (part of `R2_NATIVE_JOBS` / `R2_NATIVE_JOBS_WATER`).
- **Faster geometry jobs (+1 to +4 fps in busy fights)**: the PC versions of the SPU vertex transform and culling jobs skip their slow overflow-safe math unless a value actually overflows, and then redo just that group the safe way, so the result is bit-identical. Checked on ~600,000 jobs of each kind at Chicxulub with no difference. 1080p, no upscaler, 3 runs each: Bay Area checkpoint 17 45.4 â†’ 48.0 fps (1% low 20 â†’ 30), Scotia 23 48.4 â†’ 49.7, Chicxulub 29 55.5 â†’ 59.2. Always on (part of `R2_NATIVE_JOBS`).
- **Custom difficulty: enemy damage** (new, opt-in): launcher Advanced â€º Gameplay â€º *Enemy damage* (`R2_DIFF_DAMAGE`) multiplies the damage you take (x0.5 to x3) on top of the in-game difficulty.
- **Fix: Adaptive difficulty Off** (`PORT_DYNDIFF=0`) did nothing: it wrote to memory addresses from an older build. It now pins the game's damage scalar to the chosen difficulty's base (struct 0x00DF7F88, read the way the game's own reset at 0x002BE8EC does).
- **Test switch for black flashes on AMD GPUs** *(opt-in, `RSX_FP_SAFE=1`)*: 32-bit shader math and NaN / infinity clean-up of shader constants on every GPU, not only NVIDIA. Same frame rate on NVIDIA.
- **Longer-lasting bullet holes and scorch marks** *(opt-in, `R2_DECALS=2..8`, launcher: Graphics â€º PC remaster â€º Longer-lasting bullet holes)*: the game keeps at most 512 marks and each one fades after about 80 s. With x4 it keeps 2048 for about 5 minutes. Measured at Twin Falls (holding fire for 30 s): the marks were all gone after ~130 s before, and all still there at 150 s with x4. Same frame rate (60 fps at 1080p).

- **Free camera in photo mode** *(opt-in, `R2_FREECAM`, launcher: Photo mode free camera)*: press F7 and fly the camera around the frozen scene (WASD, Q / E, right mouse button + mouse or arrow keys to look, Shift fast, Ctrl slow), then F12 for the screenshot. The game's own camera is moved, so the world is culled, lit and detailed for the new view. Same as Resistance 3.
- **Discord status: every campaign level has its place name** *(opt-in, `R2_DISCORD`)*: Orick, Bryce Canyon, the return to Holar and Cocodrie (Bayou) now show the name from the game's own chapter title card instead of the level folder name.
- **Fewer shader stutters with "Faster start: recent shaders first"** (`R2_PIPE_RECENT`): the list of recently used shaders was saved every 30 s, and the game ends without a final save, so shaders first used in the last half minute of a session were forgotten and froze the picture again at the next start. It is now saved within 3 s (same fix as Resistance 3, where it cut 15 freezes to 1).
- Vertex data the renderer already copied earlier in the frame is reused when its bytes are unchanged (shared with Resistance 3, where it gives about +2% in Haven; within noise in Resistance 2's heaviest spots). Same picture. `RSX_VTX_REUSE=0` = old.
- **Benchmark shows the real frame rate**: *Run benchmark* timed the renderer internally while it measured, which slowed busy scenes down by up to a fifth (Resistance 3 New York at 1080p: 40 instead of 49 fps). It no longer does; the game itself was never affected. `R2_BENCH_PROF=1` = old.
- **No more weapon ghosting when turning (DLSS / FSR / XeSS and Frame Generation)**: the gun in your hands was given the world's camera motion, so every turn smeared it. It now counts as moving with the camera (as in Resistance 3); `R2_DLSS_WEAPON_MV=0` = old.
- **Slightly less graphics-card work for the post-AA passes**: two full-screen copies fewer per frame and a faster stabiliser pass (same picture; the big gain is at 4K in Resistance 3, at R2's default resolution it is small). `RSX_AA_POST_FUSE=0` / `RSX_AA_PSTAB_TILE=0` = old.
- **Less renderer CPU time when the graphics card runs behind (e.g. 4K output)**: with more than 1792 visibility checks waiting for their results, the renderer sent the command buffer to the card after every new check (R3 New York Terraformer at 4K: about 180 extra sends per frame). It now sends once per 64 new checks; same results. The R2 test spots stay under that limit (Bayou 1080p: 962 checks per frame, no change). `RSX_ZCULL_DEPTH_BATCH=0` = old.
- **Launcher responds faster (hovering and scrolling the settings pages)**: every repaint took 20-55 ms, most of it in copying the finished picture to the window with GDI+; long pages like Advanced and Saves & tools felt sluggish. The picture is now drawn into a Windows bitmap and copied with BitBlt: 5-7 ms per repaint, same picture. `LAUNCHER_FAST_PAINT=0` = old copy.
- **Higher frame rate in the heaviest spots**: when the PC could not hold even the 30 fps lock (about 30 fps of work), many frames missed it and waited for the next refresh, so the game ran at 24. The lock now steps aside there and comes back when there is room again. Chicxulub cp29 at 1080p: 24 -> 33 fps, 1% low better too. `R2_PACE_LOCK_HOLD=0` = old.
- **Higher frame rate where the PC is just under 60 (steady frame pacing)**: the 30 fps lock kicked in after 3 slow frames in 16 and only went back to 60 after 2 s in which *every* frame had room to spare, so a PC doing 50-59 fps sat at a flat 30. It now locks only when the average is under 45 fps and goes back when the 2 s average is above about 51. 1080p test spots that read 30 (Scotia ship, Chicago, Iceland): now 48-60. `R2_PACE_LOCK_AVG=0` = old rule.
- AI world textures: `HDUIPack.exe --world [--level <name>]` upscales every level texture straight from the game files into `textures_hd\world\` (no playing needed; about 8 min and 3 GB per level on a modern GPU with `--model fast`). Turn on HD texture pack to use them.
- **Updates and rebuilds show a progress window instead of a console window** (Resistance3Port#54): *Update now* / Auto-install and the rebuild after a RecompLauncher update now run hidden behind one small window with a progress bar, the current step and the time left (download, install, then the build's own estimate). If something fails it says why, with *Open log*. `PORT_UPDATE_CONSOLE=1` = the old console window.
- **Build no longer stops with "\Microsoft was unexpected at this time."** (issue #57 in the R1 repo): a folder in the Windows PATH written with quotes around it (e.g. `"C:\Program Files (x86)\..."`) broke the build-tools setup before anything compiled. The quotes are now removed for the build (Windows doesn't need them).
- **Updates through RecompLauncher now rebuild the game**: RecompLauncher installs the new files but only runs Setup on the first install, so after an update the old build kept running (e.g. 5.1 / 7.1 audio missing). Playing from RecompLauncher now checks the build against the version and, when they differ, builds the update first in a window (a few minutes, once per update; log: `logs\setup_script.log`).
- **Fewer motion holes on characters' boots and hands (Frame Generation)**: a re-skinned mesh whose vertex count changed between frames got only camera motion (small blue patches in the motion view, slight FG smearing on feet). When it stays in the same buffer, last frame's vertices are now read at the right offset; `RSX_DLSS_OBJMV_DEFORM_SUBRANGE=0` turns it off.
- **Less Frame Generation ghosting on animated characters**: characters and cloth the game re-skins every frame could be matched with another mesh's previous frame and got only camera motion, so FG smeared them (e.g. the soldiers in the Iceland VTOL). They now find their own previous frame (by matching vertex positions when several fit), and meshes that were paired with a look-alike now get their own motion; `RSX_DLSS_OBJMV_DEFORM_REPAIR=0` = old.
- **Less Frame Generation smearing on fast characters**: the game draws some soldiers several times per frame with almost identical bones; the motion check saw these copies as "different characters" and dropped the motion, so fast characters (e.g. on the Iceland VTOL) smeared. Near-identical copies now count as the same character; `RSX_DLSS_OBJMV_DUP_EPS=0` = old.
- **Dynamic resolution stays down on loading screens and menus**: the light loading and menu frames made it step back up to full resolution, then drop again as soon as play resumed (hitches and slow-motion feel). Only in-game frames count now; `RSX_DYN_RES_SCENE_ONLY=0` = old.

## 0.4.3-beta

AMD crash fix, no more Badlands freezes, wider-FOV camera fix and a steadier shader compile.

- **The shared shader list is always used**: the option to turn it off is gone from the launcher, and an Off saved by an older version no longer counts. The list only holds shader identifiers; the shaders are built from your own game files.
- **AMD crash fix (#44)**: on AMD cards the game could crash in the graphics driver (`amdvlk64.dll`) in Twin Falls, right after an autosave or a trophy. The crash was a visibility-check reset sent to the driver without its query pool. Such commands are now dropped (and logged once as `[rec] ... null query pool`) instead of reaching the driver. `RSX_QUERY_NULL_GUARD=0` = old.
- **No more multi-second freezes in Badlands**: a number the game had just written into a used-up graphics command block (the value 1) was taken for an instruction to jump to the start of graphics memory, so the graphics thread replayed old commands, the game waited for it (`GPU sit and spin timeout`) and the screen froze for 1-5 s. That value is now ignored and the right return is taken. Badlands benchmark: 0 errors in 4 runs (before: 21 per run), 62-72 fps instead of 23-65. `R2_FIFO_RELINK_LOW=0` = old.
- **Testing: skipping a movie with developer fast boot no longer opens the pause menu** (developer option): the skip press could still be held when the movie ended, so the first gameplay frame saw Start and paused. Start is now held released for 300 ms after a skipped movie (`PORT_SKIP_END_CLEAR=0` = old).
- **Skipping the start-up shader compile no longer makes the game stutter, and a stray click no longer skips it**: a player's compile was skipped by a click half a second after the screen appeared (a double-clicked Play button or the click that focuses the window), and every shader not built yet was then built the moment it was first needed (~260 stalls up to 1.3 s on an RX 7900 XTX). Clicks and keys now count only after the screen has been up 2 s, the click that brings the window to the front doesn't count, and after a skip the rest are built on background threads while you play, as the screen says (`PORT_SPLASH_SKIP_GUARD_MS=0` / `PORT_PRELOAD_SKIP_BG=0` = old).
- **Wider FOV: no more grey/white holes in scripted camera shots (#34)**: in some scripted moments the game tilts and rolls the camera over places the level only builds for that framing (Chicago: the Leviathan grab at the skyscraper edge), and with a wider FOV the empty space next to it showed as grey/white wedges. While the camera is rolled like that (the player camera never rolls) the FOV now fades back to the game's own for the shot and returns to yours when it ends. `R2_FOV_SCRIPTED_ORIG=0` = old.

## 0.4.2-beta

Visual fixes for the Chicago Leviathan fight and firing glow, faster DLSS Frame Generation, fewer shader stutters, and new launcher extras.

- **Fewer false antivirus alarms**: the small helper that fixes files dated in the future before a build (zip time zones) was a PowerShell script, and Kaspersky's heuristics took it for a malware trick (it changes file times), which also flagged the release zip on VirusTotal and in RecompLauncher. It is now a CMake script (`tools\fix_timestamps.cmake`) doing exactly the same.
- **Skipping the shader preload no longer looks frozen**: a click / Esc / Space on the shader screen stopped compiling but not the loading step before it, so the screen stood still for ~18 s while the rest of the cache loaded. The skip now stops loading too and the game goes on in under a second; skipped shaders build on demand in play, as before. `R2_PRELOAD_SKIP_LOAD=0` = old.
- **Testing: start any level or checkpoint straight from boot** (developer option, off by default): `tools\fastboot.ps1 -Level chicago` or `-Level chicxulub -Checkpoint cp_boss_catwalks1` now skips the auto-save notice, epilepsy warning, title and menus and puts you in the level about 24 s after launch (before: about 75 s through the menus), so reported spots can be checked without playing up to them. `-Menus` = old menu route. Details in TECHNICAL.md.
- **Accurate SPU maths costs less (from the Resistance 1 port, #53)**: the *SPU extended-range floats* fix took its slow, exact path whenever a value was the largest normal float, which games use as a "very far away" value; in Resistance 1 that was ~14% of every SPU thread. Now only real extended-range values and overflows take it, with bit-for-bit identical results (checked on 27 million edge cases). `PS3_SPU_ACCURATE_XFLOAT=0` = clamp, as before.
- **No more purple band across the screen when firing (#41)**: at higher resolution scales the glow effect sometimes mixed in a stale copy of an older, overlapping glow buffer, which showed as a purple/rainbow band over the middle of the screen for a few frames, most often right after a muzzle flash. The newer buffer now always wins: in a 10-minute sniper test at 1440p + DLSS the band went from 3 times in 2 minutes to 0 (`R2_RT_STALE_DROP=0` = old).
- **The Chicago Leviathan no longer vanishes for single frames (#34)**: when the GPU fell behind (high resolution scale, or anti-aliasing off), the game sometimes got no visibility answer for the Leviathan and skipped drawing it for a frame, which looked like flicker. It is now drawn on those frames (`R2_OCC_LATE_OBJPOINT=0` = old).
- **No more neon-green floor grates when the screen shakes or lights flash (Chicago Leviathan fight)**: a depth nudge for alpha-tested quads, carried over from the Resistance 3 port, made the grates' colour pass fail its depth test whenever the game drew it without alpha test (muzzle flashes, Leviathan hits), so the green normal buffer showed for 1-2 s. R2 doesn't need that nudge, so it is now off: green frames in a 60 s test went from ~200 to 0. `RSX_DECAL_ZBIAS=96` = old.
- **DLSS Frame Generation runs faster and doubles less**: DLSS-G used to hold the game's only graphics queue while it paced its frames, so the next frame waited. In heavy scenes the real frame rate fell to ~22 fps (now ~28 on an RTX 5070 in Iceland), and frame generation reset about 2.4x as often while turning, which showed as doubled / ghosted frames. It now presents on its own queue (`R2_DLSS_FG_PRESENT_QUEUE=0` = old).
- **Dynamic resolution in the launcher (experimental, off by default; from Resistance 3)**: Graphics â€º Resolution â€º *Dynamic resolution* lowers the render resolution in heavy scenes to hold your *Frame rate* setting and raises it again when the GPU has room; *Dynamic resolution: lowest* sets how far (50 / 67 / 75% of your render resolution). Effects (smoke, glow, post-processing) are lowered first, in two steps, before the scene resolution drops, and the frames right after a switch are not shown, so no garbled frame appears. It aims for at most your screen's refresh rate and at most 72 fps, so a high or uncapped *Frame rate* no longer drags the picture down to the floor at 80+ fps, and a loading stall never counts as a heavy scene.
- **Taskbar progress**: while the launcher builds shaders or the HD UI pack, its taskbar button shows the progress too, so you can see it from another window.
- **Bug reports include launcher settings**: the "Make bug report" zip now also has settings.ini, so I can see every launcher option you picked.
- **Fewer shader stutters (thanks Haldrey2000, #43)**: the shared shader list that ships with the port grew from 1967 to 2389 pipelines with a full-playthrough seed, so more effects are built before you meet them.
- **Sound fades when you alt-tab**: when the game mutes in the background it now fades out and back in over 150 ms instead of cutting (`PORT_AUDIO_FADE=0` = old).
- **Soften high sounds (accessibility, off by default)**: Audio â€º PC remaster â€º *Soften high sounds* gently cuts sharp high sounds (above 8 kHz or 5 kHz) for tinnitus or sensitive hearing.
- **Settings share code** (launcher, Extras page): *Copy settings code* puts every option you changed on the clipboard as one line of text, to post for others or use on another PC; *Paste settings code* applies one (only the options in the code change, `settings.ini` is backed up first). Your monitor, language, save and game folders are never included.
- **Add to Steam** (launcher, Extras page): adds the game to your Steam library as a non-Steam game, with the game's own PS3 artwork as the library picture and background, so it starts from Steam, Big Picture or Steam Input. Close Steam first; Steam's list is backed up (`shortcuts.vdf.bak_port`) and is left alone if it can't be read. Windows only (on Linux / Steam Deck add it by hand, see INSTALL).

## 0.4.1-beta

A small hotfix and extras update.

- **Compendium**: Setup now builds a local page of the game's weapons, enemies and intel (text, pictures and stats) from *your own* game files. Open it from the launcher's new **Extras** page. Nothing from the game is shipped or downloaded.
- **Better mouse (thanks guitaripod and 3941701)**: mice that send absolute positions now work; left click chooses, right click goes back and the wheel scrolls in the menus; new *Aiming sensitivity* and *Zoom slowdown* sliders replace the old ADS preset.
- **Clearer Setup**: the first-install time estimate now depends on your CPU, and Setup prints it at the start.
- **Fewer antivirus false alarms**: developer-only scripts are no longer in the player zip, and the launcher and installer now carry proper version information.

## 0.4.0-beta

The biggest update so far: about 540 changes since 0.3.2-beta. Please report anything that looks wrong
([REPORTING.md](REPORTING.md)).

### Highlights

- **Faster in heavy areas.** Iceland no longer loses about 13 ms per frame to a slow image copy, and the Bay Area
  grass went from about 21-24 fps to 30-39 fps on my PC.
- **Fewer shader stutters on a first visit.** A shared shader list, recorded by testers across the game, is now
  built at start-up together with your own shaders. You can export yours and send it in.
- **Water looks right.** A new water shader, and the tiles, spikes, needles and streaks on the ocean and ponds are
  fixed. The underwater light pattern (caustics) no longer flickers with DLSS.
- **Dark characters fixed.** Soldiers, squad mates and Dr. Malikov's uniform are no longer nearly black.
- **Smoother Frame Generation.** Less ghosting on the weapon, characters and enemies, no characters vanishing after
  a checkpoint, and a tip when the real frame rate is too low for it.
- **New PC remaster options, all off by default:** HD texture-pack support (for modder-made packs; none included yet), motion blur, colour grading (LUTs), headphone
  3D audio, full dynamic range, Sixaxis motion and DualSense adaptive triggers, with an in-game menu and an
  *Original PS3 look* switch.
- **Fewer crashes and freezes**, including a permanent freeze with some renderer settings and a crash on graphics
  cards with little video memory.
- **Holar Tower fixed:** the "back to the elevator" objective now shows after the Titan (#36).
- **Automatic updates are now on by default**, and the launcher has a **new look**: a Home page with a big Play
  button, without the debug and test options.

### Performance

- Iceland: much faster, because images are no longer copied back from the graphics card for every small effect.
- Bay Area grass and other busy scenes: faster thanks to less waiting between the game and the graphics thread.
- Ocean water is 3-4 times faster to calculate (the wave maths runs as native PC code).
- Less work per draw for the graphics driver and the render thread (many small savings that add up).
- Shorter waits for visibility checks in heavy levels like Iceland and Chicago.
- Better helper-thread priorities, and less wasted spinning on 4-core CPUs.
- *Steady frame pacing*: when the PC can't hold 60 fps, the game settles at an even 30 instead of jumping around.
- NVIDIA Reflex no longer waits twice per frame, so the frame rate with Reflex or Frame Generation is higher.
- Fewer hitches when video memory is full (render targets get priority).
- Laptops with two graphics chips now start the game on the faster (dedicated) one.
- Faster level starts and fewer rare hangs, from fixes in the ps3recomp runtime.
- On 4-core CPUs the detail governor now keeps the game's original behaviour by default.

### Graphics & DLSS / FSR

- Water caustics (the moving light pattern under water) no longer flicker with DLSS.
- New water shader for ponds, rivers and The Bay, with clearer, more natural water.
- Fixed tiles, spikes, needles and streaks on the ocean and the Iceland ponds.
- Fixed the "VHS tracking" glitch in the Bay Area helicopter scene with DLSS / FSR / XeSS.
- Frame Generation: less ghosting on the first-person weapon, characters, backpacks and enemies of the same type.
- Frame Generation: far-away characters no longer vanish right after a checkpoint loads.
- Frame Generation: a short tip appears when the real frame rate is too low (under about 45 fps) for it to look good.
- Frame Generation turns itself off briefly while the window or display is rebuilt, avoiding glitches.
- The F3 overlay shows Reflex latency.
- The renderer now uses RPCS3's most accurate graphics settings by default (you can turn single ones off).
- Several fixes taken from newer RPCS3 versions.
- Ultrawide and wide field-of-view settings keep the normal detail distances.

### Fixes

**Visual**

- Soldiers, squad mates and their clothes are no longer nearly black in sunlight (The Bay).
- Dr. Malikov's uniform is no longer black (The Bay, Badlands, Iceland).
- Fewer distant objects popping in during the Bay intro.
- Smaller lights (for example the Bay prison lamps) no longer switch off and on at 30 fps.
- Textures no longer flicker for a single frame.
- Lights on the Chicago Leviathan no longer blink (possible fix, #34).
- A squad mate no longer disappears for 2-3 frames when pressed against a wall (#28).

**Crashes and freezes**

- Fixed a permanent freeze with *Multithreaded RSX* and *Host GPU Labels*.
- Fixed a crash on graphics cards with little video memory.
- Fixed rare hangs around level changes.
- The crash reporter catches more kinds of crashes.
- The game's own program code is now protected from accidental writes.
- More PS3-exact CPU maths, which removes some rare wrong results.

**Gameplay**

- Holar Tower: the "back to the elevator" objective now shows after the Titan on the node elevator (#36).
- Elevator bounce and 60 / 30 fps flipping on 60 Hz screens fixed (#34).
- Keyboard: with "separate crouch" in the game's controls, Ctrl / C now crouches instead of sprinting.

### Remaster options (all optional, off by default)

- **HD texture-pack support:** loads modder-made textures from a `textures_hd` folder, in the background (no pack is included yet).
- **Motion blur** (needs DLSS, DLAA or FSR).
- **Colour grading:** pick a colour look (LUT) from the `luts` folder, with a strength slider.
- **Headphone 3D audio** through Windows Sonic, Dolby Atmos or DTS.
- **Full dynamic range** audio (no extra loudness limiting).
- **Sixaxis motion:** tilt and shake prompts work with a motion controller.
- **DualSense adaptive triggers.**
- **Handheld 800p preset** for the Steam Deck and other handheld PCs.
- **FSR: steadier smoke and sparks.**
- **Water reflections** (experimental) and **soft shadows** (experimental).
- **Benchmark runs** are saved in their own folder, with a script to compare two runs.
- **F10 remaster menu** in game, with an *Original PS3 look* switch that turns them all off at once.
- **Unlock all extras** (cheat).

### Controls & audio

- No more Windows Sticky Keys pop-up when you press Shift five times.
- A lone Alt press no longer opens the window menu.
- Minimizing the game pauses it, and restoring it is instant.
- No hitch when a Windows notification or overlay appears.
- DualSense / DSX controllers now work when the game is started from Steam.
- *Modern aiming* option for controllers.
- Key bindings changed in game (F9) no longer revert the next time you press Play (#28).
- Binding a key in game now moves it instead of leaving it on two actions.
- Player 2 on keyboard and mouse: mouse look fixed.
- The PC stays awake while you play (can be switched off).
- Movies play with their bass (subwoofer) channel on 5.1 / 7.1 (#12).
- Smoother audio limiter: no crackle on loud sounds (#12).

### Launcher & setup

- **Automatic updates are now on by default:** the launcher downloads a new version, rebuilds only what changed
  and keeps your settings, saves and game copy; if anything fails, the old files are put back. Set *Updates* to
  *Notify* (or *Off*) to be asked first.
- **New launcher look:** a Home page with a big Play button, without the debug and test options. Every new fix is
  on and every log is off; testers can still set any switch in a `user.bat` next to `run.bat` (see
  [SETTINGS.md](SETTINGS.md)).
- **Verify game files** button: checks your game copy and lists any damaged files (read-only).
- **Export discovered shader pipelines** button (see Shaders below).
- Fixed the Setup error *"Entry 'README.port.md' not uptodate"* during updates.
- Automatic checks on GitHub (release build, secret scan, dependency updates, game-file path check), thanks to
  undecuple (pull requests #22-#25).

### Shaders (shared shader list and shaderscan)

- **Shared shader list:** the port now ships `tools\pipeline_seed.bin`, a list of about 1,960 shader combinations
  that testers recorded while playing (Iceland, The Bay, Chicago, Scotia, Twin Falls, Chicxulub and more, plus a
  full scan of all 549 game shaders). They are built at start-up, so first visits stutter less. On by default.
- The list holds only identifiers, never game data: the shaders themselves come from your own game files.
- **Help improve it:** launcher *Saves & tools > Export discovered shader pipelines* writes
  `shadercache\my_pipeline_seed.bin`; send it in with an issue. Nothing is uploaded automatically.
- **shaderscan** (unchanged, v1.0.2) still prepares your shader cache from your game files before the first Play.
- Fewer shader freezes during play: identical shader setups are now shared, and the driver cache is saved while
  you play.
- More background work (effects, upscaler passes) is prepared before the first frame.
- Details: [SHADERS.md](SHADERS.md).

### For testers / technical

The switches behind the items above (see [SETTINGS.md](SETTINGS.md) and [RELEASE_HISTORY.md](RELEASE_HISTORY.md)):

- Performance: `R2_BLIT_FBO_BASE_MATCH`, `R2_PACE_LOCK`, `R2_NATIVE_JOBS` (ocean FFT), `RSX_CS_PREWARM`,
  `RSX_PASS_PREWARM`, `RSX_DLSS_OBJMV_CLEAR_BUDGET`, `RSX_LANE_STEAL`, `PORT_MAIN_PRIO`, `R2_GOVERNOR_MS`.
- Graphics: `R2_CAUSTIC_JITTER`, `R2_FOV_LOD_FIX`, `R2_ANISO_POINT`, `R2_WATER_SPIKE_NB`, `R2_VTX_CACHE_GUARD`,
  `FG_LOWBASE_NOTICE`, `R2_DLSS_FG_RECREATE_OFF`, `RSX_DLSS_OBJMV_PREWARM`.
- Remaster: `RSX_TEXTURES_HD`, `PORT_MBLUR`, `R2_LUT`, `R2_LUT_MIX`, `PORT_SPATIAL_AUDIO`, `PORT_AUDIO_FULL_RANGE`,
  `PAD_SIXAXIS`, `PAD_ADAPTIVE_TRIGGERS`, `RSX_FSR_FX_REACTIVE`, `R2_WATER_SSR`, `R2_SHADOW_PCF`, `PORT_CHEAT_UNLOCK`.
- Controls / window: `WIN_ACCESS_HOTKEYS_FIX`, `WIN_ALT_MENU_FIX`, `RSX_MIN_PAUSE`, `PORT_PAD_MODERN_AIM`,
  `R2_MOVIE_LFE`.
- Shaders: `PORT_SHADER_SEED`, `PORT_SHADER_SEED_FILE`, `PORT_SHADER_RECORD`, `R2_PIPE_DYN_STATE`, `R2_PIPE_RECENT`,
  `R2_PIPE_COLD_SKIP`; scripts `scripts\export_pipeline_seed.ps1`, `scripts\make_shader_seed.ps1`.
- CPU accuracy: `PS3_PPU_FMADDS_INTERP`, `PS3_PPU_VMX_NJ`, `R2_GUEST_TEXT_RO`.
- Tester diagnostics: `PORT_PERF_DIAG` (one switch for the performance logs).

## Older releases

0.3.2-beta, 0.3.1, 0.3.0, 0.2.x: see [RELEASE_HISTORY.md](RELEASE_HISTORY.md).
