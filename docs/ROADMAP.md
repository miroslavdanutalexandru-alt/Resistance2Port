# Roadmap

What's planned after the 0.4.0-beta, roughly in priority order. Nothing here has a date; priorities depend on what testers report. The short version is the *Future plans* section of the [README](../README.md#future-plans).

## Stability

- Find and fix the remaining causes of the occasional freezes.
- Play the whole campaign through in one run, using testers' reports and logs.

## Visual quality

- Make ambient occlusion correct with DLSS, so it can be turned back on.
- Reduce DLSS shimmer on wire fences and foliage, and the trailing on blob shadows under moving pickups.
- Brighter bloom / lighting in some spots at 60 fps (cause not found yet).

## Performance

- Cheaper DLSS object motion vectors (about 3–4 fps in heavy fights).
- Split the renderer's command decoding and Vulkan recording across threads, the bigger fix for CPU-bound fights.
- A native renderer (in research, `R2_NATIVE`, off by default).

## PC remaster ideas (not done yet)

These need more research into how the game works before they can be built. All of them would be optional, like the remaster options already in the game.

- **Free-camera photo mode** (move the camera freely while paused; the current photo mode, F7, only pauses and hides the overlays). Needs the game's camera to be understood first.
- **Contact shadows** and **volumetric fog / god rays.** Both need the sun or light direction, which hasn't been found in the game's data yet.
- **Full-rate animation for far-away characters** (they animate at a lower rate at a distance; no switch for it has been found yet).
- **Subtitle background box** and **recolouring the game's own crosshair.**
- **Higher-precision depth** (32-bit / reversed-Z), to reduce flicker on far surfaces. Not safe yet.
- **Skin shading** (subsurface scattering) for characters.
- **More detail in trophies and Discord status** (difficulty, chapter), once the right values are confirmed.
- **Ray-traced shadows and reflections**: a large project (estimated 8-12 weeks).
- **Longer-lasting shell casings and decals.**
- **Two-monitor split-screen** with mixed keyboard / controller input.

Done: **Weapon hotkeys** — *Number keys pick weapons* (`PORT_WEAPON_KEYS=1`, off by default): keys 1 / 2 pick the two weapon slots (Resistance 2 has only two), through the game's own weapon swap. See [Controls](CONTROLS.md).

## Features

- Ultrawide: keep the HUD and menus in a centred 16:9 area reliably (the view is already Hor+; the *Ultrawide HUD* option is experimental).
- Online play through community servers (re-psn / Horizon / PS Rewired). Online co-op with PS Rewired needs a build from the game's 1.60 update, which isn't supported yet.
- Possibly one launcher for all three Resistance ports.

## Ports in the series

- [Resistance: Fall of Man](https://github.com/miroslavdanutalexandru-alt/Resistance-Fall-of-Man-Recomp)
- Resistance 2 (this repository)
- Resistance 3