# Devlog: The new renderer, all the way down (1.6 Beta 1)

Until 1.5.5, every picture you saw in Crystal Cut was drawn by the graphics part of PCSX2. It did a good job, but it was never ours. We couldn't fix what it got wrong, and we couldn't make it faster for the machines that struggled.

Since 1.5.5 we wrote our own renderer for TimeSplitters 2. Then we threw out its core and wrote it again, this time on the parts of the graphics card that were built for exactly this job. **1.6 Beta 1 is out as a public test build, and it is the biggest single step this port has taken.**

This post covers all of it: how the renderer works under the hood, every number we measured (against our old renderer, against the emulator, on the Steam Deck), everything else that changed since 1.5.5, what we tried this very evening and what didn't work, and where all of this is going. It's long. Grab a drink.

**Download:** [1.6 Beta 1 pre-release](https://github.com/Destinity13/TimeSplitters-2-Native-Recomp-Windows-Linux-SteamDeck/releases/tag/v1.6.0-beta1). It doesn't show up as a normal launcher update. 1.5.5 stays the main version until the beta has been on enough different machines.

> [!NOTE]
> **Steam Deck and weaker PCs:** the new renderer already runs better than the old one there (numbers below), but it isn't stutter free on the Deck yet. We're releasing it anyway because we want you to see where we are. Getting the Deck to a locked 60 is exactly what we're working on right now.

---

## The short version

- **No more emulator graphics.** Every pixel is drawn by a renderer written for this game.
- **4x resolution at a locked 60 fps** on our test PC, zero frames over 20 ms. The first own renderer dropped to 25 fps there.
- **69 to 89 % less GPU work** than our first renderer for the same picture.
- **Up to 71 W less** from the graphics card at 4x.
- **6x resolution** is possible now, 8x is coming.
- **The picture settings finally do what they say.** Resolution, edge smoothing, sharpening, texture quality and filtering are checked on zoomed screenshots.
- **Steam Deck: +8 % fps and a third fewer dips** compared to the first own renderer.
- **35 of 35** in our full package test: story, deathmatch, Online+, arcade, MapMaker, 1x to 4x, 144 Hz, sound.

---

## Three renderers, one game

You only ever got to play with the first one. Here's what happened in between.

**1. PCSX2's graphics (up to 1.5.5).** The GS renderer of the emulator, built into our port through a bridge library. It upscales well and it's very well tuned, but for us it was a black box. Every fix had to be a workaround around it.

**2. Our first own renderer (never released as default).** A complete software model of the PS2's graphics chip (the "GS"), running in compute shaders on the GPU. It keeps its own copy of the GS memory (4 MB, in the PS2's swizzled page and block layout), decodes every texture format and palette the way the hardware does, and rasterizes every triangle with the GS rules: same edge test, same depth compare, same blend formula `(A - B) * C + D`, same alpha test, same dithering. Primitives are sorted into 16x16 screen tiles, and every tile walks its primitives in order.

For higher resolutions it stores **planes**: at Nx every PS2 pixel gets N x N extra sub-pixels plus the exact PS2 pixel (sample 0), so 2x means 5 values per pixel, 4x means 17, 6x means 37. That made it exact, and it made it heavy: every sub-pixel was shaded by our own code. At 4x even a Radeon RX 7900 XT ran at full load and dropped to 25 fps in busy scenes.

**3. Our new renderer (this beta).** Same rules, same picture, but the heavy lifting moved to the hardware that GPUs have had for decades:

- **Real render targets.** Each frame buffer the game draws into becomes a GPU texture at full resolution: colour in RGBA16F (GS colour / 255, GS alpha / 128 so that 0x80 is exactly 1.0), plus a 32-bit float depth buffer and an exact depth copy (24-bit depth is stored as `z * 2^-24`, which a float holds without loss).
- **The GPU's own rasterizer, depth test and blending.** Every GS blend that fixed-function blending can express is mapped to it (`Cs * fs + Cd * fd` with factors 0, 1, C or 1-C, and subtract or reverse subtract when the sign flips). Alpha test fail modes (keep colour only, keep depth only, keep RGB only) are done as two draws, like PCSX2's hardware renderer does it. Frame write masks are done per byte.
- **Real GPU textures.** Decoded PS2 textures become GPU textures with mip levels, sampled with the exact same level-of-detail rule and the same filter taps as before, so the picture matches.
- **Triangles, sprites, points and lines** all go through the hardware path. Lines are drawn at full resolution instead of being cut into PS2-sized pixels.
- **Keeping GPU and PS2 memory in step.** The game still owns its memory. It uploads textures into it, copies regions around, reads things back. So a small compute shader (`hw_sync`) moves pixels both ways between the render targets and the GS memory: "upload" when the game changed memory the GPU holds, "write back" when the game wants to see what was drawn.
- **Split passes.** If a pass has a few primitives the hardware path can't draw (see below), the pass isn't thrown back to the slow path anymore. The hardware draws everything up to the odd primitive, only the area drawn so far is written back, the odd primitive runs on the compute path, its box is loaded back, and the hardware carries on. That took 423 passes with 2.9 million primitives off the slow path in our test route.

It runs on OpenGL 4.5. It isn't an AMD-only or high-end-only trick. If your card runs the game today, it runs this.

![Faces up close, first own renderer vs new renderer](img/2026-12-17-faces-old-vs-new.jpg)
*Zoomed in, same scene: the new renderer draws the same picture with cleaner edges and proper texture filtering.*

---

## The numbers

### Old vs new, on the same PC

Same PC (Radeon RX 7900 XT), same level (Siberia), same scripted 108 second route with movement and fighting, the same build with only the renderer switched. "GPU work" is GPU load times GPU clock, a simple way to compare how hard the card has to work.

| Resolution | GPU work old > new | Saved | Lowest fps old > new | Frames over 20 ms old > new | Card power old > new |
|---|---|---|---|---|---|
| 1x | 122 > 21 | **83 %** | 59.9 > 59.9 | 0 > 0 | 68 W > 68 W |
| 2x | 1083 > 122 | **89 %** | 58.7 > 59.9 | 2 > 0 | 86 W > 71 W |
| 3x | 1924 > 353 | **82 %** | 38.5 > 59.9 | 34 > 0 | 136 W > 80 W |
| 4x | 2422 > 759 | **69 %** | 25.1 > 59.9 | 63 > 0 | 171 W > 100 W |
| 6x | not possible before | | 53.7 | 11 | 209 W |

![GPU work, first own renderer vs new renderer](img/2026-12-17-chart-gpu-work.png)

Read the 4x line again. The old renderer averaged 53.8 fps there, with the card at 2617 MHz and 171 W. The new one sits at 60 fps for the whole route, at half the clock, with 71 W less. The slowest frame of the whole run: 17.3 ms. That's one normal frame.

At 2x the new renderer needs about as much from the graphics card as the old one needed at 1x.

| ![Lowest fps](img/2026-12-17-chart-min-fps.png) | ![Frames over 20 ms](img/2026-12-17-chart-stutter.png) |
|---|---|
| ![Card power](img/2026-12-17-chart-power.png) | |

**CPU:** unchanged. Both renderers use a bit over a third of one CPU core for the whole game (game thread about 3.7 s, VU1 about 2.2 to 3.4 s, renderer thread about 1.1 to 1.6 s in 30 seconds of play). The new renderer moves work from shaders to fixed GPU hardware, not to the CPU.

### Against the emulator

This time fullscreen and visible on a 3440x1440 monitor, same route, all at 60 fps.

| | GPU load | GPU work | Whole PC | Frames over 20 ms |
|---|---|---|---|---|
| PCSX2 renderer 4x | 6.7 % | 9 | 69 W | 0 |
| First own renderer 4x | 94 % | 2540 | 177 W | 105 |
| **New renderer 4x** | 51 % | 646 | 96 W | **0** |
| PCSX2 renderer 6x | 10 % | 36 | 72 W | 0 |
| **New renderer 6x** | 79 % | 1495 | 173 W | 27 |

![Against the emulator at 4x](img/2026-12-17-chart-vs-pcsx2.png)

We're not going to pretend. On the graphics card, PCSX2's renderer is still a lot lighter than ours. It has more than ten years of tuning behind it. Ours is a few weeks old, and it already beats our first renderer by miles. What we get in return: we can fix what PCSX2 got wrong, the picture is drawn the way this game needs it, every setting is ours to change, and nothing sits in the way anymore. PCSX2's numbers are now the target. Further down you'll see exactly where the gap comes from and what we're doing about it.

### On the Steam Deck

Same deathmatch route on the Deck, default settings (1x), two runs each, measured on the Deck itself.

| Steam Deck | Average fps | Seconds below 58 fps | CPU | APU power |
|---|---|---|---|---|
| First own renderer 1x | 51.2 | 28 of 65 | 1.18 cores | 6.5 W |
| **New renderer 1x** | **55.2** | **18 of 59** | 1.13 cores | 7.2 W |
| New renderer 2x | 47.5 | 41 of 75 | 1.1 to 1.5 cores | 8 to 9 W |

![Steam Deck](img/2026-12-17-chart-steam-deck.png)

8 % more fps and a third fewer dips. Not a locked 60 yet on this heavy route, and we know why. The Deck's CPU is fine (a bit over one of its four cores). It's the GPU side. The interesting part: during those runs the Deck's GPU only clocked 900 to 1000 MHz and drew about 7 W. There's a lot of room left in that little machine.

---

## The picture

We spent a big part of this update with the game on one monitor and PCSX2 on the other, comparing the same frame pixel by pixel, zoomed in 4 times.

- **Real internal resolution** from 1x to 4x, and 6x with the new renderer. No upscaler: the game is really drawn at that size.
- **Auto resolution** picks the resolution from your monitor: 1080p and 1440p get 3x, 4K gets 4x.
- **One resolution setting.** The launcher and the game menu used to have two that fought each other. Now the higher one wins and both menus show the same value.
- **Sharp at any window size.** The picture is scaled once, exactly to your window, with a Lanczos filter. Before, it could get stretched twice and come out soft or doubled.
- **Edge smoothing works now.** Anti aliasing 4x and 8x in the menu used to change nothing at all (the setting was read as a strength of 4 or 8 percent).
- **AMD CAS sharpening** is the real FidelityFX CAS now, applied to the finished picture.
- **Texture quality High and Ultra** scale the game's textures up 2x or 4x with a smooth filter.
- **Texture filtering:** trilinear and anisotropic up to 16x, using the game's own mip levels. The moire on fir trees and fences is gone.
- **Effects Clear and Cinematic** are applied by the renderer itself and work everywhere.
- **1440p Performance preset** for the Steam Deck and laptops: the game at PS2 resolution, upscaled 3x with AMD FSR 1.
- **For texture pack makers (#62):** `TS2_GS_TEXDUMP=folder` dumps every texture the renderer uses, ready to be replaced.

Fixed along the way: thin dotted lines across the picture at 3x, white seams between polygons at 2x to 4x, the doubled picture on railings and roof edges, the invisible Temporal Uplink map lines, missing sun and lamp flares at 2x to 4x, and a grey triangle on the scanner screen that only one test build ever had.

---

## Live from tonight: chasing the next big chunk

Right after the beta went out we went straight back in. Here's tonight's work, the good and the bad, because that's how this project works.

### The question

Where does the new renderer still spend its GPU time? Taking things out one at a time at 6x (results are wrong on purpose, it only tells us what each part costs):

| Taken out at 6x | GPU work |
|---|---|
| nothing | 1645 |
| shading | 1478 (-10 %) |
| textures | 1454 (-12 %) |
| **keeping GPU and PS2 memory in step** | **1219 (-26 %)** |

So the biggest single piece is the sync between the render targets and the PS2's memory. We put counters on every single upload and write-back and went hunting.

### Find 1: one depth buffer, two frame buffers (shared depth)

TimeSplitters 2 draws into two frame buffers taking turns (double buffering), but both use **the same depth buffer**. Our renderer had given every frame buffer its own depth texture. So every frame it saw "someone else wrote into my depth memory!" and loaded the whole target back from PS2 memory. Once per frame, at full resolution.

Now a depth buffer is its own object, shared by every target that uses it, with its own sync state, the way a GPU texture cache does it.

- Depth uploads in a 6x run: **6889 > 757 (-89 %)**
- All uploads in a 6x run: **13,641 > 7,519 (-45 %)**
- Same picture, checked frame by frame:

![Shared depth: before and after, same picture](img/2026-12-17-shared-depth-same-picture.jpg)
*4x, left before, right with shared depth. Identical apart from the random snowflakes.*

### Find 2: the game reads every frame back to the CPU

With the counters we found something we didn't expect: **TimeSplitters 2 copies the whole frame (917 KB) from the graphics chip back to the CPU once per frame.** On the PS2 that's a plain memory transfer. For us it meant: every frame, write the whole high resolution target back into PS2 memory, **all planes**. At 6x that's 37 values per pixel, when the CPU only ever looks at one of them.

What we built tonight (in testing, not in the beta yet):

- **Write back sample 0 only for CPU reads.** The CPU gets the exact PS2 pixel it asked for, and the 36 sub-pixels stay on the GPU. 37 planes > **1**.
- **Show the picture straight from the GPU texture.** Before, the shown picture was read from PS2 memory, which forced another full write-back every frame. Now it's read straight from the render target, bit for bit the same result. Full write-backs for the picture: **6008 > 144** per run.
- **Write back only what's touched.** A texture upload into some other part of memory no longer writes the frame back.

![Sync work cut tonight](img/2026-12-17-chart-sync-tonight.png)

### Honest part: what didn't work (yet)

- **The radar.** All 6,688 primitives that still leave the hardware path in our route have the same reason: they read the frame they draw into. Most of them are the radar, which is drawn somewhere in the frame and then rotated into place by 16 triangles. We built a fix that writes back only the small box each triangle reads. Result: **zero gain**, because the 16 triangles come right after each other and there was only one write-back per radar update anyway. Lesson learned, counters first.
- **Our own measuring method.** "GPU load times clock" turned out to swing by up to ±15 % between two identical runs (the same settings gave 488 once and 642 the next time). Good enough for "69 to 89 % less", not good enough to prove a 10 % gain. So tonight we built **GPU timer queries** right into the renderer: exact milliseconds per frame for drawing and for syncing, measured by the graphics card itself. First result at 4x with the new path: sync plus memory operations **0.66 > 0.47 ms per frame (-29 %)**. The hardware drawing itself costs about 1.7 to 2 ms per frame on this card.
- **That also tells us the next target.** Drawing plus sync is only around 2.5 ms of the frame at 4x, but the card is busier than that. The rest goes to the work around it: the picture pipeline (scaling to your window, effects, edge smoothing) and the effects that read their own frame. Those get timers next, and then we go after them, measured in milliseconds, not in guesses.

None of tonight's experiments are in Beta 1. They go into the next build only once they're measured better and checked against every mode we test.

---

## Everything else since 1.5.5

### Linux, Windows, Steam Deck

- **No more Graphics API switch.** The OpenGL/Vulkan choice is gone from the launcher and the game menu. Until the new renderer has its Vulkan version it runs on OpenGL everywhere, and the old switch only confused people. On Windows the old D3D11/Vulkan row stays, now called **Display output**, because it only decides how the window is shown (it's the fallback for cards that hung on start with D3D11).
- **"Program not found" on Windows fixed (next build).** On some PCs the launcher couldn't find Windows PowerShell through the system path, so the setup worked but the game never started. The launcher and the `.bat` now use PowerShell's full Windows path first. Thanks for the report in #help!
- **Native Wayland window on Linux.** With fractional scaling (for example 125 %) the game gets the exact pixels of your monitor instead of a blurry upscaled X11 window.
- **The game opens on your main monitor** on Wayland. Before, it could land on whatever monitor sits top left. New setting `monitor=` picks one by name (`monitor=X34`) or the widest one (`monitor=widest`).
- **Zero copy on Linux:** the finished picture goes straight into the window's GPU memory, no copy through the CPU.
- **Windows:** the render scale setting no longer overrides your resolution setting.
- **CPU tiers:** the runtime now comes in four builds (SSE4.1, AVX, AVX2, AVX-512). Setup picks the best one your CPU can run. Before, everyone got the oldest one.
- **Profile guided build** for the runtime: game thread 27 % less CPU time, VU1 8 %, graphics thread 8 %, 14 % in total.
- **Game code on 2 MB memory pages** (52 of 54 MB), so the CPU spends less time looking up where its code is.
- **Leaner generated code:** it no longer writes the program counter before every instruction, and every memory access is one piece instead of two.
- **Steam Deck:** 2x resolution had lost 28 % fps, fixed. The worst second in a busy level went from 38 to 58 fps.

### The graphics thread got a lot lighter

- It no longer waits for the GPU to hand back every finished picture (that was 6.5 to 7 ms per frame at 2x).
- 5.4 MB of picture copies per frame are gone.
- Without texture packs it no longer copies every texture through the CPU (about 38 % of its time).
- Up to 300 extra GPU passes per frame for effects that read the frame they draw into, each copying the whole frame, are merged now.
- Sorting primitives into screen tiles is a single pass (the Deck spent 21 ms per frame on it in a busy scene).

### Online

- In online co-op your PC no longer draws the other players' views in the background. Less GPU work for everyone.

### Menus and launcher

- **New in-game menu (F1):** calm dark blue with the TS2 yellow, a side bar instead of tabs, one row per setting with name and value, preset cards, advanced options folded away. The window can be resized and no text gets cut off anymore.
- **New launcher look** to match, with new backgrounds taken from the game at 4x.
- **Tab opens the game's own score screen.** The overlay scoreboard is gone, it never looked native.
- Screenshots save the full high resolution picture.
- Screenshots of the menu show your home folder as `~`, so no user name ends up in them.

### Fixes

- The game could hang at the end of a match: fixed.
- A DualSense that woke up in the middle of a match released the mouse: fixed.
- Choosing 144 Hz switched on in-between frames by itself and made the game unplayable: fixed. In-between frames are only used when Frame Generation is on.

### What the numbers said no to

- A CPU rework of how the game checks for due events: 0 % in four runs. It stays in because it breaks nothing, but it isn't a speedup.
- Real MSAA on the new render targets: 4x with 8 samples dropped from 60 to 43 fps and left dotted seams along edges. Off.
- The first try at a delayed write-back: no gain at the time, and it broke the scanner screen. Fixed since, and it's part of tonight's work above.
- A test build with the first own renderer as default (rc13) came out blurry with doubled cutscenes. That one never left the building.

---

## What's next

### On the way to 1.6

- **Steam Deck at a locked 60.** The Deck's GPU has headroom (it ran at 900 to 1000 MHz and 7 W). Tonight's sync work, the picture pipeline and the self-reading effects are exactly the parts that hurt the Deck most.
- **Tonight's sync work into a build:** shared depth, sample-0 read-back, direct picture. Measured with the new GPU timers, checked on all modes, then into Beta 2.
- **Self-reading effects in hardware.** The radar and the screen effects that read their own frame still take the compute path. The plan is the classic GPU way: copy just the area they read into a texture, then draw them in hardware like everything else.
- **Vulkan version of the new renderer.** Then the Vulkan option comes back, for real this time.
- **6x locked at 60** on strong cards, then **8x**.
- **Edge smoothing on the finished picture (SMAA style)** for even softer edges.
- **The radar at full resolution.** It's drawn into a small texture at PS2 size and still looks blocky up close.
- **Beta to release:** your reports from as many graphics cards as possible (NVIDIA, Intel, older AMD), Windows, laptops and Decks, our full test on every device, and only then does the new renderer become the normal version for everyone.

### Beyond TimeSplitters 2: a renderer for the PS2 recomp scene

Here's the bigger picture, and the reason we're putting this much work into a renderer instead of just keeping the emulator's.

Static recompilation turns PS2 games into native PC programs. The CPU side of that has come a long way. The graphics side mostly still means bolting an emulator's GS onto the recompiled game. That works, but it's a black box, it carries everything an emulator needs to handle any game at any time, and it decides how your game looks.

What we're building is different: **a GS renderer made for recompiled games.** It knows the real PS2 rules (memory layout, formats, blending, sub-pixel planes), it puts every piece the GPU can do on real GPU hardware, and it keeps the game's memory exact where the game actually looks. Everything is measured, every setting is visible, and none of it is tied to one emulator.

Our goal is for this engine, together with everything around it (the launcher, the test harness that checks 35 things on every build, the measuring tools, the online layer), to **set a new standard for PS2 recomps**: native, measurable, open, and built so that the next game doesn't start from zero. TimeSplitters 2 is the first game it runs. It won't be the last. We're already looking at what it takes to carry it over to the next PS2 projects.

---

## For beta testers

- The new renderer is **on by default** in this beta. Put `new_renderer=0` in `settings.ini` (or `neuer_renderer=0` in `einstellungen.ini`) to go back to the first own renderer.
- Please tell us your graphics card, driver, resolution and fps, and whether anything looks different from 1.5.5.
- Send your `play.log` (`app/build/play.log`) in a private thread in #send-logs on our [Discord](https://discord.gg/2pG9a8HNSh), or open a GitHub issue.

## Lukas corner

Lukas tested the new renderer and asked why his fans had gone quiet. We told him the renderer is now so efficient that even his PC has nothing left to complain about. He is still looking for the setting that makes him aim better.

---

You need your own copy of the game (USA or PAL). Unofficial fan project, not affiliated with the rights holders.
