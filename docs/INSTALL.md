# Installing Resistance 2 (PC port)

The release zip contains the port's source code and `Setup.exe`. It contains no game code: Setup builds the
game on your PC from your own copy of the game (decrypted ISO or game folder, **Resistance 2, European disc,
BCES00226**).

## Quick install

1. Download the release zip and unzip **all** of it to a folder with no spaces in the path, for example
   `C:\Games\Resistance2Port`. Don't run Setup from inside the zip viewer.
2. Run **`Setup.exe`**. If Windows shows *"Windows protected your PC"*, see [SmartScreen](#windows-protected-your-pc-smartscreen).
3. **Your game:** click **ISO...** or **Folder...** and pick your copy. Setup checks it at once and says what is
   wrong if it can't be used (see [The game copy is not accepted](#the-game-copy-is-not-accepted)).
4. Click **Install** and wait. Setup:
   - installs the missing build tools (one administrator prompt; see [Build tools](#build-tools));
   - copies the game files into the port folder;
   - runs `setup.ps1` (decrypts the game's program, generates the game code, builds the game and the launcher);
   - downloads [shaderscan](https://github.com/miroslavdanutalexandru-alt/shaderscan) (GPL-2.0, a separate tool with its own
     repository) into `tools\shaderscan.exe`: the release pinned in `tools\shaderscan.version`, checked by SHA-256. The
     launcher uses it to prepare the shader cache from your game files. Offline, this step is skipped and the game
     works without it; to use your own build, set `SHADERSCAN_EXE=<path to shaderscan.exe>` before Setup / `build.bat`.
   - adds Start-menu shortcuts (and a desktop one if ticked) and starts the launcher. The launcher can compile the
     shaders before you play, so the first level doesn't stutter.

Progress, the current step and an estimate of the time left are shown in the window. Everything is logged to
`logs\setup.log`. You can keep using the PC; Setup keeps it from going to sleep while it works.

### Quick install, short version

1. Download the release zip from the Releases page and unzip all of it to a folder with no spaces in the path, for example `C:\Games\Resistance2Port`.
2. Run **`Setup.exe`** in that folder. (It is not code-signed: if Windows says *"Windows protected your PC"*, click **More info → Run anyway**.)
3. Pick your game: **ISO...** or **Folder...**. Setup checks the copy at once and says what to do if it can't be used (see [The game copy is not accepted](#the-game-copy-is-not-accepted)).
4. Click **Install** and wait. Setup lists the build tools that are missing, says what each one is for and where it comes from, and asks before installing them (system-wide with one administrator prompt, or, experimental, portable inside the port folder; [details](#build-tools)). Then it copies your game files, builds the game with as many parallel jobs as your RAM allows, adds Start-menu and desktop shortcuts and starts the launcher. It shows the progress and the time left. If it stops (error, sleep, power cut), run `Setup.exe` again and click **Resume**.

The release contains no game code: the game is always built from your own copy. Requirements, disk space, build times, uninstalling and troubleshooting (SmartScreen, antivirus, low RAM, no winget): this page.

## Requirements (measured)

| | Minimum | Recommended |
|---|---|---|
| Windows | 10 or 11, 64-bit | |
| RAM | 12 GB (slow build) | 16 GB or more |
| Free disk space, port drive | 35 GB | 45 GB |
| Free disk space, C: (build tools) | 10 GB | |
| Internet | for the build tools and RPCS3's source (about 3 GB of downloads) | |

Disk space on the port drive, measured on a complete install:

| Part | Size |
|---|---|
| Game files (`gamefiles\`) | 22.7 GB |
| Generated game code (`recompiled\`) | 1.3 GB |
| Build folders (`build\`, `build_rpcs3\`) | 3.8 GB |
| Port source, tools, RPCS3 source | 0.8 GB |
| **Total** | **about 28.6 GB** |

If you pick a game folder on the same drive as the port, Setup can move it instead of copying it, which saves
the 23 GB for the game files. An ISO is always copied from (it is left as it is).

The game files can live on another drive: after Setup, move the `gamefiles` folder and pick it in the launcher
(**Saves & tools > Game files folder**). Updates and rebuilds then use it too (see the [FAQ](FAQ.md#setup-faq)).

The build tools take about 8 GB on C: (Visual Studio Build Tools with the Windows SDK about 5 GB, LLVM about
2.8 GB, CMake, Ninja, Python and Git about 0.5 GB), plus temporary installer files.

**Time:** installing the tools takes 10–30 minutes, copying the game 5–15 minutes. The build is CPU-bound: the
generated game code is about 75 CPU-minutes (single files take up to 10 minutes each), plus about 50
CPU-minutes for the rest. Measured on a 12-thread desktop CPU: about 35–50 minutes with 32 GB of RAM, about
1.5 hours with 16 GB, about 2 hours with 12 GB. Later runs only rebuild what changed.

## Memory and build speed

The generated game code is split into large `ppu_recomp_*.cpp` files. Each one needs up to **8 GB of RAM** to
compile (measured 3.7–8.4 GB). Compiling several at once on a 16 GB PC runs out of memory, so Setup:

- compiles these files in their own queue (a Ninja job pool) with
  `max(1, floor((RAM − 6 GB) / 8 GB))` files at once, never more than the free RAM allows;
- compiles the other files with more jobs, limited by the CPU cores and free RAM;
- shows its choice in the **Build** box (for example *"1 big game-code file at a time, -j 2"*);
- if a compile still runs out of memory, it retries automatically with half the jobs (and remembers that).

With 12 GB it builds one file at a time. Close browsers and games while it builds.

To choose yourself (manual builds or `build.bat`), set these environment variables before running
`setup.ps1`/`build.bat`: `PORT_PPU_JOBS` (big files at once), `PORT_JOBS` (other files), `RPCS3_JOBS` (the RPCS3
renderer). `PORT_PPU_GB` changes Setup's RAM estimate per big file. The CMake option
`-DPORT_PPU_JOB_POOL=OFF` turns the separate queue off (it needs CMake 4.2 or newer).

## Resume, repair and uninstall

- **Resume:** if Setup stops (error, power cut, sleep, you clicked **Stop**), run `Setup.exe` again; it remembers the
  game and where it stopped (`logs\setup_state.ini`) and shows **Resume**. Tools already installed are skipped, a
  half-copied game copy is finished, and the build continues with the files not yet compiled.
- **Repair or rebuild:** Start menu → *Resistance 2* → *Setup (repair, rebuild, uninstall)*, then **Install**.
- **Uninstall:** in Setup, click **Uninstall...**. It deletes the build output, the generated code, the downloaded
  SDKs and the shortcuts. It asks before deleting the game files (`gamefiles\`, default: keep). It **keeps** your
  saves (`gamedata\`), settings (`settings.ini`, `controls.txt`, `mouselook.cfg`), `%USERPROFILE%\Saved Games\Resistance 2`,
  screenshots and logs. Then it asks whether to remove the build tools Setup installed
  ([Removing the build tools](#removing-the-build-tools); tools that were on the PC before are never touched).
  Then delete the port folder if you want it gone completely.

## Build tools

The release cannot contain the compiled game (that would be the game's own code), so the port is compiled on your PC
from your copy, and that needs a compiler and its helpers. Setup checks which of these are missing and **asks before it
installs anything**: it lists each missing tool, what it is for, where it comes from and its size, then offers
**system-wide** (winget / the official installers, recommended), **portable** (experimental, see below) or **no**.
Tools already on the PC are used as they are. Nothing else is installed:

| Tool | Why | winget ID |
|---|---|---|
| Visual Studio 2022 Build Tools (C++ tools + Windows SDK) | linker, Windows headers, resource compiler | `Microsoft.VisualStudio.2022.BuildTools` |
| LLVM (clang-cl 22 or newer; the committed PGO profile needs it) | the compiler | `LLVM.LLVM` |
| CMake 4.2 or newer | build files (the per-file memory queue needs 4.2) | `Kitware.CMake` |
| Ninja | runs the build | `Ninja-build.Ninja` |
| Python 3.10 or newer | the code generator and decryption | `Python.Python.3.12` |
| Git | downloads RPCS3's source | `Git.Git` |

No Vulkan SDK is needed (only a GPU driver with Vulkan). The checks and installs are done by
`tools\installer\prereqs.ps1`, which you can run yourself:
`powershell -ExecutionPolicy Bypass -File tools\installer\prereqs.ps1 -Check`, or
`... -Install -Ids LLVM.LLVM,Kitware.CMake -DryRun` to see the commands without running them.

**Python and IDLE.** The Python installer from python.org also adds *IDLE*, Python's small editor, to the Start menu:
it is part of Python, not something extra. Python runs the port's own scripts (decrypting your `EBOOT.BIN` and
generating the game code); Setup adds one Python package, `pycryptodome`, with pip. Everything comes from the
official sources: winget's packages from Microsoft's winget repository (Python from python.org, LLVM from llvm.org,
CMake from Kitware, Ninja from its GitHub releases, Git from git-scm.com, Visual Studio from Microsoft), or, without winget, the
pinned installers from those sites, checked against their SHA-256 hash (Visual Studio: Microsoft's signature). Git is only needed by the ports that build RPCS3's renderer from source.

### Removing the build tools

Setup records everything it installs or changes in `tools_cache\installed_by_setup.txt`: the winget / installer
packages it installed (only when they were not on the PC before: a tool that was already there, even an older CMake or LLVM that winget updated, stays yours and is never removed; when winget cannot tell, e.g. on a PC without winget, the tool is not recorded either), the `pycryptodome` package, a Git
`safe.directory` entry if the RPCS3 download needed one, and the portable tools. Once the game is built, the
tools are only needed again to update or rebuild the port (Setup installs them again then). To remove exactly what
Setup installed:

- at the end of `Setup.bat` (it asks), or `Setup.bat -RemoveTools` any time (`Setup.bat -RemoveTools -CheckOnly`
  only lists them);
- in Setup.exe: **Uninstall...** asks about them after the build files;
- the Inno uninstaller asks too.

Removing system-wide tools needs one administrator prompt. A tool that cannot be removed stays in the list, and you
can remove it in Windows *Settings → Apps*. The game itself keeps working without the tools.

### Portable build tools (experimental)

If you would rather not install anything system-wide, answer **P** in `Setup.bat` (or **No** in Setup.exe's question,
or run `Setup.bat -PortableTools`). Setup then downloads the tools into `tools_cache\` inside the port folder: no
installer runs, no administrator rights are needed, nothing is added to Windows, the PATH or the Start menu, and
deleting the folder removes them.

| Tool | Portable download (pinned version, checked against its hash) |
|---|---|
| Python 3.12 | the official NuGet `python` package (python.org's build, with pip) |
| LLVM (clang-cl, lld-link, llvm-rc, llvm-mt) | LLVM's GitHub release archive (only `bin` and the clang headers are kept) |
| CMake | Kitware's Windows zip |
| Ninja | the Ninja zip from its GitHub release |
| Git | MinGit from Git for Windows |
| MSVC C/C++ libraries + Windows SDK | [xwin](https://github.com/Jake-Shadle/xwin), which downloads them from Microsoft's own servers |

The MSVC libraries and the Windows SDK are Microsoft's: before xwin downloads them, Setup shows Microsoft's licence
(<https://go.microsoft.com/fwlink/?LinkId=2086102>) and asks you to accept it (`-AcceptMicrosoftLicense` for an
unattended setup). xwin downloads about 1 GB; with LLVM (~900 MB download) everything takes about 4 GB in `tools_cache\`. LLVM's own
linker, resource compiler and manifest tool replace Microsoft's (`tools_cache\shims\`).

`build.bat` picks the portable tools up automatically (`tools\toolchain_env.bat`): when `tools_cache\msvc` is complete
it uses them instead of Visual Studio. Set `PORT_TOOLCHAIN=system` to ignore `tools_cache\` and use the installed
tools. After switching between the two, delete the `build*` folders once (CMake remembers the compiler).

This mode is **experimental**: Microsoft's tools are what the port is tested with. If a portable build fails, run
`Setup.bat` again and answer **S**, or report it ([REPORTING.md](REPORTING.md), attach `logs\portable_tools.log` and
`logs\build.log`).

## Troubleshooting

### "Windows protected your PC" (SmartScreen)

`Setup.exe` is not code-signed (signing certificates cost money and this is a free project), so Windows
SmartScreen warns about it the first times it is run. Click **More info**, then **Run anyway**. If you'd rather
not, build `Setup.exe` yourself (below) or use the [manual install](#manual-install-advanced).

### Antivirus warnings

Some antivirus programs flag new, unsigned programs that download and run installers, or flag the freshly
compiled game. These are false positives: `Setup.exe` is built from `tools\installer\setup_exe\setup.cpp` in this
repository (one readable file), and it only runs the scripts in `tools\installer\` and `setup.ps1`. If your
antivirus blocks or quarantines `Setup.exe`, `Launcher.exe` or files in `build\`:

- restore the file and add the port folder as an exclusion, or
- build `Setup.exe` yourself, or use the manual install.

A real-time scan of the build folders also slows the build down; an exclusion for the port folder helps.

### Out of memory / the PC becomes very slow

Setup retries automatically with fewer jobs. If it still fails, close other programs and click **Resume**. On
12 GB, also make sure Windows manages the page file automatically (*System → About → Advanced system settings →
Performance → Advanced → Virtual memory*), with at least 16 GB available on some drive.

### Not enough disk space

Setup checks before it starts and says how much it needs. Free up space or move the port folder to another drive
(move the whole folder, then run `Setup.exe` from the new place).

### winget is missing

`winget` comes with the *App Installer* from the Microsoft Store (preinstalled on current Windows 10 and 11).
Without it, Setup downloads the tools from their official sites instead (fixed versions; each download is
checked against a known SHA-256 hash, and the Visual Studio installer against Microsoft's signature). To get
winget, install or update **App Installer** from the Microsoft Store. You can also install the tools in the table
above yourself, then run Setup again.

### A tool install fails

Restart the PC (Visual Studio's installer sometimes needs that) and click **Resume**. Details are in
`logs\prereqs.log`. If it keeps failing, install the tool yourself from its website and run Setup again.

### "Could not download or patch the RPCS3 source"

The renderer is built from RPCS3's source, which `tools\fetch_rpcs3.ps1` downloads with Git (once, ~1 GB). It retries
with a pause, then fetches the parts one by one without the shallow shortcut (some networks and mirrors refuse
it), and as a last resort downloads GitHub's source archives of the same pinned versions. When it still stops, it
prints git's own error and what to do; everything is in `logs\fetch_rpcs3.log`. Common causes:

- **The port folder is on an exFAT / FAT32 or network drive.** Git cannot work reliably there (no file ownership,
  no symbolic links). Move the whole port folder to an NTFS drive (most internal drives), then run Setup again.
- **"dubious ownership" / `safe.directory`:** Setup adds a `safe.directory` entry for this one folder by itself
  (recorded, so [Removing the build tools](#removing-the-build-tools) takes it out again).
- **No connection to github.com:** a proxy, a firewall, an antivirus or a VPN. Allow Git and PowerShell, or try
  another network. A half-finished download is cleaned up and resumed on the next run. If Windows is set to use a
  proxy, Setup passes it on to Git. If the secure connection fails (antivirus HTTPS scanning, a company proxy), Setup
  tries again with Windows' own certificate store and without the certificate revocation check.
- **Nothing gets through:** download the source by hand. When Setup stops it prints a list of links (also in
  `logs\fetch_rpcs3.log`): open each one in a browser and put the `.zip` files it saves, as they are (not unpacked,
  not renamed), into `tools_cache\rpcs3_download\` in the port folder, then run Setup again. It uses them instead of
  downloading.

### The game copy is not accepted

The installer and Setup check the copy before copying anything. The supported version is **Resistance 2 (EU disc, BCES00226)**, about 23.3 GB.

| Message | What to do |
|---|---|
| compressed archive (.zip, .7z, .rar) | Extract it first, then pick the ISO or folder inside. |
| PlayStation Store package (.pkg) / game update folder | Pick the disc copy. Game updates are not needed. |
| not &lt;game&gt; / from another region | Use the supported disc version listed above. |
| PlayStation Store version | Only the disc version is supported. |
| encrypted disc image / PARAM.SFO is not valid | Decrypt the ISO first (for example PS3Dec with the disc key from the `.dkey` file), or use a game folder from a PS3 or RPCS3. |
| program file was decrypted or replaced (plain ELF) | Use the original, unmodified files. Setup decrypts them itself. |
| files are missing / smaller than expected | The copy is incomplete. Copy or dump it again. |
| different from the known file (warning) | The copy may be modified. You can continue; Setup stops later if the decrypted program is not the supported version. |
| not enough free space | Free up space, or install on another drive. |

The checks run on your PC only. Nothing is uploaded.

### Anything else

Click **Open logs**. `logs\setup.log` (Setup), `logs\setup_script.log` (setup.ps1) and `logs\build.log` (the build)
say what went wrong. To report a problem, see [REPORTING.md](REPORTING.md) (it explains how to create a report).

## Manual install (advanced)

1. Install the tools in [Build tools](#build-tools) (with Visual Studio Build Tools: the *Desktop development
   with C++* workload).
2. Run `Setup.bat` (or `powershell -ExecutionPolicy Bypass -File setup.ps1 -Game "<path to ISO or folder>"`).
   See *By hand* below for details.

**With the Inno installer** (if a `-Setup-<version>.exe` is on the Releases page): download `Resistance2Port-Setup-<version>.exe` from the Releases page and run it. It installs the port (default `C:\Games\Resistance2Port`), adds Start-menu and desktop shortcuts, and asks for your game. It lists the copies it finds on the PC (common folders and RPCS3's game list); you can also type or paste a path, or use the **ISO...** / **Folder...** buttons. It checks the copy before going on and says what is wrong and what to do if it can't be used (see [The game copy is not accepted](#the-game-copy-is-not-accepted)). At the end it opens **Setup**, the window with the progress bar, with your game already filled in: click **Install** there (step 2 below). The installer contains only the port; the game files always come from your own copy. Use a decrypted ISO or a game folder (the same kind RPCS3 uses). Tick **Portable mode** to keep settings only in the install folder. The install folder can't contain spaces (the build tools need that): a folder with spaces handed to the installer before its folder page (RecompLauncher suggests `C:\Recomp Library\...`) is replaced with the previous install's folder or `C:\Games\Resistance2Port`. The Start-menu shortcut is named *Resistance 2 PC Port (Resistance2Port)* so RecompLauncher recognises the install (it matches two words of the shortcut's name; an update removes the old *Resistance 2 PC Port* shortcut, and the uninstall entry is unchanged). RecompLauncher then finds the game through that shortcut and reads `recomplauncher.json` in the install folder.

**By hand:**

1. Download this repository: click on Code at the top, then Download ZIP, then unzip it somewhere with no spaces in the path, for example `C:\Games\Resistance2Port`.
2. Double-click **`Setup.bat`**. It will:
   - list the free build tools that are missing (Visual Studio 2022 Build Tools, LLVM 22 or newer, CMake, Ninja, Python, Git), what each is for and where it comes from, and ask first: **S** installs them system-wide with `winget`, **P** puts them only into `tools_cache\` in the port folder (experimental), **N** stops. `Setup.bat -RemoveTools` removes what Setup installed again ([docs/INSTALL.md](#removing-the-build-tools));
   - look for your game (an ISO or a game folder), check it, then copy it into the port folder (or move a folder, if it's on the same drive);
   - decrypt the game's program file, using the application keys from RPCS3's public source code;
   - download RPCS3's source at a fixed version and apply this port's renderer patch (`ps3recomp/patches/r2-rpcs3.patch`);
   - generate the game code from your copy and build the game.

   The first run takes a while: tool installs plus a 20–60 minute build. At the end, Setup offers to put a "Resistance 2" shortcut to the launcher on your desktop.
3. Play with **`Launcher.exe`**. It has the settings (display mode, resolution, frame rate, VSync, anti-aliasing, upscaling, texture filtering, sharpening) and the key bindings.

You only need to run Setup again after downloading a newer version of the port; otherwise just use the launcher.

**Choosing the game in Setup.bat:** it lists the copies it found, numbered. Type a number, or type or paste the path of the ISO or game folder (you can also drag it into the window). **B** opens a file picker (Windows only). `Setup.bat -Game "<path>"` skips the question. The path can be an ISO, the game folder, or a file inside it. An ISO is opened by Windows, copied from and closed again; if Windows can't open it, Setup reads it directly.

Useful `setup.ps1` options: `-Game <path>`, `-GameCopyMode Copy|Move`, `-AcceptSdkLicenses` / `-NoOptionalSdks`,
`-Unattended` (no questions; the log goes to `logs\setup_script.log`; it installs no build tools unless `-InstallTools` or `-PortableTools` is given - it stops and lists the missing ones; if you chose the portable tools before, it fetches missing ones into `tools_cache\` again. Updates run Setup this way),
`-InstallTools` (install the missing build tools system-wide without asking), `-PortableTools [-AcceptMicrosoftLicense]`
(experimental portable tools in `tools_cache\`), `-RemoveTools` (remove the build tools Setup installed; with
`-CheckOnly` only list them). `-CheckOnly` lists what would be installed, changed or removed, without doing it.

## Steam Deck / Linux

The port is a Windows program. On Linux and the Steam Deck it runs through Proton (Wine). This has not been tested on a real Deck yet, so treat it as experimental.

1. Build the port, either on Linux itself with `setup_linux.sh` (see [Building on Linux](#building-on-linux-experimental) below), or on a Windows PC with Setup (no file picker is needed: the installer and Setup find the game on their own, or take a typed path). If you built it on another PC, copy the whole port folder to the Deck, for example to `/home/deck/Games/Resistance2Port` (or a microSD card). Setup.exe / Setup.bat themselves do not run under Wine or Proton (they need Windows PowerShell and Visual Studio).
2. In Desktop Mode, open Steam → **Games → Add a Non-Steam Game to My Library…**, click **Browse**, and pick `Launcher.exe` in the port folder.
3. Right-click the new entry → **Properties → Compatibility** → tick **Force the use of a specific Steam Play compatibility tool** and choose **Proton Experimental** (or Proton 9.0 or newer).
4. Launch options are not needed. `SteamDeck=1 %command%` forces the Deck preset on other Linux PCs.

What the port does under Proton:

- The launcher detects Proton and the Deck (its hardware line says `Steam Deck` or `Wine / Proton`). On the Deck, **Auto-detect** picks a Deck preset: PS3 resolution, FSR 1 scaling to a 1280x800 window, 30 fps.
- **Preset: Steam Deck** (launcher, the *Recommended for your PC* panel): battery-friendly handheld settings on any PC — the Deck recommendation (PS3 resolution, FSR), **40 fps** (set the Deck's screen to 40 Hz), 30 fps menus, a 1280 x 800 window, 150 % UI scale and Xbox button prompts. The Deck is detected by `SteamDeck=1` (set by Steam), the APU name, or (Windows on a Deck) the SMBIOS board name `Jupiter` / `Galileo`; there the 40 fps / 1280 x 800 choices appear and 1280 x 800, 150 % UI and Xbox prompts become the defaults.
- **Preset: Handheld 800p** (remaster preset; launcher *Graphics › PC remaster*): for any handheld PC — the Deck preset's 1280 x 800 window, low quality tier, 150% UI and Xbox prompts, plus **FSR 3.1 Quality** at the 720p render resolution and a choice of **60 fps** (60 Hz screen) or **40 fps** (40 Hz mode). It only sets existing options; *Auto-detect* undoes it.
- The frame rate list gets a **40** option. Set the Deck's screen to 40 Hz (Quick Access → Performance) to match it. The window list gets **1280 x 800** (the Deck's screen).
- DLSS is not used under Proton; choose FSR instead. The Vulkan renderer runs on the Deck's own Vulkan driver.
- In the launcher, the controller's **A** or **Start** button starts the game. In game, Steam Input presents the Deck's controls as an Xbox controller.
- The update check works the same way and can be turned off in the launcher.

### Building on Linux (experimental)

`setup_linux.sh` does what Setup does, natively on Linux and without PowerShell: it checks and copies your game, decrypts the program file, generates the game code, downloads and patches RPCS3's renderer source (with git) and builds the same Windows programs with LLVM (clang-cl and lld-link). The Windows headers and libraries (Microsoft's C runtime and the Windows SDK) are downloaded from Microsoft with [xwin](https://github.com/Jake-Shadle/xwin) into `tools_cache/msvc_linux`, after you accept Microsoft's licence. You then play the result through Proton as described above. It has been checked less than the Windows setup, so please report problems with `logs/setup_linux.log`.

1. Install the tools (LLVM 22 or newer is recommended; with older LLVM the PGO profile is skipped and the game runs a bit slower):
   - Arch: `sudo pacman -S --needed python cmake ninja clang lld llvm git curl 7zip`
   - Fedora: `sudo dnf install python3 cmake ninja-build clang lld llvm git curl 7zip`
   - Debian / Ubuntu: `sudo apt install python3 python3-venv cmake ninja-build clang lld llvm git curl 7zip` (LLVM 22 from [apt.llvm.org](https://apt.llvm.org) if your release has an older one)
2. Get the port (git clone or the source zip) into a folder with about 35 GB free, then run:
   ```
   ./setup_linux.sh --game "/path/to/Resistance 2 [BCES00226].iso"
   ```
   `--game` takes a decrypted .iso or a folder with `PS3_GAME` in it (for example from RPCS3's `games` folder). UDF disc images are unpacked with 7-Zip. Other options: `--jobs N` (fewer compile jobs if you have little RAM: 16 GB → 4, 8 GB → 2), `--check-only`, `--nopgo`; `./setup_linux.sh --help` lists them all.
3. Later rebuilds (after `git pull`): run `./setup_linux.sh` again (it regenerates the game code only when the code generator changed), or `./build_linux.sh` for a build only.

Steam Deck: SteamOS's system folders are read-only, so install the tools inside a [distrobox](https://distrobox.it/) container (for example Arch) and run `setup_linux.sh` there, or build on another Linux PC and copy the folder over. The build takes a long time on the Deck's 4 cores.

Not on Linux: NVIDIA DLSS / DLSS Frame Generation and Intel XeSS are not set up (Proton does not offer DLSS to the port; FSR 3.1 is used), and the launcher's **Update now** is not offered under Proton (the updater is a Windows PowerShell script): update with `git pull` and `./setup_linux.sh`, or the new release's source.

## Building Setup.exe yourself

With the Visual Studio C++ build tools installed, run `tools\installer\setup_exe\build_setup.bat`. It compiles
`setup.cpp` (with clang-cl if LLVM is installed, otherwise cl) into `Setup.exe` in the port folder.

Testing without changing anything: `Setup.exe --dry-run` prints the tool check, the install commands it would
run, the game check (`--game <path>`), the disk space, the job counts (`--ram-gb 16 --free-gb 12 --cores 8` to
simulate another PC), the resume state and the uninstall list (`--uninstall --dry-run`). From PowerShell, pipe it
(`.\Setup.exe --dry-run | Out-Host`) so the output is shown.
