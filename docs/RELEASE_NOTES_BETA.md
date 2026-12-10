# Resistance 2 PC port: community beta release notes

**Version:** 0.4.0-beta (GitHub pre-release).

A native PC port of *Resistance 2* (PS3), made by static recompilation: the game's PowerPC and SPU code is translated
to C/C++ and built for Windows on your own PC. Graphics go through RPCS3's Vulkan renderer, with DLSS / FSR, 60 fps,
keyboard and mouse, and higher resolutions.

> **Before you start**
>
> - **You need your own copy of the game:** *Resistance 2*, EU disc (BCES00226), version 1.00, as a decrypted ISO or a
>   game folder. No game files and no prebuilt game are included. Setup builds the game on your PC from your copy.
> - **Updating from 0.3.x:** in the launcher click **Update now**, or run the new Setup over your old install
>   (same folder). Your settings, saves, key bindings and game copy are kept. From now on, updates install
>   automatically by default (set *Updates* to *Notify* or *Off* in the launcher to be asked first).
> - **The update takes a while:** this version changes the code generator, so Setup regenerates the game code
>   before building (roughly 10-25 minutes, then the build; more on slower PCs). A new install takes about
>   30-75 minutes. Install to a folder with no spaces in its path (default `C:\Games\Resistance2Port`).
> - **Frame Generation is experimental** and off by default. If you want the safe choice, use FSR 3.1 or DLSS
>   without Frame Generation.
> - **Every chapter has been played** on my PC (Ryzen 5 5600X, RTX 5070, Windows 11), but not the whole campaign in
>   one run yet. Please report problems ([REPORTING.md](REPORTING.md)).
> - Downloads: `Resistance2Port-Setup-0.4.0-beta.exe` (recommended), the Windows zip, the source zip, and
>   `SHA256SUMS.txt` to check them.

## Highlights

- **Faster in heavy areas.** Iceland no longer loses about 13 ms per frame to a slow image copy, and the Bay Area
  grass went from about 21-24 fps to 30-39 fps on my PC.
- **Fewer shader stutters on a first visit.** A shared shader list, recorded by testers across the game, is built at
  start-up together with your own shaders. You can export yours and send it in ([SHADERS.md](SHADERS.md)).
- **Water looks right.** A new water shader, the tiles, spikes and streaks on the ocean and ponds are fixed, and the
  underwater light pattern no longer flickers with DLSS.
- **Dark characters fixed.** Soldiers, squad mates and Dr. Malikov's uniform are no longer nearly black.
- **Smoother Frame Generation.** Less ghosting, no characters vanishing after a checkpoint, and a tip when the real
  frame rate is too low for it.
- **New PC remaster options, all off by default:** HD texture packs, motion blur, colour grading, headphone 3D audio,
  full dynamic range, Sixaxis motion and DualSense adaptive triggers, with an *Original PS3 look* switch in the F10
  menu.
- **Fewer crashes and freezes**, including a permanent freeze with some renderer settings and a crash when video
  memory runs low.
- **Holar Tower fixed:** the "back to the elevator" objective now shows after the Titan (#36).
- **Automatic updates are now on by default** (set *Updates* to *Notify* or *Off* to be asked first), and the
  launcher has a **new look**: a Home page with a big Play button, without the debug and test options.

**Full list of changes:** [CHANGELOG.md](CHANGELOG.md). Detailed technical notes for this and older releases:
[RELEASE_HISTORY.md](RELEASE_HISTORY.md).

## What you download

- **`Resistance2Port-Setup-<version>.exe`** from the GitHub release: an installer with the port's source, scripts
  and `Launcher.exe`. It installs the files and starts Setup.
- or the **source code** (the release's source archive or `git clone` at the tag), then `Setup.exe` / `Setup.bat`.

Either way, the game itself is built on your PC; no built game program is published. Install steps:
[INSTALL.md](INSTALL.md). Questions and known issues: [FAQ.md](FAQ.md).

## Known issues

- Every chapter has been played, but not the whole campaign in one run. Occasional freezes can still happen.
- Lighting and bloom can look brighter in some spots at 60 fps. If it bothers you, use 30 fps.
- With DLSS, some foliage and wire fences can still shimmer.
- The biggest fights are CPU-bound (high 30s on a mid-range CPU).
- Frame Generation is experimental; changing it in game applies at the next start.
- Exclusive fullscreen can give black F12 screenshots. Borderless avoids it.

## Reporting problems

Please read **[REPORTING.md](REPORTING.md)**. Include how to reproduce the problem, the session's log from `logs\`
(the launcher has a button for it), and any report from `logs\crash\`.

## Licences

The port is MIT-licensed (see `LICENSE`). Its RPCS3 patch is GPL-2.0, and the game you build links RPCS3, so that build is GPL-2.0; don't redistribute it with the DLSS files. See `THIRD_PARTY_NOTICES.md`. This port uses NVIDIA DLSS. *Resistance 2* is a trademark of its owners. This project is not affiliated with or endorsed by them.
