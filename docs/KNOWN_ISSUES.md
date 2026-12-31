<sub>[← back to README](../README.md)</sub>

# Known issues

An honest list, as of 31 December 2026 (release 1.6.10). Found something else? Please report it on [GitHub](https://github.com/Destinity13/TimeSplitters-2-Native-Recomp-Windows-Linux-SteamDeck/issues) or on our [Discord](https://discord.gg/2pG9a8HNSh). The easiest way is **Report a problem** in the launcher, it packs the logs for you.

## The new renderer

- **It is brand new.** 1.6 is the first release where every picture comes from our own renderer. It passed every test we have, but your graphics card and driver may show something we have not seen. A play.log and a screenshot help the most.
- **The radar inside the scanner** is still drawn at PS2 size and looks blocky up close.
- **The radar pulse ring** can look oval for a moment.

## Held back for now

- **Field of view slider.** At wide angles some story levels lose walls and rocks (Siberia). It stays at the original 60 until the world is complete at every angle.
- **Fit any screen (21:9 and 32:9 without bars).** Graphics errors and mouse problems on a 32:9 screen. 1.6 uses 16:9 there.

## Being looked at

- **Weapons above 60 Hz:** the flicker we know of is fixed in 1.6.6. If one still flickers for you, tell us which weapon, which map and your display rate.
- **AMD cards on Windows** (#66). 1.6.9 had a black screen at 1x with anti-aliasing, a first cutscene that stood still at 1x or with the texture settings turned down, and 53 fps on average at 3x on a Radeon RX 580. 1.6.10 draws in a much lighter way there with every setting. We have no Windows PC with an AMD card, so nobody has seen it run on one yet. Please tell us how yours does, best with "Report a problem" in the launcher.
- **A bright glow around some lights** (#67). We could not make it happen yet. If you use a texture pack, tell us which one.
- **Setup stuck at the last step (93 %) on some Windows PCs.** 1.6.7 notices it after 3 minutes and tries two other ways. We do not know yet what holds it up on those PCs, so a `setup.log` helps.
- **Setup stops with "failed to rename compilation results" on some Windows PCs** (#66). 1.6.9 tries two other folders by itself. If it still stops, add the game folder to the exceptions of your antivirus or move it to drive C.
- **Widescreen effects** in Chicago and Notre Dame (#59): candle flames, the water of the hydrants and the whisky of the barrels sit right in 16:9 in 1.6.6. If one is still off for you, a screenshot and your settings help.

## Online

- **Arcade online with a bad connection.** With about 5 % packet loss and more the match may not start for everybody. 1 to 2 % is fine. Story co-op is not affected.
- **Story co-op needs the same version on every PC** (1.6.8, 1.6.9 and 1.6.10 play together, older ones show up as "Old version"), and USA and PAL discs do not share a story lobby.
- **The official gateway is in Europe.** Players far from Europe see a higher ping. Community servers and your own gateway help: [How to host](../server/README.md).

## Wishes on the list

- Button glyphs for Xbox and keyboard (#62).
- ARM64 builds (#56).
- HD texture packs.

## Fixed in 1.6

- **Night Shift (Amateur League)** did not count the win on the PAL disc (#63): fixed since 1.6.5. If your copy still stops at 50 seconds, let the launcher set the game up again.
- **LAN co-op** (#60): the old LAN menu is replaced by the server list. Since 1.6.10 the launcher finds a server in your own network by itself. Since 1.7.0 a wrong server password is named instead of leaving you on "Go Online". [Step by step](GUIDE.md#lan-and-hosting-your-own-server)
- **Direct start of the launcher AppImage** (#64) works again.
- **Black boxes in the 16:9 sky** (#61, Mexican Mansion and others): they came from the radar rule of the widescreen HUD squeeze, black share of the sky 5.7 % down to 1.3 %.

## Not a bug

- **Siberia on Easy:** there is no "Restore power" objective and the dam elevators stay without power. The original game does the same; the objective only exists on Normal and Hard.
- **Sniper shots next to the black crosshair:** in the scope, the small red dot shows where the bullet goes and moves with the weapon sway, exactly like the original.
- **Windows: extracting with the built-in zip tool takes ages.** The package has about 8000 small compiler files. Use 7-Zip.
