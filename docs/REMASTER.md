# PC remaster options

The port plays like the PS3 game by default. The **PC remaster** options add things the PS3 version didn't have. Every one of them is **off by default**. You'll find them in the launcher under *Graphics / Controls / Audio › PC remaster*, and in game in the F9 menu (*More PC Options*). There, **Original PS3 look** turns them all off at once.

## Available now

| Option | Setting | What it does |
|---|---|---|
| Motion blur | `PORT_MBLUR` (25-100) | Blurs moving parts of the picture. Needs DLSS, DLAA, FSR 3.1 or XeSS anti-aliasing. |
| Colour grading (LUT) | LUT + strength | Grades the picture with a `.cube` file from the `luts` folder. |
| HD texture pack | `RSX_TEXTURES_HD` | Loads HD replacement textures from the `textures_hd` folder. |
| **Longer-lasting bullet holes** (new) | `R2_DECALS` | Bullet holes and scorch marks stay 2-8x longer (PS3: about 80 s) and 2-8x more of them are kept (PS3: 512). The pool only grows when the level has the memory to spare. |
| Handheld 800p preset | (launcher button) | Battery-friendly settings for handheld PCs. |
| Headphone 3D audio | `PORT_SPATIAL_AUDIO` | 3D sound on headphones through Windows Sonic, Dolby Atmos or DTS Headphone:X. |
| Full dynamic range | `PORT_AUDIO_FULL_RANGE` | Keeps loud and quiet sounds apart, so explosions don't pump. |
| Sixaxis motion | `PAD_SIXAXIS` | Uses the controller's motion sensors for the game's tilt / shake prompts. |
| DualSense adaptive triggers | `PAD_ADAPTIVE_TRIGGERS` | Trigger resistance when firing and aiming (PS5 controller). |
| **Number keys pick weapons** (new) | `PORT_WEAPON_KEYS` | Key 1 picks the first weapon slot, key 2 the second (Resistance 2 carries two weapons), through the game's own weapon swap. While it's on, whatever `controls.txt` puts on 1 and 2 is unused (by default 1 = grenade type), so give that a new key. See [CONTROLS.md](CONTROLS.md). |
| Discord status (now with difficulty) | `R2_DISCORD` | Shows the level and the campaign difficulty, e.g. "Chicxulub Crater, Mexico - Hard". Every campaign level shows its place name from the game's own chapter title cards (Holar, San Francisco, Orick, Bryce Canyon, Twin Falls, Chicago, Cocodrie, Chicxulub Crater); co-op and multiplayer maps show their folder name. |
| **Free camera in photo mode** (new) | `R2_FREECAM` | In photo mode (F7) the game freezes and the camera flies freely: WASD move, Q / E down / up, right mouse button + mouse (or arrow keys) look, Shift fast, Ctrl slow. The game's own camera is moved, so culling, level of detail and lighting follow it. Your gun stays where the player stands. |
| **Custom difficulty: enemy damage** (new) | `R2_DIFF_DAMAGE` | Advanced › Gameplay › *Enemy damage*: x0.5 to x3 of the damage you take, on any difficulty. |

## Looked at, not possible yet

These were researched in the game code. Each one is blocked for the reason given. If that changes, it will come back as an opt-in option.

| Idea | Why not yet |
|---|---|
| Longer-lasting shell casings | Casings come from a different pool that hasn't been found yet (bullet holes and scorch marks are done: `R2_DECALS`). |
| Subtitle background box, recolouring the game's own crosshair | The renderer sees the HUD as anonymous textured draws, so subtitles and the crosshair can't be told apart reliably. |
| Contact shadows, volumetric fog, god rays | They need the sun / main light direction, which hasn't been found in the game's data. |
| Full-rate animation for far-away characters | No switch for the distance slow-down has been found. |
| Higher-precision depth (32-bit / reversed-Z), skin shading | Both change how every surface is drawn and cause visible errors without the game's material data, so they're not safe. |
| Ray-traced shadows and reflections | A large project (estimated 8-12 weeks), not an option. |
| Two-monitor split-screen with mixed keyboard / controller | Needs a second full render of the game. |

See also [ROADMAP.md](ROADMAP.md).
