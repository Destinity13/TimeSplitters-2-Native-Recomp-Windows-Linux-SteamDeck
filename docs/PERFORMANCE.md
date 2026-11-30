<sub>[← back to README](../README.md)</sub>

# Performance

AMD Ryzen (32 threads) + Radeon RX 7900 XT, CachyOS, PCSX2 GS (Vulkan) via the bridge.

## 1.4.3: made for weak PCs

The PC above is far from what most players have, so 1.4.3 looked at the cost per frame instead of the frame rate on a
fast machine. Paced to 60 FPS the whole game uses about 0.37 CPU cores. What mattered most on weak PCs was not the CPU:

| Change | Why | Effect |
|---|---|---|
| **GPU readback** (`HWDownloadMode=0` again since 1.4.5) | TS2 copies the 512x448 frame back from the GS about 0.86 times per frame. 1.4.3 switched that off for speed, but the game uses the copy to test if lamps are hidden behind walls (#45), so it is on again | lamps hidden correctly |
| **Auto resolution** | Auto picked 4x on 1080p and only stepped down slowly, starting high again every time | starts lower (2x on the Deck), steps down faster, remembers the step |
| **Weak PC preset** | one switch for everything that costs GPU time | |
| **PGO for the player build** | the setup compiles the game on the player's PC with the shipped zig clang 22; the profile comes from an instrumented LLVM 22 build run through story, sniper and deathmatch | 231 to 236 FPS without, 261 to 262 FPS with the profile: about **+12 %** (story route, 2 cores, unpaced, 3 runs each). USA disc; the PAL code has other function names and gets its own profile next |
| **Runtime** | fog check returns early, GIF tags without A+D skipped in frame tracking, VU1 job clocks only with `PS2X_MTVU_STAT=1` | about +3 % unpaced on 2 cores |

## Frame rate (`pc033`–`pc035`)

Measured with `PS2X_FPSLOG=1`: every 250 VBlanks the port prints VBlanks per second and how many of them showed a
new frame (the game flips `DISPFB2` once per frame).

| Scene | VBlanks/s | Visible FPS | Notes |
|---|---:|---:|---|
| Story level 1, in-game (fly-over, tunnel, moving, shooting) | 59.9 | **59.9** | 250/250 flips |
| Menus, synchronous GS read-back (`pc034`) | 46.4 | 46.4 | |
| Menus, asynchronous GS read-back (`pc035`) | 48.6 | 48.6 | pixel-identical to the synchronous path |
| Menus, profile-guided build (`pc036`) | **59.9** | **59.9** | |
| Arcade deathmatch with bots (`pc036`) | 59.9 | 59.9 | |

## History

| Build | Change | Effect |
|---|---|---|
| `pc009` | first image, VU1 interpreter | 22.5 FPS |
| `pc011` | VU1 microcode translated to native code (`vu1rec.py`, 2 programs, 3,730 instruction pairs) | 50.6 FPS |
| `pc036` | profile-guided build (GCC `-fprofile-generate` → training run through menus and Siberia → `-fprofile-use`), as in the SotC port | menus 48.6 → 59.9 FPS; whole route 163 → 147 s |
| `pc045` | VU1 translation stage 5 (SSE FMAC helper, dead flag removal, clip ring, cycle counter in a register) with TS2 support for `FCSET` and EFU results | Story co-op 30–40 → **59.9 FPS**, pixel-identical |
| `pc035` | VIF1 GS download asynchronous: the request is queued, the EE keeps running, the data is waited for at the VBlank that completes the DMA | menus +5 % |

## CPU profile in-game (`pc033`)

Sampling profiler (`SOTC_PROFILE`), last minute of the level run:

| Thread | Share | Top |
|---|---:|---|
| Game (EE + IOP emulator) | 47 % | SPU2 mix, scheduler, IOP timers, game code spread out |
| VU1 (MTVU) | 25 % | compiled VU1 program 62 % |
| Window/present | 14 % | timer polling |
| GS | 10 % | texture cache read-back |

There is plenty of headroom in-game. In the menus (`pc035`) the **VU1 thread was saturated (76 % of all samples)**
by the animated hex background, not the GS read-back; the profile-guided build removed that limit.

## Split-screen profile (`pc041`)

Story co-op, 2 players, last minute of the run:

| Thread | Share | Top |
|---|---:|---|
| VU1 (MTVU) | 69 % | compiled VU1 program 59 %, pipeline bookkeeping 19 % |
| Game (EE + IOP emulator) | 20 % | SPU2 mix, scheduler, game code |
| GS | 6 % | texture cache read-back |

Split-screen renders the world twice, so the VU1 thread became the limit (one core at 100 %). Stage 4 of the
translator changed nothing; stage 5 removed the limit (`pc045`).
