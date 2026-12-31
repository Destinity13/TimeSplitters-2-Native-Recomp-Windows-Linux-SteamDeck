<sub>[← back to README](../README.md)</sub>

# Changelog

Every runtime build gets a number (`pcNNN`). Only builds that changed something visible are listed; the bug details
are in [FINDINGS](FINDINGS.md) and [KNOWN_ISSUES](KNOWN_ISSUES.md).

## 31 December 2026: 1.7.0 launcher options, server page, server passwords, start of online co-op, updates by hand

| Area | What changed | Checked |
|---|---|---|
| **Sharpening off** | with sharpening, FXAA, colour and TV filter all off the picture goes straight to the window and PCSX2 never presents a frame, so its picture rectangle stayed empty and every user fell back to the whole window: stretched in a window that is not 16:9. The bridge works the rectangle out itself then (bridge 179) | 1280x960 window: 16:9 picture 1280x720 with bars, 4:3 picture 1280x960, same as with sharpening on; before: stretched |
| **FPS counter** | PCSX2's counter showed the emulated rate (29.95 in levels) and a resolution line. The bridge counts the pictures the own renderer sends | shows 60 in the level |
| **Launcher options** | every option started in the game (114 + 34 + 18 runs). Removed because they did nothing: Effects Original+, TV filter 6 and 7, trilinear Forced, aspect Auto (16:9), Sharpen + upscale. New rows: colour correction, brightness, contrast, saturation, camera blur, motion trails, input display, mouse and gamepad together. Every row has a text. Keys nothing reads are no longer written | 154 controls save the right value; without proof in the game so far: hit tint, auto aim, mouse aiming off, modern pad, soft cuts, volume, vibration |
| **Server page** | own server under the list; name, password, size and direct addresses are remembered; players connected, server log, a left-over server is found and can be stopped, keep running after the launcher closes, list refreshes every 15 s | real launcher on Linux: start, log, close with keep, reopen, stop |
| **Server password** (#60) | with a wrong or missing password the game started, stood on "Go Online" and never said why. The launcher asks the server before it starts the game now and says "Wrong password" in the window. Only a wrong password stops the start: a full server, another version or no answer are left to the game, so that a check that is wrong never keeps anybody out. It fills in the password of the server it hosts itself | real launcher and real server, Linux: own server, wrong and right password on another one |
| **Offline page in the game** (#60) | it names the reason (wrong password, server is full, other version, not reachable, connection lost) and what to do | wrong password, no server and a server that goes away, in the game on Linux; the other two reasons not |
| **Start of online co-op** (#60) | after the restart the logo and the main menu were visible for about 6 s and moved by themselves. A loading picture covers them until the game's own LOADING screen (the glow of the menu frame is still visible for about half a second), with level, difficulty and number of players | USA and PAL, two games in step for 5400 ticks, USA also together with 1.6.10 |
| **Updates by hand** (#71) | "Check for updates" under the play button, always there. A click on the update message asks and installs, it only opened the news before | clicked through in the launcher's pages: nothing new, found, error, game running |
| **Own server, second start** | if a server already runs on this PC, the launcher says so. On Windows both could sit on the same port | real launcher, Linux |

## 31 December 2026: 1.6.10 AMD on Windows, LAN search, direct way into co-op, options in old folders

| Area | What changed | Checked |
|---|---|---|
| **AMD on Windows: black screen** (#66) | 1x with anti-aliasing 4x or 8x was left out when the small programs came in 1.6.8. The driver got a program of 1,044,209 lines and did not come back. Now no setting builds one over 25,600 lines | 16 combinations of resolution, anti-aliasing and effects measured |
| **AMD on Windows: the first cutscene stands still** (Discord) | the small drawing program was only used from 2x on and only with GPU textures, which were not made with texture quality Original and the filters off. It draws at every resolution and texture setting there now, with the game's own mip levels too: portal scene at 1x 0 % before, 100 % now | 54 recordings on a Radeon RX 7900 XT under Linux against the big program: average difference at most 0.22 of 255. Not tested on Windows |
| **AMD on Windows: stutter in the logo film** (Discord) | the driver translated its programs while the film ran (waits up to 561 ms). They are drawn with once before the first picture | Linux only |
| **Full-screen effects** (every card) | 16 copies and 16 draws per picture became one each. Two triangles that only share an edge no longer count as drawn over each other | 830 of 830 pictures identical, 5254 draws became 419 |
| **Waiting for read-backs** (every card) | while the game waits for the graphics card, the drawing thread waits on it directly instead of looking every 2 ms | |
| **Log line for AMD on Windows** | every 10 s: how long the card itself needs for a picture, so a report shows whether the card or its driver is slow | |
| **Preset Original** (#66) | the Play button started the 16:9 view inside a 4:3 picture. The picture setting 4:3 starts the 4:3 view now | |
| **Options in the launcher do nothing, F1 in the game works** (#68) | folders that were first installed with 1.1.0 to 1.3.3 still have the file `app/SETTINGS_EN`. It told the launcher to write `settings.ini`, the game has read `einstellungen.ini` since 1.4.3. The launcher looks at the start script now and removes the old file | real launcher, Linux: 1.6.9 with the old file writes the wrong settings file, the new one the right one |
| **LAN** (#60) | the launcher asks the local network for servers (the normal server query as a broadcast on every network card) and lists them with a LAN mark. It shows the own address while it hosts, and picks the own server at once | two separate test machines, found with a server and empty without one; real launcher on Linux |
| **Straight into the right list** (#60) | the launcher tells the game which page to open after the profile: `TS2_ONLINE_START=2` Co-op Story, `1` server browser. It was there until 1.5.5 and got lost with the new launcher in 1.6.6. A player who picks something else first is not pulled out of it | USA and PAL, two games through a server of their own |
| **Lobby** (#60) | after joining, the cursor is on the first row (Ready), it kept the row of the list before. The host reads "Not everyone is ready" when Start comes too early | two games, only the pad |
| **Guides** | GUIDE, ONLINE and the README in the packages describe the menus as they are now | run through step by step |

## 30 December 2026: 1.6.9 a launcher that says what happens, reports with logs

| Area | What changed | Checked |
|---|---|---|
| **New files, old game** (#66) | the package carries the files, the game itself is built on the player's PC. When another launcher (QuiverLauncher) or the player copied a new package over the old folder, the old game kept running with the new files and our launcher said "Game is ready". Only updates by our launcher or RecompLauncher built it again. Now every start compares `BUILD_ID` with `BUILT_FOR`: the launcher shows "Build again", the start scripts and `--play` build it once and then start | Linux: 1.5.5 USA and 1.6.7 PAL with the new files copied over them: built once, 59.93 fps, second start without a build, saves kept. Windows script: 5 of 5 cases of the check |
| **Launcher: what is happening** | setup and update show every step with its time, downloads their size. Before, an update was one short note | real launcher, Linux |
| **Launcher: errors** | one window for every error: what went wrong, at which step, what you can do (own hints for Windows, Linux and Steam Deck; full drive, antivirus, wrong disc image, no connection and more are recognised in the logs). It stays on the start page until it is solved | failed setup, crash, failed update |
| **Report a problem** | one click packs all logs into a zip, opens a GitHub issue that is already filled in (version, system, graphics card, step, the lines that matter) or our Discord with the text copied. Names, IP addresses, passwords and folders are taken out, nothing is posted by itself. The button is always there, for wrong pictures or sound too | 12 of 12 cases of private data |
| **Setup: the last step fails with "failed to rename compilation results"** (#66) | the compiler could not move its own files in its cache folder (a known Zig problem on Windows, often an antivirus). The setup only had other ways for a last step that hangs. It takes them here too now: a fresh cache, then the temp folder of the system | failure put in on purpose, real builds |
| **launcher.log** | the launcher keeps its own log now (`app/build/launcher.log`) | |
| **Failed updates** | when one file could not be replaced the update stopped half-way with old and new files mixed, and the launcher said that nothing was changed. Now every old file is put back | unit test and a real package |

## 30 December 2026: 1.6.8 zoom, online join, AMD on Windows, start errors, RecompLauncher

| Area | What changed | Checked |
|---|---|---|
| **Zoom while a weapon changes** | with the aim key held while a weapon came up, during a reload through the scope and on mounted guns the view zoomed in and out all the time. The rule of 1.6.5 (let go of the aim during a change) ran whenever no weapon was held steady (player +0x574 != 1: 5/6 raising, 7 reloading, 0 on a mounted gun). It now only runs while the old weapon goes down (2/3), once per change | view turned round while the key was held: pick-up 6 to 0, reload 10 to 0, turret 21 to 0; classic pad, modern gamepad aiming and mouse, USA and PAL |
| **Zoom of weapons with their own aim view** (Soviet S47, laser, machine pistol, crossbow) with the mouse and modern gamepad aiming | the zoom key did nothing, or the view stayed zoomed until the next weapon change. The game copies the aim view into the camera only when a weapon is equipped (0x2E4620, camera +0x32C), the port changed it in the weapon table alone. Now in both, online in the lockstep step so every PC computes the same | S47 60 to 40 degrees and back, degree for degree like the classic pad; story co-op with two PCs: 0 desyncs. Story lobbies have a new number (5), 1.6.7 does not compute this |
| **Twitch after a weapon change** | 0.75 s after a change or a reload the view jumped 6 degrees while zooming with the mouse or modern gamepad aiming | gone |
| **AMD cards on Windows: black screen at the first picture** (#66) | AMD's driver copies every function to every place that calls it. At 2x and higher the compute program grew to 1.29 million lines, the full draw program to 368,000. With this driver both are now built with one place per step: 25,000 and 20,000 lines. Other drivers keep the old programs. `TS2_GS_KLEIN=1/0` decides by hand; `play.log` says when the game waits for the graphics card | 588 of 588 pictures of 14 recordings the same byte for byte, 1x to 4x; GTX 1050 on Windows with these programs switched on by hand: 61 fps at 1x, 2x and 3x; not tried on a Windows PC with an AMD card |
| **Windows: start on PCs where PowerShell is locked down** | "exited (code 1)" and no `play.log`: with PowerShell in Constrained Language Mode, or scripts forbidden by a policy, the start script ends before the game runs. The launcher notices that and starts the game with the bundled Python (`start_game.py`), `play.log` ends with a note about it. Everybody else starts as before | same settings for the game from both ways in 16 of 16 cases |
| **Online: freeze while joining** ("Setting up the match") | a scheduler checkpoint could end a menu function of the game half-way inside one of our hooks; the picture drawn after it then used the stack that function still needed. While a hook calls the game no checkpoint is reported (limit 0.1 s of game time), 13 places | joins that got stuck: 18 of 36 before, 0 of 36 now |
| **Texture packs on Nvidia, Windows** (#65) | the place of a replaced texture in the pool arrived as 0 in the shader with the Windows driver of a GTX 1050, so every replaced picture came from the start of the pool. It is read where it is needed now | GTX 1050 at 1x and 2x with a pack of 3,703 files; other drivers: 41 of 41 recordings the same |
| **Launcher: "Original" and lower resolutions did nothing** (#66) | the settings file has two resolution keys and the renderer takes the higher one; the launcher only wrote one of them. It writes both now and shows what the game really draws | 2,856 combinations of old settings and choices |
| **Windows: the game did not start and nobody said why** | "exited (code 1)" without a `play.log` when Windows stopped the game or the start script. The launcher shows the reason now and `play.log` holds it; `--play` answers with exit code 7 | start script: blocked, missing, normal, graphics error |

## In the same release: RecompLauncher sets the game up by itself

| Area | What changed |
|---|---|
| **RecompLauncher** | `recomplauncher.json` in every package: pick the disc image, it is checked, built and started without our launcher; 18 settings on the game's page; saves are backed up; updates run the setup by themselves. [How it works](RECOMPLAUNCHER.md) |
| **Our updater** | is off when RecompLauncher started the game or our launcher. RecompLauncher does not notice an update it did not install and kept showing the old version |
| **Settings of RecompLauncher players** | now live in the game's folder there (`recompdata/config/ts2-recomp`), so settings, Online+ statistics and rank start fresh once. Saves stay where they are. The old files are not touched, [how to take them along](RECOMPLAUNCHER.md#for-players) |
| **Changing the disc** | a USA setup first and the PAL disc later in the same folder: the setup took the PAL disc for the USA one and kept the USA game. It now builds the PAL game (old fault, in 1.5.5 already) |

## 24 December 2026: 1.6.7 setup fix for Windows

Only files of the setup changed. Game, renderer, bridge and launcher are byte for byte those of 1.6.6.

| Area | What changed | Checked |
|---|---|---|
| **Setup, last step** | on a few Windows PCs the linker stands still at 0 % CPU for ever (#4). A job object counts CPU time and file work of the linker and everything it starts; no movement for 180 s means stuck and the next way starts. Before, only time limits of 15, 40 and 40 minutes ended it. The limits stay for the case that something spins | GTX 1050 laptop, compiler processes frozen by hand in way 1: noticed after 180 s, way 2 finished the game, last step 437 s |
| **Setup, messages** | the launcher shows which way is running; after the third one it says what to do. `setup.log` names the program that stands still, its CPU time and the virus scanner; the log before is kept as `setup_before.log`. A failed build on Linux ended without its message | Linux: message shown after all three ways |
| **Update without a new build** | after an update the setup checks whether the game on the PC is made of exactly the files of the package (finished setup, same disc region, library mark, nothing newer than the game) and keeps it | from 1.6.6: 0 s instead of 139 s, game untouched; from 1.6.5: built again; any doubt builds again |
| **Same game** | one install built with the setup files of 1.6.6 and with the new ones | Linux: same SHA-256 |

## 24 December 2026: 1.6.6 renderer, online co-op, launcher

| Area | What changed | Checked |
|---|---|---|
| **Renderer** | one path on every driver, no vendor rules, no shader list to prepare; draw calls grouped and textures read from decoded copies at every resolution | Steam Deck: story 2x mean 59.9 fps, 6 bot fight 2x 59.8; GTX 1050 laptop: story 2x 59.5, fight 2x 59.5, 3x 59.7 |
| **Renderer, slow path** | Cd * (1 + C) blending (lamp halos), destination alpha test and refraction strips are drawn by the hardware path from a copy of the pixels they read; the read range of a region clamp ends at MAXU / MAXV (PAL picture copies counted as "reads its own target") | primitives on the compute path, before and now: story level 3 3.3 million, level 5 9.5 million, level 9 and 10 about half a million each, PAL Siberia one per picture, now 0 in all of them; space station against the exact reference: 1.1 % of the pixels off before, 0.009 % now |
| **SBP90** | the sight glass reads the upper left 32 x 32 pixels of the frame; it ended the pass and went through the compute path in every other picture, now it is drawn from a copy like the other frame reads | same difference to the exact reference before and after (0.2 % of the pixels by more than 8 of 255) |
| **Widescreen lights** | light sprites are marked where the game writes them instead of being recognised by their place on the screen | the old rule missed 515 of 10,001 light packets while turning, now 0 |
| **Sniper Rifle scope** | the black side bars of 1.6.5 belong to the Vintage Rifle alone (they cut the Sniper Rifle's 16:9 picture down to a narrow strip that came and went while zooming); the dark area at the lower right of the scope is no longer taken for a part of the ammo count (bright box) | a real session played back: pictures with black sides 24 before, 0 of 134 now; Vintage Rifle unchanged |
| **HUD** | a letter without an edge block of its own takes the edge of the letter next to it | arcade HUD while score and rank slide in |
| **HUD in a stutter** | "no 3D for 250 ms = menu" also has to be true for three finished pictures, and the same the other way round for menus; one long picture no longer lays the HUD out like a menu | drawing thread stopped 40 times for 320 ms between world and HUD: 17 jumps to the middle before, 0 now (also with 600 ms) |
| **Menus** | only finished pictures are shown (flicker on a GTX 1050 laptop); palette loads travel in the primitive stream | GTX 1050 at 1x: 40 to 60 fps, 0 flicker jumps in 20 shots |
| **In-between frames** | new planner: one map of the camera for the whole building, exact in depth, taken from at least four fixed corners; weapon and moving parts follow their own corners; copies of the finished picture (haze, blur) stand still, glass takes its piece of the picture along; what the game cuts off at the picture edge is taken from the picture before; textures follow the distance of their corners; a cut or a jump of the camera gets the real picture | single-picture errors against a plain 60 Hz sequence: tunnel 0.036 % (plain 0.087), NeoTokyo 0.175 (0.276), Robot Factory 0.038 (0.064), pause menu 0.008 (0.015), Chicago 0.007 (0.028) |
| **Depth** | depth buffer from 0 to 1 (`glClipControl`), every one of the game's 16.7 million depth steps counts; before it was every 128th | pause menu: all 17 layers of light are drawn again, 0.01 % of the pixels off the exact reference; all ten story levels at most 0.29 % |
| **Targets** | loaded from GS memory by drawing instead of image stores from a compute shader, and only read as textures; colour compression of the graphics card stays on, the driver switch for it is gone | RX 7900 XT, in-between pictures with compression on: 11.7 % of the pixels off before, 0.3 % now; 41 recordings (all story levels, fights, menus, PAL) at 1x to 4x, anisotropic filter off: at most 0.29 % of the pixels off the exact reference, one scene with many layers of smoke 1.1 % |
| **Blending** | colour times alpha is done in the shader and cut off like on the GS, targets hold 8 bits per channel and stop at white | mean brightness against the reference: bot match +1.66 to +0.02, Notre Dame +1.80 to +0.45 of 255; Steam Deck menus 3x 82.4 to 88.8 fps without the limiter |
| **Shader files** | the program notices shader files that are older than itself and says so instead of drawing levels without their world | started with old files |
| **Frame generation** | in-between pictures are no longer dropped before their time | match, pictures per second in the window: 144 Hz 119.9 to 144.0, 165 Hz 119.9 to 165.0, 240 Hz 179.9 to 239.8 |
| **Frame generation, pacing** | the pictures lie on the grid of the screen instead of equal parts of a logic frame; each one is handed over as soon as it is drawn; the delay follows what the machine needs; the beat of the logic frames is taken without its jitter. In-between pictures keep their decoded textures by content (every one of them used to decode about 45 textures again, more than half of its cost). Read-backs the game waits for are looked at while in-between pictures are drawn. The game never waits for a plan that is late, it shows the real picture. Too slow: an even half or third of the rate, or a pause after two seconds; the next try comes after 10, 30, 90 and 300 seconds | movement seen by a screen, steps more than a third too long or too short, measured alone on a quiet PC: 90 Hz 35.0 % to 2.0 %, 144 Hz 35.8 % to 1.9 %, 165 Hz at 3x 36.7 % to 2.0 %, 240 Hz at 4x 19.0 % to 1.8 %; pictures made for a 90 Hz screen: 119.0 to 89.3 per second; time the game waits for read-backs at 165 Hz: 31 to 2 ms per second; 1,162 pictures of 41 recordings, real and in-between, textures kept against decoded again: 0 different |
| **Story co-op** | nothing that depends on the local view decides the game any more; settings that change the game come from the host | 10 of 10 levels USA and PAL with two PCs, 3 and 4 PCs: 4,601 ticks each, 0 differences |
| **Story co-op, 3 and 4 players** | the VU1 programs that make vertices are not started for players this PC does not show | state of all 13 characters, random numbers and lines of sight the same in 46,006 (USA) and 41,407 (PAL) compared ticks over 10 levels; Linux PC, Windows laptop and Steam Deck in one game: 12,002 ticks, 0 different; Steam Deck: VU1 thread up to 61 % of a core before, 20 % now |
| **Co-op network** | inputs carry the first tick the other side still needs and are sent again until they arrive | 340 ms, spike of 500 ms, 10 % loss with 0.3 s gaps, PAL 200 ms with 5 % loss: 0 differences |
| **Online, PAL languages** | menu rows and game modes are found by text number, not by the English word | French host with German guest, German with Italian arcade, Spanish start from the launcher |
| **Online rules** | free camera (F7) and turbo (F10) are off in online games | online match 60.0 fps with F10 held, 0 camera starts |
| **PAL** | online lobby join read the game list through a doubly translated address | address audit, PAL setup and update path |
| **Windows** | folders and disc images with special characters; controllers read every 4 ms by the window thread; clear messages when the game already runs or the folder is read only | laptop: controller 63 to 206 reads per second, worst gap 31.3 to 6.1 ms |
| **Bridge 178** | gamepads keep their player after a reconnect; the settings file keeps entries it does not know and is written through a temporary file; in-between frames Off / Interpolate / Extrapolate in the game menu | logic test with 20,000 random sequences; settings kept 0 of 2 before, 2 of 2 now |
| **Logs** | `[diag]` block at the start, `[health]` line every 10 s in play.log | present in every package library |
| **Launcher** | built on Ubuntu 22.04 (glibc 2.34 instead of 2.39), started in fresh Ubuntu 22.04 and 24.04, Debian 12 and 13, Fedora, Arch and openSUSE; more than 60 pictures per second switches the in-between frames on; direct AppImage start (#64); settings are read again after the game ends; update download without the 120 s limit and with progress; PAL game language row back; Play waits for a running update; restart after a self-update | update 1.6.5 and 1.5.5 to 1.6.6 and PAL 1.6.4 to 1.6.6 through the launcher's own code, saves kept |

## 21 December 2026: 1.6.5 AMD on Windows, scopes, doors

| Area | What changed | Checked |
|---|---|---|
| **AMD on Windows** | crash at the first picture (RX 7900 XTX report): the picture was copied without checking how many bytes the read-back delivered; an incomplete picture is now skipped for that frame | crash address mapped to `GSGpuBackend::Present` with a rebuilt 1.6.4 exe and its pdb |
| **Shaders** | specialised draw shaders only on Mesa (Linux AMD/Intel, Steam Deck); the driver thread-pool call is gone | AMD/Linux full test, specialised shaders still on there |
| **Mouse aiming** | a door, button or switch no longer snaps the view to the horizon (the game sets the pitch in one step of more than 20 degrees); a weapon change while zoomed lets go of the aim for a moment | simulated snap: old -31.7 to 0 degrees, new stays at -31.7 |
| **Widescreen** | Vintage Rifle scope in 16:9: everything outside the scope ring is black (the side parts are 3D and got narrower in 16:9) | Chicago start, picture before/after |
| **PAL** | Arcade League time limits at 60 Hz (#63): 41 more constants | 41 of 41 words in the PAL ELF, setup sets 781 instead of 740 |

## 21 December 2026: 1.6.4 Nvidia fix

| Area | What changed | Checked |
|---|---|---|
| **Nvidia** | specialised draw shaders off on Nvidia (the driver rebuilt them mid match: freezes up to 6 s, about a fifth less fps) | GTX 1050: 18 to 22 fps menu, freezes gone; RTX 3070 player: steady 60 |
| **Nvidia** | screen effect strips that read their own pixel read a small copy instead of a texture barrier (whole target was unpacked per strip) | 10 deathmatch pictures pixel identical |
| **AMD / Intel / Deck** | unchanged: both switches only on the NVIDIA driver | full test 35 of 35, 61.7 fps as before, pictures identical |
| **Steam Deck** | launcher stuck on Running without a window (#64): the AppImage's library path is removed before the game starts | game started with the AppImage library path: bridge and renderer load |
| **Start** | shader progress shown bottom left, shipped shader list (82), new variants that would hold up a frame are built at the next start | package check, bridge 176 |
| **Package** | update path 1.6.3 and 1.5.5 to 1.6.4 the launcher's way, saves kept | Linux, Windows laptop |

## 20 December 2026: 1.6.0 The Renderer Update

| Area | What changed | Checked |
|---|---|---|
| **Renderer** | PCSX2 GS removed, every picture drawn by our own GPU renderer (render targets, GPU rasterizer, depth test, blending, GPU textures); per draw specialised shaders built on a worker thread and remembered | Siberia 108 s route 1x to 6x; 4x lowest fps 25.1 to 59.9, GPU work 69 % less |
| **Smoothness** | checkpoint fast path removed (events up to a batch late), host sync to the display refresh, Wayland refresh rate through SDL | Siberia slow frames 7.5 % to 0.1 % |
| **Steam Deck** | GPU screen effects, finished picture picked up one frame late | 1x average 54.6 to 59.9 fps, worst 32 to 58 |
| **Input** | Esc pauses in a level (unbound Esc acts as Start) | package build |
| **Held back** | FOV slider and fit any screen (21:9, 32:9) hidden, FOV fixed at 60, saved fit mode becomes 16:9 | package test: old field_of_view=90 ignored |
| **Notice** | one-time message on the first start about the new renderer | marker file per config |
| **Package** | bridge 174 (Linux glibc 2.34, Windows), runtime CPU tiers, profile guided build | full test 35 of 35, setup from the USA disc |

## 4 December 2026: 1.5.0 The Rework

| Area | What changed | Checked |
|---|---|---|
| **Rundown** | every system checked against PCSX2 (graphics, timing, CPU, sound, input, game content); features as switchable layers | 10 story levels vs PCSX2, 45 Arcade League matches, 19 of 19 specials |
| **Co-op Story** | own main menu entry, host picks level and difficulty, direct start on every PC | 2 PCs online, 3 players local, PAL |
| **Multiplayer** | direct start into the match (about 11 s), USA and PAL in the same matches | 2 PCs, slow guest, USA/PAL both ways |
| **Online** | mouse and modern aiming turn smoothly in online matches, no black shapes in the sky, sound after the co-op start, Online+ feedback extras removed, co-op lobby passes level and settings to every PC | 2 PCs, 12,000 frames compared per player |
| **Radar** | PAL radar ring and dots together in 16:9 (PAL picture top), radar stays in one piece while its pulse grows | 250 frames USA and PAL |
| **Widescreen** | minigames (#43), skull icon (#51), mission text rows, PAL ultrawide | HUD 4:3 to 32:9, 30 of 30 stability runs |
| **Input** | stairs judder with mouse (#53, `TS2_BLICK_HALTEN`), crosshair always on (#54), mouse turrets (#48), modern pad with mouse (#32, #50) | 290 of 290 frames steady |
| **Graphics** | trilinear Forced only with texture packs, PCSX2 dithering default, health arc option only fades the arc, field of view fixed at 60 for now | PCSX2 comparison, 10 levels scanned USA and PAL |
| **PAL** | challenge limits at 60 Hz, online co-op full screen per PC, plays with USA in Multiplayer (story co-op same disc for now) | PAL regression and package gate 15 of 15 |
| **Performance** | IOP idle stepping, IOP fetch from RAM, RAM fast path, pacing yield on 4 cores or fewer, HUD/clear picture fast path | gameplay CPU 0.377 to 0.357 cores (Siberia, 2 cores) |
| **Launcher** | crystal logo and icon, Chicago and Planet X backgrounds in turn, saves in `savedata` (#52) | package check, setup from USA and PAL disc |

## 30 November 2026: 1.4.5.1 Hotfix: steady crosshair holds still

| Area | What changed | Checked |
|---|---|---|
| **Steady crosshair** (#46, #35) | also stops the view and weapon bob: the outputs of the bob function 0x2BADE0 (+0x188 up/down, +0x18C sideways) are held at 0 while it is on (`TS2_BOB_FIX=0` = off) | Siberia, 5 s standing still: camera height range 0.62 without, 0.0000 with steady crosshair |

## 30 November 2026: 1.4.5 Hotfix: lights, mouse aiming and lobbies

| Area | What changed | Checked |
|---|---|---|
| **GPU readbacks** (#45, #42) | back on (`HWDownloadMode=0`, as up to 1.4.2): TS2 tests lamp occlusion through the copied back frame, without it lamps and sparks shone through walls | Siberia route, same spots with both settings: the lamp behind the pillar is hidden again |
| **Mouse priority** (1.4.4) | slow mouse aiming (1 to 2 counts per frame) is no longer taken for sensor jitter: the counts of the last 16 frames are summed, jitter cancels out; the pad only takes over while its stick is moving | regression suite |
| **Steady crosshair** (#46) | works with the classic controller setup too | regression suite |
| **Online lobby** (#47) | a new lobby starts as Deathmatch | |
| **Online match setup** | runs at normal speed on every PC (no fast forward), so slower guests reach the match | host plus a guest on 2 cores |

## 30 November 2026: 1.4.4 Hotfix: controller aiming and scopes

| Area | What changed | Checked |
|---|---|---|
| **Modern pad aiming** (#41) | the right stick takes over while a captured mouse only jitters (under 3 counts per frame, no real move for 0.5 s); a real mouse move takes control back (`TS2_PAD_VORRANG=0` = old rule) | real controller path with a mouse jittering 1 count per frame: before the stick did nothing, now it turns the view |
| **Launcher settings** (#41) | switches saved as `true`/`false` by older launchers are turned into `1`/`0` when the launcher opens (the game read `true` as off) | |
| **Scope stick** (#41) | dead zone and curve work on the length of the stick push, the direction is kept: diagonals no longer snap to an axis (`TS2_PADZOOM_RADIAL=0` = per axis) | scope at 56 % on both axes moves the crosshair evenly on both |
| **Scope panning** (#21) | classic gamepad aim: curve instead of a flat slow-down, from about 90 % the view turns at the edge like the original | 84 % stick turns the view like the original; regression case `padscope` |
| **Scope red dot** (#21) | compared with the original in PCSX2: the red dot shows where the shot goes and moves with the sway; the port draws it in the same place | PCSX2 (software and Vulkan) against the port, same spot in Siberia |
| **Steady crosshair** (#35) | the launcher saves the switch (the key was missing from its list) | launcher keys checked against the settings it shows |
| **Steam Deck launcher** | controller navigation rebuilt: every control reachable, scrolling, right stick scroll, L1/R1 pages, L2/R2 option tabs, button hints | |
| **PGO** | the profile now also covers the PAL disc | over 99 % of the functions match on both discs |

## 30 November 2026: 1.4.3 Online and performance

1.4.2 was never released on its own, everything below is in 1.4.3.

| Area | What changed | Checked |
|---|---|---|
| **GPU readbacks** | the frame is no longer copied back from the graphics card every frame (`HWDownloadMode=2` by default) | screenshots compared, no visible difference; 0 readbacks per frame instead of 0.86 |
| **Auto resolution** | starts at 4x at most on 1080p, 2x on the Deck; faster step down, the step is remembered; Weak PC preset | |
| **PGO** | the player build (USA disc, PAL follows) uses a profile recorded from story, deathmatch and sniper runs (LLVM 22, same version as the shipped compiler) | story route, 2 cores, unpaced, 3 runs each: 231 to 236 FPS without, 261 to 262 FPS with the profile |
| **Runtime** | shorter fog and frame tracking checks, VU1 statistics only with `PS2X_MTVU_STAT=1`, test logs off by default | regression suite |
| **PAL timer** (#33) | the remaining 50 Hz time math in the PAL code (challenge result times) uses 60 Hz | PAL setup |
| **Stairs** (#38) | mouse aiming stays smooth on stairs | |
| **Steady crosshair** (#35) | option to turn off the aim sway, mouse and modern pad | |
| **Steam Deck** (#34) | D-pad zoom off in the pause menu; launcher fully usable with a controller | |
| **Packages** | every package is checked part by part against the current sources before it can be finished (bridge, launcher, profile, tables, scripts, runtime, privacy) | |

## 29 November 2026: 1.4.2 Online (released as part of 1.4.3)

| Area | What changed | Checked |
|---|---|---|
| **Online+ lobby** | Quick Match, Server Browser, Create Game and Gateways in the Online+ menu; lobby with character select, match settings per mode, mode vote and map vote; match start without menus in the background; late join for the next round, spectating when full; nickname instead of an account | lobby, votes, late join and results run after run with 4 copies of the game, some with added lag |
| **Online Story co-op** | up to 4 PCs, every player with a full screen of their own, cutscenes on every screen | 2 and 4 PCs on all 10 missions, 0 desyncs |
| **Co-op spawns** | players 3 and 4 start next to players 1 and 2 on every mission (Chicago: player 4 beside player 2, the crates block the front) | every mission with 4 PCs, checked by picture |
| **Co-op grey block** | the hidden views of the other players are kept inside their one-pixel clip rectangle; before, some of their geometry got a full screen rectangle and covered part of your view | 2 and 4 PCs |
| **Gateways** | official EU gateway built in; gateway list in the launcher and the game; one-button gateway in the launcher; `ts2-server` with lobby and stats | fresh installs from USA and PAL discs, Windows and Linux, over a real internet gateway |
| **Launcher** | Start Online+ goes straight to the server browser | |
| **Steam Deck** | default internal resolution 2x instead of 3x (only when the player has not picked one) | |
| **Updates** | the update sets the game up again by itself, saves and settings are kept | update files checked file by file |

## 20 November 2026 — 1.3.0 Crystal Cut

| Build | What changed | Result |
|---|---|---|
| `pc318`–`pc428`, `pal001`–`pal041` | **PAL support:** the European disc recompiled and brought to the USA state, 60 Hz timing (723 values), English by default, shared saves, cross-region online, region-aware setup | 6/6 regression on both discs for every build |
| `pc341`–`pc399` | **restored content:** Consultant, 25 extra characters (list moved to `0x9000`), 9 extra Arcade maps (list moved to `0x6800`), One on One, Thief teams, Flame Tag/Virus maps, Gothic tiles, Extended Easy, Skating cheat, weapon names, missing-file delivery (Desert Eagle texture), Bignose voice set | checked from the menu with screenshots, both discs |
| `pc373`–`pc381` | **128 MB guest RAM:** heap moved above 32 MB, runtime masks follow `PS2_RAM_SIZE` | Spacestation and Robot Factory load; same frame rate |
| `pc400`–`pc424` | **MapMaker Story co-op** (player count hook at the level start, start chooser hook) and **story enemies** (Molly, Sally, Marco, Reaper) | split screen with shared objectives on all three story maps, USA and PAL |
| `pc425`–`pc428` | story enemy limit setting; Bignose voice on by default; **research bone-tree guard off by default** (it skipped real skeletons: empty character previews and garbage polygons in some builds after pc381) | 12/12 regressions, character select and long matches checked by picture, release package played before hand-over |
| bridge r125 + launcher 124 | Crystal Cut tab (switch for every restored piece, presets, profiles), menu key setting (ESC no longer opens the menu), same options in the launcher | Linux and Windows CI |

## 16 November 2026 — 1.2

| Build | What changed | Result |
|---|---|---|
| launcher 1.2.1 | **updates:** pop-up at start (update now, play first or later), green play button while an update waits, every step shown with progress (save backup, download with size, speed and time left, check of every file, install), done message with Start Game. The game is linked again only when an update replaces files it is linked from (`app/src`, `app/prebuilt` ...); a build older than those files is found at start and offered for relinking. Headless `--update-online` and `--status` for tests | Windows lab: real online update 1.1.0 → 1.2.0 from GitHub (delta 8 MB, 9 s, saves kept, launcher replaced, no update left afterwards); stale check on Linux (fresh build = no relink, touched source or runtime = relink) |
| `pc229`–`pc233` | **weapons with mouse aiming:** the weapon in the player's hand is read from the game (player `+0x584` → gun object `+8` = index into the game's model table; all 30 weapons by name). Sniper Rifle and Vintage Rifle never get the permanent aim mode, their scope opens and closes with the zoom key only. **Tap to scope:** a tap on the zoom key opens the scope, a second tap closes it, holding still works. Weapon slot of a scope weapon is remembered per player. Every weapon change is logged with the weapon's name | new regression case `scopetap` (tap opens, still open 1 s later, second tap closes); regression 6/6; Arcade: all 10 weapon sets played under the mouse layer, start weapons recognised |
| `pc234`–`pc237` | **Online+ scoreboard:** a bot that dies within half a second after the player's hit counts as the player's kill (the game's own kill counter did not always move, the kill showed as a suicide); own kills seen by the hit detection fill the scoreboard when the counter stays. **Auto-aim option** for mouse aiming (off by default) | regression 6/6; own kill attribution not yet confirmed in a scripted match |
| `pc238` | **Online+ hit detection spread over 30 frames** instead of one 23 MB scan twice a second (possible short hitches in Online+ matches) | regression 6/6; reference run: same figures found, 0.2 ms per frame instead of a 3 ms spike |
| bridge | **stronger hit feedback** in Online+: hit and kill markers bigger, thicker and longer on screen, louder hit sound; auto-aim option (bridge option 34) | Linux and Windows CI |
| launcher + packages | launcher: "Auto-aim (mouse)" switch; setup: the link step writes a line every minute while linking (issue #4, setup stopping at 68 %); update files (full and delta against 1.1.0) are built with every package | Linux: fresh setup from the package, both editions start; link time logged |
| `pc241`–`pc244` | **optional cheats** for single player and split screen (off by default, off in Online+ and while connected to an online server): infinite health and armor (value := max every frame), infinite ammo (wrapper around the reload function `0x2DBBD0` puts the reserve back). **Aim field of view:** the game's weapon table (`0x4C3818`, 0x240 bytes per weapon) holds the field of view used while the aim mode is held (S47 40°, Sniper 17°, Vintage Rifle 10°, no zoom 60°); while only the port holds the aim mode it is set to 60, the zoom key restores it (S47 stayed zoomed in after a pickup, issue #5). The scope flag (`+8`, bit 0x20) is read from the same table | health 2.00 → 0.12 without, stays 2.00 with the cheat; armor stays at max; reserve 60 → 53 → 46 without, put back with the cheat; S47 log shows 60/40/60 around a zoom key press; regression 6/6 |
| bridge | Steam Input hybrid layouts (issue #5): only aiming with the right stick releases a captured mouse, the mouse is captured again after the menu, on the Steam Deck the first mouse movement captures it; cheat switches in the in-game menu | Linux and Windows CI; checked by hand on the Steam Deck |
| setup | link step: unchanged first try with a 15 minute limit, then one automatic second try on a single core (issue #4) | Windows laptop: forced second try built the game in 237 s; normal setup of the finished package through the launcher: first link try 80 s, story run 57 FPS |
| launcher | **Steam Deck:** the launcher also ships as `TS2-Launcher.AppImage` with its own WebKitGTK (SteamOS has none, the launcher never opened there); `TS2-Recomp.sh` uses the small launcher when WebKitGTK is installed, otherwise the AppImage (without FUSE it unpacks itself), otherwise its own dialogs; `TS2-SteamDeck.sh` opens the launcher in Game Mode too (`TS2_DIREKT=1` starts the game directly); the launcher finds its folder and replaces itself correctly when it runs as an AppImage | started in a clean environment without WebKitGTK (the small launcher reports the missing libraries, the AppImage opens); a test update installed through the running AppImage (`--update-from`) replaced it, kept the saves, made the backup, and the new one opened with the old file cleaned up; Steam Deck checked by hand |
| launcher + setup | **settings in sync:** the launcher reads the settings file again after the game exits and when its window gets the focus back (changes made in the in-game menu were not shown and could be overwritten by the next save in the launcher; reported on recomplauncher.com); unsaved changes in the launcher stay. **Link step, three ways** (issue #4): 1. unchanged, 15 minute limit; 2. stop leftovers of an aborted setup (zig.exe / first-stage exe from this folder, they can keep the Zig cache locked), fresh Zig cache, one core; 3. Zig cache and output in the system temp folder, then moved into place. `TS2_LINK_START=<n>` forces a way for tests | settings: test of the reload logic (game menu change shown, unsaved launcher change kept, nothing while the game runs). Link ways: each forced on Linux (package job) and on the Windows laptop with a full setup and a play run, way 2 with a leftover zig.exe running |
| launcher + start script | **incomplete package:** before the setup the launcher and `TS2-Recomp.sh` check that the setup script and the bundled compiler are there and say "the package is incomplete, download it again" instead of failing silently (a Steam Deck user had a folder without `first_setup.sh`) | start script without `first_setup.sh`: message shown |
| `pc246` | **turrets with mouse aiming** (issue #6): on a mounted gun (weapon entry without a hand model, model -1 in the weapon table) the mouse layer no longer holds the aim mode or sends its press edge; the character got off the turret right away. `TS2_GESCHUETZ=0` = old behaviour | regression 6/6, no false detection in the test routes; checked by hand on a turret |
| `pc247` | **turrets steered with the mouse** (issue #8): on a turret the game turns through the right stick, not through the player's view angles; the mouse movement is turned into right stick input there (runtime `g_ps2xPadRStickSetzen`), modern gamepad aiming gives the right stick back to the game on turrets. **Cutscenes:** in the game the camera *(0x59DB7C) +0x27C sits exactly on the player position +0x1A0, in cutscenes elsewhere (measured in the Siberia intro); the mouse layer pauses there, so no crosshair, aim mode or view writes (`TS2_SEQUENZ=0` = old behaviour) | regression; intro cutscene without crosshair, gameplay with crosshair; turret checked by hand |
| launcher | **AppImage environment:** AppRun sets `PYTHONHOME`, `PYTHONPATH`, `LD_LIBRARY_PATH`, `PATH`, GTK/GIO paths into the AppImage; the setup's system python then failed ("Failed to import encodings module") on the Steam Deck. Everything the launcher starts (setup, game, server) gets the environment without the AppImage entries | setup through the AppImage in an environment without WebKitGTK: no AppImage variables, python starts; Steam Deck checked by hand |
| `pc254` | **zoom stuck after the sniper rifle:** the scope lock of the mouse layer ended only on a D-pad weapon change and the "scope slot" memory used player `+0xD48`, which is the weapon class (several weapons share it); after the Sniper Rifle the S47 and other weapons zoomed in when aiming. The lock now ends with every weapon change (held model changes), the slot memory is off (`TS2_SCOPE_SLOT=1` on) | regression 6/6; Arcade: 10 weapon sets with zoom, fire, weapon change and zoom again, no zoom without the zoom key |
| `pc255` | **sniper scope like the original:** compared with the original game in a full PCSX2 (same input script, same frames): through the scope the port was about 15 % brighter and milky, on 16:9 and wider screens the edges showed strips of an older frame (a shifted, doubled picture). Cause: the game's motion trail pass (removed by default) is part of the scope picture, and the scope option "clear" filled the edges itself. The trail pass now stays while the scope shows, "clear" gives the original picture (only "extra clear" changes it) | scope brightness 53 (original 56, before 64); outside the scope the same as the original within 1-2 of 255; regression 6/6 |
| start script (Linux) | **vkBasalt crash:** with the effect presets "Clear" or "Cinematic" the colour table path was written into the vkBasalt config, which splits values at spaces; in a folder like "Time Splitters 2" vkBasalt failed and took the game down at start. The table is copied next to the config | game folder with spaces: starts with the preset |
| `pc270`–`pc279` | **Temporal Uplink map** (issue #12): the game draws the uplink map (view cone, player dot) as 2D sprites into the top of the picture buffer (x 192-374, y 0-182) and then uses that area as the texture of the device screen; the widescreen HUD squeeze moved the dot away from the cone. While the player holds the uplink (weapon model 1058) packets in that area keep their place (`TS2_UPLINK_FIX=0` = old behaviour); checked against the original in PCSX2 at the same frame. **Weapon change** (user report): from the pistol to the Sniper Rifle the scope came up at once, the permanent aim mode of the old weapon was still held; it now pauses for 45 VBlanks on every weapon change (wheel input, new held model, or the player's weapon switch state +0x574 leaving 1, which also catches the automatic switch after a pickup; `TS2_WECHSEL_PAUSE=0` = old behaviour). **D-pad zoom** (Steam Deck video): D-pad up/down zoom in steps while the aim mode is held, so with the permanent aim mode a touch while cycling weapons zoomed the AK in; they now only reach the game while the zoom key is held (`TS2_DPAD_ZOOM=1` = old behaviour) | uplink dot under the view cone like the original; regression 6/6 |
| `pc280`–`pc282` | **AK stayed zoomed in after cycling weapons** (user report, PC and Steam Deck): during the weapon change pause the aim field of view in the weapon table went back to the original (AK 40 degrees) and the game took it as the target when the aim mode came back; the table now follows the wanted permanent aim mode. Probe logs for the Siberia dam twin gun (`[waffe]`, `[kamera]`) | AK checked by hand on the PC; regression 6/6 |
| `pc266`–`pc269` | **clear picture** (issue #9, double image and streaks at higher resolutions): the game lays a stretched copy of a small part of the frame over the screen (haze overlay); upscaled it reads as a second, shifted image, worst while turning. Off by default now, new switch "Original haze overlay" under Picture (bridge option 0; the "Original" preset keeps it on). The frame self copy (64 px strips, UV = XY + half a texel; exact on the PS2, which samples at the texel corner) is drawn congruent (`TS2_VERSATZ=0` = original). Checked first: every documented PCSX2 setting for this game and for TimeSplitters Future Perfect (half pixel offset 0 to 5, native scaling, round sprite, skipdraw) and the port's own filters and sharpening change the still picture by less than 1 of 255. **Zoom sensitivity** (issue #13): mouse turn speed follows the real field of view while zoomed (camera `+0x324`, tan ratio), the zoom sensitivity setting stays a factor on top | turning in Siberia: ghost copy of the rock face gone; regression 6/6 |
| `pc248` | **mouse stopped after healing** (issue #8, Neo Tokyo): the mouse layer only counted the player as alive while health was at most the maximum; health above the maximum (healed by a character) switched the mouse off until the next hit. Upper bound relaxed | regression 6/6 |

## 14 November 2026 — 1.1.0

| Build | What changed | Result |
|---|---|---|
| `pc226`–`pc228` | **mouse aiming:** the permanent aim mode gets a press edge when it starts (level start, respawn, weapon change), the view scale stays at its normal value without a zoom key (S47 no longer zoomed in); **HUD:** wide effects that reach beyond the screen are not taken for a menu; Windows: the game exports the high-performance GPU hints | regression 5/5 on each build; Windows laptop: story run on the GTX 1050 |
| `pc225` | **VU1 opcode map of the EFU group corrected:** ESQRT `0x78`, ERSQRT `0x79`, ERCPR `0x7A`, WAITP `0x7B`, ESIN `0x7C`, EATAN `0x7D`, EEXP `0x7E` (four were on the wrong index), latencies to match; division by zero in the EFU reciprocal and EATAN follows the hardware. The game's sprite program (rotation by sin of the particle angle) was affected | impact smoke is a soft puff, debris has its size, the white haze in Siberia no longer pulses (brightness spread over 6 frames at 6×: 9–16 → 1.1); story diff against PCSX2 4.1 → 2.2; all 130 opcode entries compared with PCSX2 |
| runtime | **particles in 16:9:** depth-tested textured packets (snow, sparks, debris, smoke) are no longer treated as HUD; effects on screen no longer move the HUD | Siberia tunnel and outdoors, 16:9 |
| bridge | "Auto" internal resolution is the default and its frame rate guard also steps down on PCs that never reach 60 FPS; Windows picks the high-performance graphics adapter and logs it; raw mouse input on Linux; zoom key no longer skips a level; English default for menu and log messages | Linux and Windows CI; laptop: 58 FPS at 4× on the GTX 1050 (was 14–30 on the Intel chip) |
| launcher + packages | new launcher (setup, settings, news, updates; source in `launcher/`); switches write `1`/`0`; edition switch always on the start page; update download without a time limit; `WebView2Loader.dll` shipped; long-path prefix removed for the Windows setup; start falls back to the Windows default graphics card if the fast one fails; Windows: language follows the choice, `-Setup`/`-Play` work again (a byte-order mark behind the file header broke the parameters); saves in `savedata/` at the top level, old saves are moved once; `.bat` opens the launcher | Linux: fresh setup from the package, both editions start; Windows 11 laptop (GTX 1050): setup without dialog, story run through Direct3D 11 |
| tools | Windows test lab (`tools/winlab`): the Linux PC hands packages to a Windows machine in the LAN, which sets up, plays a scripted route and sends logs and screenshots back | used for the 1.1.0 Windows run |

## 11 November 2026 — 1.0.1

| Build | What changed | Result |
|---|---|---|
| bridge | **Windows exit at start (`0xC0000409`) found and fixed.** Reproduced on a clean GitHub Windows runner (Vulkan via lavapipe, D3D11): the CPU, pump and texture-replacement worker threads were still joinable `std::thread`s when the DLL unloaded, so the C++ runtime called `abort()`. Threads are detached and the process ends with `TerminateProcess` after flushing. PCSX2 data in `%APPDATA%\ts2-recomp\pcsx2` instead of `Documents\PCSX2`. `build\bridge.log`: every start step plus module+offset of any crash | runner: Vulkan, Vulkan with raylib first, German menu, D3D11 – all exit 0; package under Wine: setup, Siberia to the sniper zoom, 59.94 FPS |
| bridge | PCSX2 messages "patches.zip" and "Controller 1 has no input bindings" removed during the first seconds (they do not apply to the port) | Linux and Windows CI |
| `pc125`–`pc129` | **sniper scope in 16:9:** part of the scope frame was classed as a screen copy (texture base inside the render target although the primitive is untextured) and was not squeezed while the rest was – doubled frame and light stripes. Untextured sprites (crosshair lines, health bars, scope shading) are now treated as 2D; `PRMODECONT`/`PRMODE` respected; vertices on the screen edge stay on the edge | zoom frame, crosshair and bars line up; 4:3 unchanged |
| `pc130`–`pc134` | **HUD at the 16:9 edges by default** (`TS2_HUD_RAND=0` for the old centred layout). The 2D packets of a frame are merged into blocks; in the next frame a block moves to the screen edge only if it is narrow and lies in the left/right third – ammo, timers and counters move, multi-packet texts stay together. Not in menus, loading screens (no 3D scene) or while the scope is up; full-width untextured strips (buffer clears) and edge strips (split-screen frame) are never squeezed | all 10 story levels, menus, loading screens, story co-op split screen and the scope checked in 16:9 |
| `pc139`–`pc143` + launcher | **Windows on real PCs:** setup works without OpenGL (raylib 5.5 called OpenGL after a failed window; the runtime now probes first), the graphics hand-over file moved from `/tmp` (= `C:\tmp`, missing on Windows) to the system temp folder, exit code 3 when the graphics cannot start so the launcher can switch renderer; the launcher starts with Direct3D 11 (Vulkan as fallback) | Windows VM: full setup; tester PC (RTX 3060 Ti): story level 1 played through, 59.9 FPS, ~30 min without errors |
| packages | Windows FFmpeg DLLs optional (`TS2_WIN_FFMPEG=0` saves ~55 MB, without F8 recording); default unchanged | |

## 10 November 2026 — 1.0.0

| Build | What changed | Result |
|---|---|---|
| **1.0.0** | **Release for Linux and Steam Deck** (Windows package held back: the final build exits at start on a real PC, see [WINDOWS_PORT](WINDOWS_PORT.md)). Online multiplayer with in-game server browser and bundled `ts2-server`, mouse and keyboard play, settings menu in the game's style with a language switch (launcher too: "Language: English", `TS2_LANG=en|de`, fixes the first issue), F8 video recording (FFmpeg 8 libraries bundled on both platforms), F7 free camera (horizontal), runtime `pc118` | Linux: fresh-user setup and play with PCSX2-GS 59.9 FPS, recording from the package verified; Windows: full chain under Wine (setup with the package's own python, two-pass build, Siberia at 59.94 FPS, recording), one real-hardware round (rc4) |
| bridge | **Settings menu redone for TS2:** the game's palette (deep blue, cyan lines, green highlights), English by default with a language switch (Auto / English / Deutsch, setting `sprache`), sections instead of a wall of hints, footer that stays put, scrolling content. SotC leftovers removed (the "pick 60 Hz in the game options" hint, a PAL preset that set 50 Hz). Linux-only post effects hidden on Windows | builds on Linux and Windows CI; before/after screenshots in the PR notes |
| bridge | Windows mouse capture: absolute Raw Input motion (VMs, Remote Desktop, tablets) converted to deltas; cursor clip re-applied after a window move or fullscreen switch; numpad, Home/End/PgUp/PgDn/Insert and layout characters (umlauts, punctuation) bindable with readable names | CI green |
| `ts2-server` | **hardening** before public servers: OS-random session tokens, 64 connections / 4 per address, 600 packets/s and 1 MiB/s per player with flood kick, 32 streams per player, server-list query capped at 40/s (no UDP reflector), `NOMINMAX` for MSVC; hardened systemd unit; security model in [server/README](../server/README.md) | flood test: attacker kicked in <1 s, 120 packets/s stays; same test passes on a real Windows runner |
| CI | new **windows-smoke** job on a clean Windows runner: builds `ts2-server` with MSVC and exercises it, loads `libps2xgs.dll` from the last bridge build and checks its exports and dependencies | green; found the `max` macro build break |
| test | **Windows package under Wine, the full chain:** rc6 extracted fresh, `einrichten.py` with the package's own `python.exe` (disc check, extraction, analyzer and recompiler `.exe`, VU1 decode with the pass-1 exe without the GS bridge), two-pass build, then play | menus and Siberia 11 000 ticks at 59.94 FPS, VU1 program recognised, mouse deltas applied; only `zig.exe` itself cannot run under Wine (Wine's `NtLockFile`), so the compile step used the same Zig on Linux |
| bridge + `pc118` | **Video recording (F8)** through PCSX2's GSCapture: internal resolution, 59.94 fps, sound, x264; finished cleanly on quit. CI now ships FFmpeg 8 libraries in both bridge packages. **Free camera (F7)**: player position found by RAM diff (`+0x1A0`, forward = sin/cos of yaw); flies horizontally with mouse + WASD while game input is frozen; height still floor-snapped (open) | 4× capture in real time (781 frames / 780 VBlanks, AAC); flight verified by position dumps and screenshots |
| test | story levels 2–10 sweep, see 9 November | 10/10 |

## 9 November 2026 — online and Windows

| Build | What changed | Result |
|---|---|---|
| `pc107` | **online play:** the game's network backend (sockets, broadcast, ping) goes to a `ts2-server` through a virtual LAN (TCP + UDP relay); the DEV9/network modules are emulated. Recompiler: COP0 `Count` runs at the real 294.912 MHz. It used to be frozen, which stopped the game's network flush timer, so the joining copy never sent anything. Details in [ONLINE](ONLINE.md) | first online match: lobby with 2 players, Deathmatch on Mexican Mission; Siberia run still 59.9 FPS |
| bridge | in-game server browser (menu tab *Online*): community list, UDP query with ping, player count, password, favourites, direct address | builds on Linux and Windows CI |
| `pc108`–`pc112` | **mouse and keyboard play.** Mouse look writes yaw/pitch straight into the game's player object (the layout matches the GameCube Mouse Injector; the PS2 addresses came from RAM diffs of a stick-turn replay). While the mouse is captured the game's aim mode is held, so the original crosshair is used and shots land where the game itself aims. Free key/mouse binding in the Controls tab (click a field, press a key; saved live), zoom on hold, zoom sensitivity, invert. **Windows fixes from the first real-PC test:** 64-bit seeks and Unicode paths for the 4.3 GB disc image (`long` is 32-bit on Windows, so everything past 2 GB was unreadable), 1 ms timer resolution (`timeBeginPeriod`, otherwise the 60 Hz pacing runs at the 15.6 ms scheduler tick), unbuffered log, VU1 decoding during setup without the GS bridge, launcher re-asks for a moved disc image | mouse replay in Siberia: 66° turn and 24° pitch applied exactly, bullet hole in the crosshair; Windows package exe from the player's own build runs under Wine at 59.94 FPS and finds `L_103.PAK` past the 2 GB mark |
| `pc113`–`pc114` + bridge | **mouse play after the first hands-on test.** The crosshair no longer springs back to the centre: the game's crosshair offset is pinned to 0 every frame, so the original aim-mode reticle stays exactly where the shots land. The "magnet" while walking was TS2's own *auto lookahead* (pitch pulled towards the horizon, up to ~1°/frame); the mouse now owns the camera and undoes that drift, while big changes such as recoil are kept. Bindings redone as a PC shooter and versioned, so a layout saved by an earlier build is replaced: `W A S D` move, left mouse fire, right mouse zoom (hold), middle/`Q` secondary fire, `E`/Space use, `R` reload, `C`/Ctrl crouch, Shift aim mode, wheel/arrows weapons, `P`/Enter pause, Tab select. The keyboard was ignored while a gamepad was plugged in but idle; it isn't any more when the mouse is captured | Siberia replay: pitch held at −35.5° through 10 s of walking (was pulled to 0°), bullet hole in the crosshair; CI green on Linux and Windows |
| test | **Story levels 2–10 stability run** (`pc114`): each level selected through the real menus, Normal difficulty, ~6 min of scripted walking, turning, shooting, aiming, crouching and weapon switching. All nine load, render and play; where the script gets the character killed, the Game Over and Status screens work too | 9 × 22 050 ticks, 59.94 FPS each, 0 hangs, 0 aborts, 0 asserts |
| `1.0.0-rc1` packages | Linux and Windows release candidates with online play, server browser and `ts2-server`. The release test caught a regression: the Linux bridge from CI no longer shipped `libpcap.so.0.8` / `libjpeg.so.8`, so the game fell back to the built-in renderer (SteamOS has neither soname). The CI job copies both again | Linux, fresh user: setup 3:00 min, Play 59.93 FPS with PCSX2-GS (3× upscale), 0 missing libraries, `ts2-server` answers the browser query in 0.1 ms. Windows under Wine: see below |
| Windows | network layer and `ts2-server` on Winsock; Windows bridge DLL from GitHub Actions with the VC++ runtime; Windows package (launcher, embedded Python, Zig, prebuilt runtime); screenshot paths with backslashes for PCSX2's `\\?\` paths. Details in [WINDOWS_PORT](WINDOWS_PORT.md) | package-built game under Wine: 59.94 FPS, menu input, screenshots |

## 8 November 2026 — release package

| Build | What changed | Result |
|---|---|---|
| `v0.9.9` package | **recompiler fix:** `blez/bgtz/bltz/bgez` (+ likely/link forms) tested only the low 32 bits instead of the whole 64-bit register. Wrong for 64-bit values: soft-float doubles (`1.5 − 2.25 = 15.25`), `printf("%f")` garbage. 1,691 branch sites corrected. Possible cause of script events not firing | `printf("%f")` 9/9 values exact (was 3/9); Siberia run 59.94 FPS, no hang |
| `v0.9.8` package | turret hang, second half: newlib's allocator (`malloc`, `free`, `_malloc_r`, `_calloc_r`, `_realloc_r` …) was replaced by runtime stubs with an empty heap, so every `malloc` still returned NULL in v0.9.7. `filter_stubs.py` now keeps it as the game's original code (malloc → sbrk → `EndOfHeap`, as on the PS2) | recompiled: 0 allocator stubs left; Siberia run 59.94 FPS; fresh-user setup + Play |
| `v0.9.7` package | **Siberia turret hang fixed.** The hang report showed newlib `printf("%f")` looping in `__lshift` because every libc `malloc` failed: `EndOfHeap()` returned 0 instead of the stack bottom (`0x01FF0000`) after `SetupHeap(end, -1)`. Kernel heap end now follows the PS2 kernel. Hang report counts real frame flips (no false alarms during loading). Details in [FINDINGS](FINDINGS.md) | 155 s Siberia run, 59.94 FPS, 0 false hang reports; `EndOfHeap` = `0x01FF0000` |
| `v0.9.6` package | diagnostics for the turret hang (Siberia, mounting the gun before the helicopter): a built-in hang report writes the EE thread/semaphore state and the host call stacks (with function names, the package binary keeps its symbols now) to `build/spielen.log` when no new frame appears for 8 s; every session records the gamepad input to `build/eingaben_letzte_sitzung.txt` (`TS2_EINGABE_WIEDERGABE=<file>` replays it) | fresh-user setup + Play 59.9 FPS; forced report resolves 36k symbols |
| `v0.9.5` package | PC play test: "29.99 FPS", ghosting. PCSX2 skipped every second frame as a duplicate because the bridge never reported display-register writes; fixed, real 60 FPS on screen. The ghosting is the original game's frame blending (same in PCSX2); new menu option to turn it off, off by default. Details in [FINDINGS](FINDINGS.md) | fresh-user setup 3:40 min + Play: 59.95 FPS `[P]`, 16.7 ms per presented frame (was 33.3); Siberia turn without ghost images; max glibc 2.34 |
| `v0.9.4` package | first Steam Deck play test: low FPS, desktop mouse cursor over the game, random weapon switches. Steam's desktop layout sends keyboard/mouse events next to the gamepad; while a pad is active (input in the last 1.5 s) keyboard key-downs are ignored except F9–F12. The cursor is hidden in game (X11 blank cursor, Win32 `WM_SETCURSOR`). Steam Deck is detected (DMI board vendor `Valve` or `SteamDeck=1`) and defaults to 2× upscale without FXAA; the ini still overrides | fresh-user setup 3:30 min + Play: 59.9 FPS, title screen bit-identical to v0.9.3, max glibc 2.34 |
| `v0.9.3` package | third Steam Deck test: the GS bridge needed glibc 2.43 (built on a bleeding-edge host), so SteamOS fell back to the plain renderer. The bridge is now built on Ubuntu 22.04 in GitHub Actions (`.github/workflows/linux-bridge.yml`, glibc 2.35, clang 17, PCSX2's own runner dependencies) and ships its libraries; `release_bauen.sh` aborts if any file needs more than glibc 2.35 | package: max glibc 2.35, 0 AVX-512; fresh-user setup + Play on the dev PC, 59.9 FPS |
| `v0.9.2` package | second Steam Deck test: "Play" did nothing. On a fresh install there is no settings file yet, and the start script (`set -euo pipefail`) stopped silently while reading it. Fixed; the launcher now shows an error if the game exits right away, and every start writes `build/spielen.log`. The release test now runs setup **and** the launcher's Play path with an empty user config | fresh-user test: setup 3:17 min, Play starts the game, 59.9 FPS |
| `v0.9.1` package | first Steam Deck test failed: the recompiler tools and the GS bridge in v0.9.0 had been built for the build machine's CPU (x86-64-v4 / AVX-512). Now: bridge built with `DISABLE_ADVANCE_SIMD=ON` (PCSX2 picks SSE4/AVX2 at runtime), recompiler tools and libpcap built with Zig for baseline x86-64, and `release_bauen.sh` refuses any file that needs more than x86-64-v3 | 0 AVX-512 instructions in the package; Zig-built recompiler produces byte-identical C++; fresh setup 3:00 min, title screen bit-identical, 59.9 FPS |
| `v0.9.0` package (zero-install) | bundled compiler: Zig 0.17.1 (clang 22) trimmed to Linux x86-64; runtime, IOP, raylib and a minimal static FFmpeg (MPEG-1/2 only) prebuilt; only the code generated from the player's disc is compiled locally (`lokal_bauen.py`, parallel, reuses objects) | needs nothing but `python3`; setup 3:12 min incl. first-time libc++ build; result depends only on glibc; title screen bit-identical to the gcc build at the same tick, 59.9 FPS |
| `v0.9.0` package | Linux release with launcher: pick ISO → SHA-1 check of `SLUS_203.14` → extract (pure-Python ISO9660) → recompile → two-pass build (VU1 microcode decoded by the runtime itself, then compiled) → play | fresh install from the 28 MB archive in ~4 min; generated C++ byte-identical to the dev tree; boots at 59.9 FPS |
| `pc078` | `ts2_override.cpp` Windows-ready: Linux-only debug tools behind `__linux__`, `localtime_s` on Windows | Linux build unchanged (59.9 FPS); override passes a MinGW-w64 syntax check |
| `pc077` | hotkeys F9 FPS · F10 turbo · F12 screenshot (F11/Alt+Enter fullscreen stays); runtime prepared for a Windows build (`LoadLibrary` shim, `std::filesystem` paths) | runtime + IOP pass a MinGW-w64 syntax check (85 of 86 files; `MPEG.cpp` only needs Windows FFmpeg headers) |

## 7 November 2026 — day one

| Build | What changed | Result |
|---|---|---|
| `pc001`–`pc008` | recompiler fixes for TS2's single monolithic ELF, code-pointer scan, VU sections hidden from the EE decoder | the executable boots, IOP modules load |
| `pc009` | original `sceGsSetDefLoadImage` instead of HLE (wrong struct layout) | **first picture**, 22.5 FPS |
| `pc011` | VU1 microcode compiled to C++ (`vu1rec.py`) | 50.6 FPS |
| `pc023` | GS→EE downloads (VIF1 `DIR=0`) through the bridge | no more hang on GS read-back |
| `pc025` | original libgraph display/draw environment | full frame, display registers identical to PCSX2 |
| `pc026` | DualShock 2 pressure order, fresh memory card per test run | correct L1/R1/L2/R2, reproducible tests |
| `pc027` | original `fread`/`vsprintf` | config parsing works |
| `pc029` | real `SDRDRV.IRX` instead of `sceSdRemote` HLE | level sound banks reach SPU2 |
| `pc032` | original libm under exact EE-FPU emulation | **in-game for the first time** (level start no longer hangs) |
| `pc035` | asynchronous GS read-back | menus 46.4 → 48.6 FPS |
| `pc036` | profile-guided build (GCC PGO); memory card only in slot 1 like PCSX2 | **59.9 FPS everywhere**, Arcade deathmatch works |
| `pc037` | original `libvu0` (29 functions) instead of HLE | fences, crates, trees, weapons and enemies visible again |
| `pc038` | 9 missing `libmpeg` functions identified | bonus trailer plays to the end |
| `pc039` | PCSX2 community widescreen patch as data patch + 16:9 renderer | **real 16:9** |
| `pc040` | input per pad port, port presence, `TS2_INPUT2` test channel; bridge reads gamepads 2–4 | second controller recognised |
| `pc041` | pad logging per port | "2 Players" on the title screen, split profile screen, **Story co-op** |
| `pc042` | VU1 translation stage 4 | bit-identical, not faster (co-op 30–40 FPS) |
| `pc043` | VU1 stage 5 with `FCSET` (first attempt) | co-op 59.9 FPS, but lighting differences |
| `pc045` | stage 5: `FCSET` as clip-ring entry, EFU result (`ESIN`→`MFP`) published at the right cycle | **co-op 59.9 FPS, pixel-identical** |
| `pc046` | diagnostics only: `PS2X_VU1_DIFF` reports register and value of the first difference | |
| `pc047` | `TS2_WS_EXTRA`: test the 7 aspect constants the community patch leaves alone | none of them affects HUD or weapons |
| `pc048` | `PS2X_GIFSTAT`: which GIF path carries which primitives | HUD comes through VU1 (PATH1) as 2D sprites with fixed texture coordinates |
| `pc049` | first HUD correction (edge-anchored, per packet) | HUD round, but screen-copy strips squeezed too (ghosting) |
| `pc050` | HUD/menus centred 4:3, full-screen and screen-copy strips excluded | **HUD and menus in proportion at 16:9**, 59.9 FPS |
| `pc051` | instruction patch for two projections with hard-coded 4:3 | all 3D cameras 16:9 in widescreen; 4:3 mode bit-identical |
| `pc052` | diagnostics only: log of every camera projection (caller, aspect, FOV) | confirms all projections are 16:9 |
| `pc053` | PCSX2 community patch "No Cutscene Letterbox" (Muzzarino) as a switchable instruction patch: the 7 immediates are read from a table the runtime fills | no bars at 16:9, original at 4:3 (bit-identical) |
| `pc055`–`pc063` | HLE audit: stub call counter; libc (13 functions) and libdma (8) back to original code | only 65 of 198 stubs ever called; frames identical, 59.9 FPS |
| `pc064` | `sceGsResetPath`/`sceGsSyncPath` original; GS `SIGNAL`/`FINISH` wakes the EE scheduler at once; status-register reads flush pending DMA | 59.9 FPS; `sceGsResetGraph` stays HLE (original costs 30 FPS, see FINDINGS) |
| `pc065`–`pc067` | split-screen copy strips: UV and shape tests | ghosting at 16:9 co-op still present |
| `pc068` | HUD correction skips 2D packets textured from a render target (`TEX0.TBP0` inside a `FRAME` buffer) | **co-op 16:9 clean**, HUD in proportion, 59.9 FPS |
| `pc069` | IOP `sceCdSearchFile` reads the ISO9660 directory of the disc image (real LSNs) | streamed music, speech and cutscene audio play |
| bridge | own game title, menu and settings folder per port (`~/.config/ts2-recomp`, no more SotC settings); PCSX2 GameIndex fix for TS2 (half-pixel offset 2); texture tab no longer rescans every frame | menu says TimeSplitters 2, sharper image |
| `pc071`–`pc073` | SPU DMA finished at once on both sides (bridge copies the whole transfer, port drops the late SPU2 report) | sound bank uploads no longer rejected (`-210`), **gunshots and effects audible** |
| `pc074`–`pc076` | multitap: libmtap HLE (port 1 reports a multitap when a 3rd gamepad is connected), 4 pad slots → players 1–4; optional `TS2_HUD_RAND=1` (HUD at the 16:9 edges in game, menus stay centred) | game detects the multitap and reads all 4 slots |
| bridge | settings applied after 0.3 s without change (no stutter while dragging sliders); texture packs per serial (`SLUS-20314`); launcher imports packs from `texturpakete/`, vkBasalt effects, `TS2_ALLE_LEVEL=1` | |

The play launcher uses `pc076`.
