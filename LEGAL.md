<sub>[← back to README](README.md)</sub>

# Legal, licenses and privacy

Crystal Cut is an unofficial fan project. This page says plainly what you need, what is in the download and what is not,
which licenses apply and what happens with your data when you play online.

## What you need

- **Your own copy of TimeSplitters 2 for the PS2**, USA (`SLUS-203.14`) or PAL (`SLES-508.77`), and an `.iso` dump of
  that disc that you made yourself.
- Please do not download disc images from the internet, and do not share yours or the files the setup creates from it.

## What is in the download, and what is not

**Not included, ever:** code, data, textures, models, text, audio, video or BIOS from TimeSplitters 2 or from Sony.
Nothing from other games, nothing from leaked builds.

**Included:**

- the recompiler and the runtime (C++ source and prebuilt libraries) that turn the PS2 code on **your** disc into a PC
  program, and a compiler to do that on your PC
- the GS/SPU2 bridge (graphics and sound) built from PCSX2
- small tables with addresses and single instruction words that tell the setup where to apply fixes on your disc
  (no game code)
- a profile with function names and counters that helps the compiler optimize your build (no game code)
- the launcher and `ts2-server`, the gateway

**Made on your PC:** the translated game code. It comes from your disc, stays on your PC and must not be shared.

Everything restored in Crystal Cut is switched on from data that is already on your disc.

## Licenses

| Part | License |
|---|---|
| Recompiler, runtime, launcher, game hooks (`src/`), tools | GPL-3.0, see [LICENSE](LICENSE). Based on [PS2Recomp](https://github.com/ran-j/PS2Recomp) |
| GS/SPU2 bridge | built from [PCSX2](https://pcsx2.net), GPL-3.0. Our patch and source: [gsbridge](gsbridge/) |
| Gateway `ts2-server` | GPL-3.0, [server](server/) |
| Fonts in the launcher | SIL Open Font License (Inter, Saira Condensed) |
| Third party libraries in the packages | listed with their licenses in `docs/THIRD_PARTY_LICENSES.txt` inside every package |

The full source code of every release is in this repository. If something is missing, open an issue and we add it.

## Trademarks

*TimeSplitters* and all related names and logos are trademarks of their respective owners. This project is not
affiliated with, endorsed or sponsored by them. Names and pictures of the game are used only to describe what this
project works with. All screenshots in this repository were taken from the port running the maintainer's own disc.

## Privacy online

Online play is optional. The Original edition never connects to a gateway unless you open the network menu yourself.

**What a gateway sees and logs.** A gateway is a relay: every player connects to it, never to each other. Like any
server it sees your IP address. `ts2-server` writes a log line when a player joins or leaves, with the nickname and
the IP address, so the operator can keep it running and stop abuse. It does not log what happens in the match.

**What a gateway stores.** For Online+ ranks a gateway keeps a small file with a random profile ID made by your game,
a secret key that proves the profile is yours, your last nickname, and your XP, kills and hits. Nothing else. No
e-mail, no real name, no account, no password.

**What other players see.** Your nickname, your character and your score. Never your IP address.

**The official EU gateway** is run by the maintainer of this project with exactly the `ts2-server` in this
repository. **Gateways run by other people** are under their control, not ours. Only connect to gateways you trust.

**The launcher** loads the news and checks for updates from GitHub, and asks the gateways in your list for their
player count and ping. There is no tracking and no analytics, in the launcher or in the game.

**Want your Online+ profile removed from the official gateway,** or have a question about your data? Open an issue
or contact us on Reddit, and we take care of it.

## Contact

[GitHub issues](https://github.com/Destinity13/TimeSplitters-2-Native-Recomp-Windows-Linux-SteamDeck/issues) for
everything, including rights holders. We answer and act quickly.

## AI disclosure

Built by a human maintainer together with Claude (Anthropic) as a coding agent. The maintainer sets the direction,
tests on real hardware and makes the decisions. Every change is checked against PCSX2 before it lands.
