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

## PC remaster ideas

All opt-in. Done: motion blur, colour grading, HD texture packs, headphone 3D audio, full dynamic range, Sixaxis motion, DualSense adaptive triggers, the handheld preset, **number keys pick weapons** and the **difficulty and place name of every campaign level in the Discord status** (new). Still open, each with the reason it is blocked: [REMASTER.md](REMASTER.md) (free-camera photo mode, contact shadows / fog / god rays, distant animation, subtitle box, reversed-Z, skin shading, longer-lasting casings, ray tracing, two-monitor split-screen).

## Features

- Ultrawide: keep the HUD and menus in a centred 16:9 area reliably (the view is already Hor+; the *Ultrawide HUD* option is experimental).
- Online play through community servers (re-psn / Horizon / PS Rewired). Online co-op with PS Rewired needs a build from the game's 1.60 update, which isn't supported yet.
- Possibly one launcher for all three Resistance ports.

## Ports in the series

- [Resistance: Fall of Man](https://github.com/miroslavdanutalexandru-alt/Resistance-Fall-of-Man-Recomp)
- Resistance 2 (this repository)
- Resistance 3