# Controls, local co-op and online

> This page was moved out of the main [README](../README.md) to keep it short. Nothing was removed; the text is the same as before.

## Controls

Keyboard and mouse are supported out of the box (WASD, mouse look, Mouse1 fire, Mouse2 aim, R reload, G grenade, E use, V/Mouse4 melee, Q / wheel switch weapon, T flashlight, M map, Esc pause). Controllers work too. All keyboard and mouse bindings can be changed in the launcher.

**Number keys pick weapons** (remaster, off by default; launcher *Controls › PC remaster*, F9 menu, `PORT_WEAPON_KEYS=1`): **1** picks your first weapon slot and **2** the second (Resistance 2 carries two weapons; slot 1 is the weapon in hand when the level or checkpoint loads, and a weapon you pick up takes the slot of the one it replaced). Whatever `controls.txt` binds to 1 and 2 is ignored while it is on — by default 1 is *Switch grenade type*, so bind that to another key.
**Button prompts follow the device you used last.** Touch the keyboard or mouse and the on-screen prompts (hints, menu legends, tutorial text) show your keys; press a button or move a stick on a controller and they switch to that controller's buttons. Switching is instant and works mid-game. With an Xbox / XInput controller (or any non-PlayStation pad) the prompts show Xbox buttons, drawn by the port as simple coloured letters (no copied artwork):

| PS3 | Xbox | PS3 | Xbox |
|---|---|---|---|
| Cross | A | L1 / R1 | LB / RB |
| Circle | B | L2 / R2 | LT / RT |
| Square | X | L3 / R3 | LS / RS (stick click) |
| Triangle | Y | Select / Start | View / Menu |
| D-pad | D-pad | Left / right stick | Left / right stick |

With the XInput backend (`PAD_BACKEND=xinput`), a Sony DualShock 3/4 or DualSense that is plugged in (detected by its USB/Bluetooth ID, used through DS4Windows / Steam Input as XInput) keeps the PlayStation symbols; with SDL3 (default) the prompts follow the controller type, see *Controllers (SDL3)* below. The launcher's **Controller button prompts** option forces Xbox or PlayStation. Prompts name the game's default button layout; if you remap buttons in the game's own options, the prompts still name the default ones.

**Mouse look is direct:** raw mouse counts turn the camera's yaw and pitch each frame (× the launcher's sensitivity × the game's own Look Sensitivity), not an emulated right stick — no acceleration, dead zone or speed cap. While aiming down sights or through a scope, the turn rate is scaled by the scope zoom (`Zoom slowdown` in the launcher's Controls › Mouse block or F10 › PC Options, stored in `controls.txt` as `mouse_zoom_slowdown`: `1` = scale by zoom [default], `0` = same speed as hip-fire, up to `2`; `R2_ZOOM_SENS` is an environment override) and multiplied by `Aiming sensitivity` (`mouse_ads_sensitivity` in `controls.txt`: `0.05`–`3`, default `1`; `R2_ADS_SENS` is an environment override). The game's aim assist only acts on stick input, so it doesn't pull against the mouse, and while the mouse is in use the right stick's turn rate is ignored so the two never add up. Mouse counts made while the camera isn't yours (menus, pause, cutscenes, scripted sequences) are dropped, so the view doesn't jump afterwards. The launcher's **Mouse aiming = Classic** switches back to stick emulation. The game has no mouse pointer in its menus; they are driven by the keyboard (arrows / Enter / Esc) or a controller. In the main menu the mouse works them too: left click chooses, right click goes back and the wheel moves the highlight (`PORT_MENU_MOUSE=0`, or `menu_mouse = 0` in `controls.txt`, turns this off). F8 frees the cursor.

**Controllers (SDL3).** The port reads controllers through SDL3 (built in, no extra DLL): Xbox, DualShock 4, DualSense, DualShock 3 (with its Windows driver), Switch Pro and Joy-Con work directly, over USB or Bluetooth. **DSX, DS4Windows and Steam Input are not needed**, and work best closed: they can hide the real controller from other programs (HidHide) and show only their virtual Xbox pad. If they run anyway and the port sees both the real controller and the tool's virtual copy, the copy is recognised by its mirrored input and ignored, so it doesn't become a ghost player 2 (with local co-op off, the default, a second controller never becomes player 2 anyway). Controllers can be plugged in and out at any time, no restart, up to 8. Rumble works on every pad that has it (DualSense included), and a DualShock 4 / DualSense light bar shows the player's colour (player 1 blue, player 2 red). If SDL3 can't start, the port falls back to XInput automatically (`logs\run.log` shows `[cellPad] controllers: SDL3` or `SDL3 could not start`; a build made without SDL3 says `controllers: XInput only`). If a controller isn't seen, `logs\run.log` lists every controller SDL3 found (`[pad-sdl3] controller 1: ...`), controllers it can't use, and notes when HidHide or a Steam setting may be hiding one.

**Button prompts by controller type:** with *Controller button prompts = Auto*, a PlayStation pad (DualShock 3/4, DualSense) shows PlayStation symbols and an Xbox or other pad shows Xbox letters. Switch controllers are read by button position (the bottom button is Cross); with *Nintendo button layout = Nintendo style* A (right) confirms and B cancels as on a Switch, and the prompts show the Xbox-style letters. Under Steam Input the real controller type is used when SDL reports it; otherwise set the prompts by hand.

**Gyro aiming** (DualShock 4, DualSense, Switch Pro, Joy-Con; off by default): turning the controller turns the view, added directly to the camera like the mouse (smooth, not limited by the stick). *While aiming* only uses it with the Aim button (L1 / LB) held. Leave the controller still for about a second after it connects so the resting drift is calibrated. In split-screen co-op each player's gyro moves only their own view (as a right-stick input, like the second player's mouse).

| Option (launcher Controls page / in game *More PC Options*) | Values | Variable |
|---|---|---|
| Controller support | **SDL3**, XInput | `PAD_BACKEND=sdl3\|xinput` (restart). `sdl2` is accepted and uses SDL3 |
| Gyro aiming | **Off**, On, While aiming | `PAD_GYRO=0\|1\|aim` |
| Gyro sensitivity | **2x**, 0.5x-6x | `PAD_GYRO_SENS=<0.05..20>` (view degrees per controller degree) |
| Gyro vertical | **Normal**, Inverted | `PAD_GYRO_INVERT_Y=1` (on top of the game's own invert setting) |
| Gyro turning axis | **Controller**, Player | `PAD_GYRO_SPACE=local\|player` (player = yaw around gravity, works flat or upright) |
| Gyro calibration | **On connect**, Off | `PAD_GYRO_CALIBRATE=0` turns off the 1 s still-calibration |
| Sixaxis motion (remaster; launcher *Controls › PC remaster*) | **Off**, On | `PAD_SIXAXIS=1` sends the pad's real accelerometer / gyro to the game's Sixaxis words (tilt / shake prompts); SDL3 controllers only |
| Light bar | **Player colour**, Off | `PAD_LIGHTBAR=0` |
| Nintendo button layout | **By position**, Nintendo style | `PAD_NINTENDO_SWAP=1` |
| Stick outer deadzone | **Off**, 5 %, 10 %, 15 % | `PAD_OUTER_DEADZONE=<0..50>`: that much of the stick's edge already counts as full deflection (worn sticks) |
| Stick anti-deadzone | **Off**, 10 %, 20 %, 30 % | `PAD_ANTI_DEADZONE=<0..50>`: the smallest movement past the deadzone starts at this much, skipping the game's own deadzone |
| Trigger deadzone | **Off**, 10 %, 20 %, 30 % | `PAD_TRIGGER_DEADZONE=<0..90>`: L2 / R2 count only past this much travel (rescaled after it) |
| Turn boost | **Off**, 90, 180, 270 deg/s | `PAD_TURN_BOOST=<deg/s>`: right stick held at the edge for a moment ramps in extra turn speed (0.35 s), added like gyro/mouse turning; not while aiming |
| Modern aiming | **Off**, On | `PORT_PAD_MODERN_AIM=1`; `PORT_PAD_MODERN_CURVE=linear|<exponent 0.5..4>` (default linear, as the game); `PORT_PAD_MODERN_DZ=<0..50 %>` (default 24): round (radial, Halo MCC-style "Modern aiming") right stick: scaled round deadzone, no squircle, so the view turns in the exact direction you push and diagonals are as fast as straight. Outer / anti-deadzone still apply; the move stick is unchanged. Launcher rows *Modern aiming*, *Modern aiming curve*, *Modern aiming deadzone*; also in F9. |
| Crouch button (experimental) | **As the game**, Toggle, Hold | `PAD_CROUCH_MODE=toggle\|hold` (L2 / LT, player 1): the port turns presses into a held button (toggle) or taps on press and release (hold). In Resistance 2 the same button also sprints while you run, so sprint follows the same mode |
| Sprint button (experimental) | **As the game**, Toggle | `PAD_SPRINT_MODE=toggle` (L2 / LT held while running, Shift on keyboard): once you are sprinting, letting go keeps the sprint going until you stop moving (about a quarter of a second) or press the button again; a quick tap still crouches. Resistance 2 already sprints only while the button is held, so there is no Hold choice. Not used when Crouch button is Toggle or Hold |
| Weapon wheel on keyboard & mouse (no launcher option) | **On**, Off, Left stick only | `PORT_KBM_WHEEL=0\|left`: while the weapon wheel key (Q) is held, moving the mouse toward a slot (or WASD, diagonals full length) picks it, and the choice stays until you let go of Q; the view holds still meanwhile. The direction goes to the left stick and, with direct mouse look, the right stick. `0` = old behaviour; `left` = left stick only |
| Vibration | **100 %**, 75 %, 50 %, 25 %, Off | `PAD_RUMBLE=<0..100>` (`off` = 0): both motors scaled; Off also tells the game rumble is off (system setting) |
| Confirm button | **Cross**, Circle | `PS3_ENTER_BUTTON=circle`: the PS3 system setting the game reads at start (Japanese layout: Circle accepts, Cross goes back). Keyboard Enter / Esc / Backspace keep meaning confirm / back in menus. Restart; a menu that hard-codes its buttons ignores it |
| Controller in the background | **Auto**, On, Off | `PAD_BACKGROUND_INPUT=1\|0`: Auto = controllers keep working while another window has the focus only with *Keep running* or *Mute only* in the background (SDL's background-events hint is always on; the port decides) |
| (no launcher option) | **On** | `PAD_DEDUP=0` keeps virtual duplicates (DSX / Steam Input / DS4Windows / ViGEm) as separate controllers. With it on, a controller that connects while another one is playing joins once it is used on its own; one that copies several different inputs of the other controller is ignored until several different buttons are pressed on it while the other controller is untouched (and is still watched after that) |
| (no launcher option) | **360** | `PAD_GYRO_STICK_DPS=<deg/s>`: gyro speed that equals a full right stick (co-op / classic mouse aiming, where gyro drives the stick) |

With `PAD_BACKEND=xinput` the old behaviour returns: XInput only (up to four), PlayStation pads through DS4Windows / Steam Input, no gyro or light bar.

## Local co-op

Two players on one PC, split-screen, as on PS3. No PSN account is needed: the port provides a second local user.

**Starting it:** in the launcher, Controls page, set **Local co-op (split-screen)** to **On** (it is off by default, so a second controller, or a virtual copy of your controller made by DSX / DS4Windows / Steam Input, can't start split-screen by itself). Plug in two controllers (or one, with *Player 2 uses keyboard and mouse*). Main menu → **Co-op** → the offline / split-screen co-op staging screen (the online options need PSN and don't work). On the staging screen player 2 presses **START** (or Enter / Esc on the keyboard for a keyboard player 2) to join: on PS3 this opens the "select a user" box; the port answers it at once with a local user named **Player 2**, and player 2 shows as logged in. Start the mission and the screen splits.

Only the offline, split-screen part of co-op works: everything that needs PSN (online co-op, competitive, the lobby browser) stays unavailable.

**Who is who:**

- With local co-op off (the default): one player. Player 1 = the keyboard and mouse plus **the controller you used last**: pick up any connected controller and press a button, and it takes over. The game never sees a second controller.
- With local co-op on: player 1 = the keyboard and mouse plus the first controller found.
- Player 2 = the next controller. A controller keeps its player while it stays plugged in. A controller plugged in later takes the lowest free player; when one is unplugged, its player has no input until it is plugged back.
- With two local players the direct mouse look is off. The mouse then moves the keyboard player's view like a right stick (it would otherwise turn both heroes).

**Options** (launcher, Controls page; or `settings.bat`):

| Option | Values | Variable |
|---|---|---|
| Local co-op (split-screen) | **Off**, On | `PAD_COOP=1`: a second controller can join as player 2. Off (`PAD_COOP=0` or unset): the game sees only player 1, and extra controllers (or duplicate virtual pads from DSX / Steam Input / DS4Windows) can't join. *Player 2 controller* and *Player 2 uses keyboard and mouse* apply when it is On (outside the launcher, with `PAD_COOP` not set at all, setting `PAD_P2_CONTROLLER` or `PAD_P2_KEYBOARD` turns it on) |
| Player 1 controller | **Automatic**, Controller 1-8 | `PAD_P1_CONTROLLER=<1..8>`: the controller that is player 1 (SDL3: in the order they were connected; XInput: 1-4, Windows' XInput order). Automatic = the controller used last (co-op off) or the first one found (co-op on) |
| Player 2 controller | **Automatic**, Controller 1-8 | `PAD_P2_CONTROLLER=<1..8>`: the controller that is player 2 (numbered as above) |
| Player 2 uses keyboard and mouse | **Off**, On | `PAD_P2_KEYBOARD=1`: player 1 = the first controller only, player 2 = keyboard and mouse |
| (no launcher option) | **2** | `PS3_LOCAL_USERS=<1..4>`: local users the game sees. `1` = player 2 can't sign in. `PS3_USER2_NAME=<name>` renames player 2 |

`logs\run.log` shows which controller each player got (`[cellPad] player 2 <- controller 2`) and when the game counts two local players (`[coop] local players: 2`).

**A real second controller is ignored?** With the duplicate check on, a controller that is plugged in while another one is playing joins once it is used on its own, and one that copies the other controller's inputs is ignored (`logs\run.log`: `... ignored as a duplicate`). If a real second co-op controller is ever ignored, unplug it and plug it back in; `PAD_DEDUP=0` turns the duplicate check off.

**Known limits:** Player 2's progress and settings are not saved separately (as on PS3 for a guest player). If you use NVIDIA DLSS, it may not work right in split-screen. Turn it off (or use FSR / no upscaler) for co-op if the image smears or one half looks wrong.

## Online (experimental)

Off by default; nothing here touches the network unless you turn it on. This is groundwork, not working online play: see the limits below.

**Turning it on:** launcher, Controls page → **Online (experimental)** → On (or `set PORT_ONLINE=1`). Copy `online.ini.example` to `online.ini` next to `run.bat` and put in **your own** RPCN account (made with RPCS3, or made for you; RPCS3 is not needed to play, and the port never creates accounts). `rpcn_password` may be the plain password or the 64-character hash RPCS3 stores; the port sends RPCN the same derived hash as RPCS3 (PBKDF2-SHA3-256), never the plain text. `online.ini` is ignored by git; never share it.

What it does with `PORT_ONLINE=1`:

- Turns on real sockets for the game (`PS3_NET_ONLINE=1`).
- With `rpcn_user` and `rpcn_password` set, the game is told it is signed in, as that RPCN name. When the game asks for a sign-in ticket, the port connects to `rpcn_host` (TLS, port 31313), logs in and gets the ticket from RPCN, as RPCS3 does.
- Sends the game's server lookups (`gethostbyname`) to `host.<name> = <ip>` entries first, then to the `dns =` server (for community revival servers that are reached through a custom DNS), then to Windows' DNS.
- Answers the game's own DNS queries (UDP to port 53) the same way when the name is redirected, so a lookup that bypasses `gethostbyname` still reaches the revival server. The network status the game reads reports the `dns =` server as its DNS and the PC's real LAN address.
- Gives honest answers for NP functions the port does not implement (Clans: "service unavailable"; friend/message system dialogs: not supported; no custom invitations) instead of a silent success.

For **PS Rewired** (the community Resistance 2 servers, alpha), uncomment the `host.resistance2.ps3.online.scea.com = 67.222.156.250` line (or `dns = 67.222.156.250`) in `online.ini`, as in its RPCS3 guide.

| Variable / `online.ini` key | Meaning |
|---|---|
| `PORT_ONLINE=1` | Turn it on (default off) |
| `PORT_ONLINE_CONFIG=<path>` | Read another file instead of `online.ini` |
| `PORT_ONLINE_PROBE=1` | At start-up, only check that `rpcn_host` answers (TLS + server version; no login). The result is in `logs\run.log` (`[online] probe`) |
| `rpcn_host`, `rpcn_user`, `rpcn_password`, `rpcn_token` | RPCN server (default port 31313) and your account. `rpcn_password` is the plain password or RPCS3's stored 64-hex hash. The password and token are never written to the log |
| `dns` | IPv4 address of a DNS server for the game's lookups |
| `host.<name>` | Fixed IPv4 address for one host name |

`logs\run.log` lines start with `[online]` (config read, sign-in state, ticket requests) and `[sys_net] gethostbyname` (each server name the game looks up and where it went).
**Limits:** Resistance 2's online modes need the community (revival) servers, which RPCS3 reaches with RPCN plus the revival's DNS. The port does the same steps, but nobody has played online with it yet: whether those servers accept the port's tickets, and whether the rest of the game's online code (matchmaking, voice, NAT) works, is untested. Some online functions are still stubs (Clans, friends, messages). The port is the disc version (1.00) while PS3 and RPCS3 players are on the last update (1.60), so the server may refuse it or it may not match their games. Online co-op and competitive play are therefore not expected to work yet. Use your own RPCN account and follow the revival's rules.
