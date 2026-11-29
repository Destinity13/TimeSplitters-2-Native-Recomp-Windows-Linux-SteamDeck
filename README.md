<div align="center">

<img src="docs/screenshots/banner_crystalcut.jpg" width="100%" alt="Crystal Cut: the restored native PC port of TimeSplitters 2">

# Crystal Cut: the native PC port of TimeSplitters 2

**The PS2 classic, recompiled into a real PC game. No emulator.<br>
Windows, Linux and Steam Deck. USA and PAL disc. Cut content restored from your own disc.<br>
And now online: lobbies, a server browser and Story co-op for up to 4 PCs.**

[![Download](https://img.shields.io/github/v/release/Destinity13/TimeSplitters-2-Native-Recomp-Windows-Linux-SteamDeck?style=for-the-badge&label=download&color=2ea44f)](https://github.com/Destinity13/TimeSplitters-2-Native-Recomp-Windows-Linux-SteamDeck/releases/latest)
[![Windows](https://img.shields.io/badge/Windows-10%20%2F%2011-0078d4?style=for-the-badge&logo=windows&logoColor=white)](#play-it)
[![Linux](https://img.shields.io/badge/Linux-any%20distro-fcc624?style=for-the-badge&logo=linux&logoColor=black)](#play-it)
[![Steam Deck](https://img.shields.io/badge/Steam%20Deck-plays-1a9fff?style=for-the-badge&logo=steamdeck&logoColor=white)](#play-it)
[![Online](https://img.shields.io/badge/online-lobbies%20%2B%20co--op-8e44ad?style=for-the-badge)](#online)

[![Listed on PlayPorted](https://playported.com/badge.svg)](https://playported.com/ports/1340-timesplitters-2/)
[![Verified](https://img.shields.io/badge/verified-against%20PCSX2-orange)](docs/VERIFICATION.md)
[![AI-assisted](https://img.shields.io/badge/AI--assisted-Claude-d97757)](#ai-disclosure)
[![License](https://img.shields.io/badge/license-GPL--3.0-green)](LICENSE)

[News](news/README.md) · [Play it](#play-it) · [Online](#online) · [Crystal Cut](#crystal-cut-restored-from-the-disc) · [Your way](#play-it-your-way) · [Gallery](#gallery) · [FAQ](#faq) · [Docs](#documentation)

</div>

<!-- news:start -->
## 📣 News

<table>
<tr>
<td width="50%" valign="top"><a href="news/2026-11-29-patch-notes-1-4-2.md"><img src="news/img/online-hero.jpg" width="100%" alt=""></a><br><sub>2026-11-29 · Release</sub><br><b><a href="news/2026-11-29-patch-notes-1-4-2.md">Crystal Cut 1.4.2: TimeSplitters 2 goes online</a></b><br><sub>Online lobbies in the game, a server browser, Story co-op for up to 4 PCs with a full screen each, and an official EU gateway. Press Update, your saves are kept.</sub></td>
<td width="50%" valign="top"><a href="news/2026-11-28-devlog-online-lobbies.md"><img src="news/img/online-lobby-ready.jpg" width="100%" alt=""></a><br><sub>2026-11-28 · Devlog</sub><br><b><a href="news/2026-11-28-devlog-online-lobbies.md">Online lobbies are coming to TimeSplitters 2</a></b><br><sub>How the lobby works, step by step, and how we tested it.</sub></td>
</tr>
</table>

<sub>All posts, patch notes and what's coming next: <a href="news/README.md">news</a></sub>
<!-- news:end -->

> [!IMPORTANT]
> **Current version: Crystal Cut 1.4.2.** [Patch notes](news/2026-11-29-patch-notes-1-4-2.md)
> On 1.3.1 or newer: start the launcher and press **Update**. Saves and settings are kept, the game is set up again by itself.
> On 1.2 or older: extract the new version into a new folder and set it up once with your disc. Copy your old `savedata` folder over to keep your saves.

## What this is

TimeSplitters 2 for the PS2, turned into a native PC game. The game's own code is recompiled from your disc into C++
and built on your PC. There is no CPU emulation at runtime. Only graphics and sound come from PCSX2's GS and SPU2.

- **Native:** 60 FPS, real 16:9 and wider, up to 8x resolution, on Windows, Linux and Steam Deck.
- **Faithful:** the game logic runs as it came off the disc. Every change is checked against PCSX2.
- **Restored:** content cut before release, found again on the disc and switched on (Crystal Cut).
- **Online:** what the PS2 version never had. Lobbies, a server browser and online Story co-op.
- **Legal:** no game data in the download. You bring your own disc, USA or PAL.

## Play it

1. Download the package for your system from [**Releases**](https://github.com/Destinity13/TimeSplitters-2-Native-Recomp-Windows-Linux-SteamDeck/releases/latest).
2. Extract it into a new folder. On Windows use **7-Zip**, the built-in extractor is very slow with the 8000 small compiler files.
3. Start the launcher and pick **your** disc image (`.iso`, USA or PAL). It checks the disc and builds the game once, with a progress bar. About 3 minutes on a desktop PC.
4. Pick **Original** or **Online+** and press **Start Game**.

Nothing to install. Each package brings its own compiler and prebuilt libraries.

<table>
<tr><th width="33%">🪟 Windows 10 / 11</th><th width="33%">🐧 Linux</th><th width="33%">🎮 Steam Deck</th></tr>
<tr><td valign="top">

Run **`TS2-Launcher.exe`**.<br>
<sub>Direct3D 11, Vulkan as fallback. Windows may warn about an unsigned app: "More info", then "Run anyway". Smart App Control has to be off, see the [FAQ](#faq). [Details](docs/WINDOWS_PORT.md)</sub>

</td><td valign="top">

Run **`./TS2-Launcher`**.<br>
<sub>Needs only `python3`. Runs on any current distribution.</sub>

</td><td valign="top">

Set it up in Desktop Mode with the Linux package, add **`TS2-SteamDeck.sh`** to Steam, play in **Game Mode**.<br>
<sub>Deck detected automatically, 2x resolution by default for a steady 60 FPS. [Step by step](docs/STEAM_DECK.md)</sub>

</td></tr>
</table>

**In the game:** F1, Guide or Select+Start = settings menu · F9 = FPS · F11 or Alt+Enter = fullscreen · F12 = screenshot.
Mouse and keyboard, gamepads (SDL3, rumble, pressure buttons), everything rebindable. [Mouse details](docs/MOUSE.md)

## Online

<img src="news/img/online-four-players.jpg" width="100%" alt="Four players in one online match">

The PS2 version only had a LAN mode for the network adapter. **Online+** takes TimeSplitters 2 online, with everything
happening inside the game, in the game's own menus. No overlay, no extra window.

| | |
|---|---|
| **Quick Match** | drops you into the fullest open game |
| **Server Browser** | every open game: host, map, mode, players, ping |
| **Create Game** | your own lobby, in everybody's list right away |
| **Lobby** | character select, match settings that fit the mode, mode vote, map vote (3 maps, 15 seconds) |
| **Start** | about 20 seconds from Start to playing, no menus clicking by |
| **Late join** | match running? You play from the next round. Game full? Spectate and take the next free slot |
| **Arcade** | up to 8 players: Deathmatch, Team Deathmatch, Capture the Bag, Virus and more |
| **Story co-op** | the whole story for up to 4 PCs, a full screen for every player, cutscenes on every screen |
| **You** | no account, no e-mail, just a nickname |

<table>
<tr>
<td width="50%"><img src="news/img/coop-four-screens.jpg" width="100%" alt="Four PCs in Story co-op on Atom Smasher"></td>
<td width="50%"><img src="news/img/online-map-vote.jpg" width="100%" alt="Map vote in the lobby"></td>
</tr>
<tr>
<td><sub>Story co-op on Atom Smasher: each quarter is the full screen of a different PC.</sub></td>
<td><sub>Map vote: three choices, 15 seconds, most votes win.</sub></td>
</tr>
</table>

### Gateways

Everything runs through a **gateway**, a small server that passes the game traffic between the players.

- **The official EU gateway is built in**, so you can play right away. We sponsor it for now as a proof of concept. It is in Europe because we tested from here.
- **Anyone can run one**, in the US or anywhere else: one button in the launcher, or `ts2-server` on a Windows or Linux PC or a small VPS. Open port **27713 (TCP and UDP)** and share the address. [How to host](server/README.md)
- **Players need no port forwarding** and **never see each other's IP address**. Everyone only talks to the gateway.
- Running a gateway that is on most of the time? Add it to [server/servers.txt](server/servers.txt) with a pull request.

How it works under the hood: [ONLINE](docs/ONLINE.md)

## Crystal Cut: restored from the disc

In TimeSplitters 2 everything revolves around the time crystals. This edition is about the cut: content the developers
cut before release that is still on the original disc. **Everything comes from your own disc.** Nothing from the game is
in the download, nothing comes from other games or leaked builds. Every restored piece is on by default and has its own switch.

<table>
<tr>
<td align="center" width="16%"><b><big>9</big></b><br><sub>new Arcade<br>maps</sub></td>
<td align="center" width="16%"><b><big>25 + 1</big></b><br><sub>extra characters<br>plus the Consultant</sub></td>
<td align="center" width="16%"><b><big>4</big></b><br><sub>cut characters back<br>in the story</sub></td>
<td align="center" width="16%"><b><big>2</big></b><br><sub>discs, USA and PAL,<br>one game</sub></td>
<td align="center" width="16%"><b><big>128 MB</big></b><br><sub>game memory<br>instead of 32 MB</sub></td>
<td align="center" width="16%"><b><big>4</big></b><br><sub>PCs in online<br>Story co-op</sub></td>
</tr>
</table>

<table>
<tr>
<td width="50%"><img src="docs/screenshots/cc/koop2.jpg" width="100%" alt="MapMaker Story co-op"></td>
<td width="50%"><img src="docs/screenshots/cc/arcade_liste.jpg" width="100%" alt="New Arcade maps in the list"></td>
</tr>
<tr>
<td><sub><b>MapMaker Story co-op on the PS2 version.</b> Split screen with shared objectives on all three story sample maps.</sub></td>
<td><sub><b>Chicago, Atom Smasher, NeoTokyo, Planet X, Spacestation, Robot Factory and more as Arcade maps.</b> Their setups were on the disc, the menu never showed them.</sub></td>
</tr>
</table>

- **Cut characters as story enemies:** Lean Molly and Ample Sally in Wild West, Marco the Snitch and the Reaper Splitter in Notre Dame.
- **One on One** is playable, a complete mode the menu always skipped.
- **25 extra characters** on top of the roster, nobody replaced, plus the Consultant.
- **Louie Bignose speaks** with nine recordings that sat unused on the disc.
- **128 MB game memory**, so Spacestation and Robot Factory run as Arcade maps.
- **USA and PAL are one game:** one download for both discs, PAL at 60 Hz, shared saves, and they play together online.

Everything we found on the disc, including what can't be played: [1.3.0 patch notes](news/2026-11-20-patch-notes-1-3-0.md#what-we-found-on-the-disc)

## Play it your way

- **Original:** the PS2 game as it was, at 60 FPS and in 16:9, nothing added. One preset.
- **Crystal Cut:** everything restored, on by default.
- **Your own mix:** a switch for every restored piece and every picture and control option, saved as profiles.
- **Presets** like Steam Deck 60 FPS, and low stimulus options.
- **Picture:** 16:9, 16:10, 21:9 and 32:9, 1x to 8x or Auto, FXAA, AMD CAS, frame blending off by default, no letterbox, PCSX2 texture packs.
- **Aiming:** mouse with raw input, modern gamepad aiming, auto aim if you want it. All off by default, so the game plays like on the PS2.
- The same options in the launcher and in the game menu.

## Gallery

<table>
<tr>
<td width="50%"><img src="news/img/online-lobby-list.jpg" width="100%" alt="Online lobby list"></td>
<td width="50%"><img src="news/img/online-coop-cutscene.jpg" width="100%" alt="Siberia intro in online co-op"></td>
</tr>
<tr>
<td><img src="news/img/coop-four-screens-2.jpg" width="100%" alt="Four PCs in Story co-op on Space Station"></td>
<td><img src="news/img/online-match-settings.jpg" width="100%" alt="Match settings in the lobby"></td>
</tr>
<tr>
<td><img src="docs/screenshots/gallery12_camp.jpg" alt="Siberia: sniper rifle at the camp"></td>
<td><img src="docs/screenshots/cc/neotokyo.jpg" alt="Deathmatch in NeoTokyo"></td>
</tr>
<tr>
<td><img src="docs/screenshots/cc/chicago.jpg" alt="Deathmatch in Chicago"></td>
<td><img src="docs/screenshots/cc/planetx.jpg" alt="Deathmatch on Planet X"></td>
</tr>
<tr>
<td><img src="docs/screenshots/cutscene_11_intro.gif" alt="Story intro cutscene rendered live in 16:9"></td>
<td><img src="docs/screenshots/clip_aztec.gif" alt="Aztec Ruins level intro"></td>
</tr>
</table>

**[▶ Before / after slider](https://destinity13.github.io/TimeSplitters-2-Native-Recomp-Windows-Linux-SteamDeck/compare/)**: drag between the PS2 picture and the port, for resolution and for 4:3 vs 16:9.

<sub>All pictures straight from the port on the author's own disc. No AI upscaling, no texture pack.</sub>

## FAQ

| | |
|---|---|
| **Which disc works?** | The USA release (`SLUS-203.14`) and the European PAL release (`SLES-508.77`), as an `.iso` of your own disc. Both play together online. The Japanese disc is not supported. |
| **Do I need PCSX2?** | No. The package brings the small GS/SPU2 bridge it needs. |
| **Is it an emulator with extra steps?** | No. The game's CPU code is translated to C++ once and compiled for your PC. Only graphics and sound come from PCSX2. That is why it holds 60 FPS on a Steam Deck. |
| **Why does it compile on my PC?** | The translated game code comes from your disc and must not be shared. Your PC turns your disc into your build, once. |
| **How do I play online?** | Pick Online+ in the launcher, start, then Online+ in the main menu: Quick Match, Server Browser or Create Game. The EU gateway is built in. |
| **I'm in the US, the ping is high** | The official gateway is in Europe for now. Anyone can host a gateway in one click, see [How to host](server/README.md). Tell us about it and we list it. |
| **Can I play on a LAN?** | Yes. Start a gateway on one PC in your network and everyone adds that address. |
| **Windows blocks the launcher or the setup stops at "Recompiling"** | That is Smart App Control (Windows 11). It blocks every unsigned program, and your build is compiled on your own PC, so it can never be signed. Turn it off: Windows Security, App & browser control, Smart App Control, Off. Then start the setup again. |
| **Does it change how the game plays?** | Not unless you want it to. The Original edition is the game from 2002. Every extra is a switch. |

## Documentation

| | |
|---|---|
| [ONLINE](docs/ONLINE.md) | how online play works · [host a gateway](server/README.md) |
| [STEAM_DECK](docs/STEAM_DECK.md) | setup and Game Mode on the Deck |
| [MOUSE](docs/MOUSE.md) | mouse and keyboard play |
| [WINDOWS_PORT](docs/WINDOWS_PORT.md) | how the Windows build works |
| [Launcher](launcher/README.md) | the launcher: source and how updates work |
| [BUILDING](docs/BUILDING.md) | how the game is built on your PC |
| [CHANGELOG](docs/CHANGELOG.md) | every release |
| [KNOWN_ISSUES](docs/KNOWN_ISSUES.md) | open issues |
| [FINDINGS](docs/FINDINGS.md) · [VERIFICATION](docs/VERIFICATION.md) · [PERFORMANCE](docs/PERFORMANCE.md) | the technical side: every bug found against PCSX2, how changes are checked, frame-rate work |

Found a bug? [Open an issue](https://github.com/Destinity13/TimeSplitters-2-Native-Recomp-Windows-Linux-SteamDeck/issues) with a screenshot or clip and `app/build/play.log`. Reddit and YouTube comments work too. Thank you to everyone who already did.

## How it works

```mermaid
flowchart LR
    ISO["your disc image"] --> R["PS2Recomp fork<br/>R5900 to C++"]
    ISO --> V["VU1 microcode to C++"]
    R --> B["native game"]
    V --> B
    RT["runtime: kernel · IOP · DMA · timing · network"] --> B
    B -->|GIF · SPU2| GS["PCSX2 GS (Vulkan / D3D11) + SPU2"]
    B -->|online| G["gateway (ts2-server)"]
```

PCSX2 is the reference, always. Scenes are run in PCSX2 with a scripted gamepad, the port replays the same input and
the results are compared. Fixes go into the recompiler and the runtime, the game's own code stays as it came off the
disc. Every build is numbered and tested on both discs before a package goes out, and play-tested on a real Windows PC by Lowkas.

## Legal

- Tooling and runtime under GPL-3.0 (a fork of PS2Recomp), plus a patch and bridge for PCSX2 under PCSX2's license.
- **No code, data, textures, text, audio or BIOS from the game or from Sony.** The translated game code is made locally from your own disc and never shared.
- You must own the game and dump your own disc. Do not share dumps or generated code.
- *TimeSplitters* is a trademark of its respective owners. This is an unofficial fan project, not affiliated with or endorsed by them.

## Credits

[PS2Recomp](https://github.com/ran-j/PS2Recomp) (recompiler and runtime base) · [PCSX2](https://pcsx2.net) (GS/SPU2 and
the hardware reference) · [ps2autotests](https://github.com/unknownbrackets/ps2autotests) · ps2sdk and the PS2 homebrew
community · everyone who reported bugs and sent clips.

## AI disclosure

Built by a human maintainer together with Claude (Anthropic) working as a coding agent. The maintainer sets the
direction, owns the hardware and play-testing and makes the decisions. The agent did most of the reverse engineering,
implementation, measurement and documentation. Every change is checked against the reference before it lands.
