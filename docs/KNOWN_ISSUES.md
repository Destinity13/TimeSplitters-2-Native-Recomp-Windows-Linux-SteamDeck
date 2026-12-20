<sub>[← back to README](../README.md)</sub>

# Known issues

An honest list, as of 20 December 2026 (release 1.6.0). Found something else? Please report it on [GitHub](https://github.com/Destinity13/TimeSplitters-2-Native-Recomp-Windows-Linux-SteamDeck/issues) or in #send-logs on our [Discord](https://discord.gg/2pG9a8HNSh) with a screenshot and `app/build/play.log`.

## The new renderer

- **It is brand new.** 1.6 is the first release where every picture comes from our own renderer. It passed every test we have, but your graphics card and driver may show something we have not seen. A play.log and a screenshot help the most.
- **The radar inside the scanner** is still drawn at PS2 size and looks blocky up close.
- **The radar pulse ring** can look oval for a moment.

## Held back for now

- **Field of view slider.** At wide angles some story levels lose walls and rocks (Siberia). It stays at the original 60 until the world is complete at every angle.
- **Fit any screen (21:9 and 32:9 without bars).** Graphics errors and mouse problems on a 32:9 screen. 1.6 uses 16:9 there.

## Being looked at

- **Night Shift (Amateur League)** may not count the win, the timer stays at 50 seconds (#63).
- **Widescreen effects** in Chicago and Notre Dame (whiskey barrels, hydrants, wine barrels, candle flames) were off in 1.5.5 (#59), to be rechecked with the new renderer.
- **LAN co-op flow** (#60): Co-op Story missing on the second PC, Join Game stuck on CONNECTING LAN, Network Settings crashing.

## Online

- **The official gateway is in Europe.** Players far from Europe see a higher ping. Community servers and your own gateway help: [How to host](../server/README.md).

## Wishes on the list

- Button glyphs for Xbox and keyboard (#62).
- ARM64 builds (#56).
- HD texture packs.

## Fixed in 1.6

- **Black boxes in the 16:9 sky** (#61, Mexican Mansion and others): they came from the radar rule of the widescreen HUD squeeze, black share of the sky 5.7 % down to 1.3 %.

## Not a bug

- **Siberia on Easy:** there is no "Restore power" objective and the dam elevators stay without power. The original game does the same; the objective only exists on Normal and Hard.
- **Sniper shots next to the black crosshair:** in the scope, the small red dot shows where the bullet goes and moves with the weapon sway, exactly like the original.
- **Windows: extracting with the built-in zip tool takes ages.** The package has about 8000 small compiler files. Use 7-Zip.
