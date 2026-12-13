# Devlog: Our own renderer, part 2

A few days ago we showed the first version of our own GPU renderer. It isn't out yet. This devlog explains what happened behind the scenes since then, why it matters, and what is still on the list. Everything here is measured on our own test machines, same scene before and after.

A quick word on the numbers: our test PC is a strong one (Radeon RX 7900 XT), so raw fps there will be higher than on most setups. That's why we also test on the Steam Deck, and why the percentages matter more than the raw numbers. Weaker machines get the same gains.

## Real resolution, and a bug we caught in testing

The PS2 draws TimeSplitters 2 at roughly 640x448. Emulators usually make that bigger by upscaling. Our renderer works differently: it draws every pixel itself, so at 2x, 3x or 4x it really computes four, nine or sixteen pixels for every original one. Edges, textures and effects get real detail instead of being stretched.

During internal testing we noticed that the resolution picked in the launcher never actually reached the renderer. It kept drawing at 1x and the picture got stretched, so it looked soft. Good thing we caught it before release. The renderer now reads the setting itself, no matter if the game is started through the launcher, the start script or on the Steam Deck. In our test the picture went from 640x480 to 1920x1440 at 3x, still at 61 fps.

The launcher will offer clean choices: 720p, 1080p, 1440p, 4K or Auto, which matches your screen. FSR stays as a performance mode for weaker machines. It is off by default, because real pixels simply look better than upscaled ones.

## Making it fast

We went through the renderer piece by piece and rebuilt the expensive parts:

- **1:1 redraws.** TimeSplitters 2 often redraws the screen onto itself for effects. On the PS2 that is cheap, for a modern GPU every one of these used to mean a separate pass. The renderer now spots these copies and handles them in place. Render passes per frame: **-92 %**, still pixel exact.
- **Faster state lookup.** Every draw has to find its render settings. A new lookup made that part **37 % faster**, still pixel exact.
- **Decoded textures.** PS2 textures sit in a scrambled memory layout with palettes. We now unpack each texture once and reuse it, instead of unpacking it again for every pixel. On the Steam Deck that cut texture work at 1x by **35 %**.
- **Palette cache.** Palettes that didn't change aren't processed again.
- **Smarter effect pass.** The post processing pass only runs when an effect is actually switched on.
- **Stats without stutter.** Our own performance overlay used to cause a small hitch once per second. Fixed.

What that adds up to:

| Where | Result |
|---|---|
| Test PC, 4x | **+24 % fps**, lowest fps 56 to 67 (+20 %) |
| Test PC, 2x | **+12 % fps** |
| Steam Deck, 2x | 33.6 to 47.3 fps (**+41 %**) |
| Steam Deck, 3x | 24.4 to 41 fps (**+68 %**) |
| Steam Deck, 1x | 58.6 fps, with FSR on top 59.6 to 59.8 fps |

## Co-op: stop drawing what nobody sees

In co-op the game keeps the other player's view running in the background, the same way split screen works on the PS2. Nobody looks at it, but it still got drawn every frame. Now we skip it.

- **-58 %** work per frame
- CPU time for drawing: 4.9 to 2.0 ms per frame (**-59 %**)
- **35 to 60 fps** on screen
- **0 desyncs** in our runs

In our tests a Steam Deck and a PC playing together both held 60, with the Deck waiting 0 ms per tick for the PC.

## LAN co-op fixed (#60)

If you joined a friend's own gateway, the server browser only showed arcade games and hid co-op ones, so it looked empty. Now co-op games show up too, and picking one puts you straight into the story run. Tested twice with two players: 0 desyncs.

## Texture packs and your own button icons (#62)

- Our renderer loads texture packs in the PCSX2 format, so existing packs work with it.
- We built a texture dump into the renderer, which lets us find any texture in the game.
- With that we started our own button icons, Xbox style instead of PS2. The first one already works in game. All icons are drawn by us, no borrowed artwork.

## The new launcher

- New design with backgrounds taken from the game itself.
- Its own Crystal Cut tab: presets, every restored feature, profiles you can save and load.
- Cheats, crosshair options, the menu key and the PAL game language are all in one place.
- A fresh Linux AppImage of the new launcher.

## Under the hood

- The sound chip now mixes on its own thread, so audio no longer waits on the picture.
- Windows build pipeline fixed and running again.

## What's next

- Sharper textures at high resolution. We are measuring texture detail against the old renderer right now.
- The rest of the button icons and an option to switch them.
- A cleaner, nicer in game menu.
- Moving more work from the CPU to the GPU for even more speed.

The update is in testing right now. When everything works the way it should, it comes to you.
