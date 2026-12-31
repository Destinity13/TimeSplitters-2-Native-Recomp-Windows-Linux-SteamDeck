<sub>[← back to README](../README.md)</sub>

# Guide: from your disc to playing online

Everything step by step. If you get stuck, the [problems](#problems) section at the end probably has it, and if not,
[open an issue](https://github.com/Destinity13/TimeSplitters-2-Native-Recomp-Windows-Linux-SteamDeck/issues).

- [What you need](#what-you-need)
- [Install on Windows](#windows) · [Linux](#linux) · [Steam Deck](#steam-deck)
- [Original or Online+](#original-or-online)
- [Updating](#updating)
- [Playing online](#playing-online)
- [LAN and hosting your own server](#lan-and-hosting-your-own-server)
- [Controls](#controls)
- [Weak PCs](#weak-pcs)
- [Problems](#problems)
- [Reporting a bug](#reporting-a-bug)

## What you need

- Your own TimeSplitters 2 disc for the PS2, **USA** or **PAL**, dumped to an `.iso` file. ([Why](../LEGAL.md#what-you-need))
- Windows 10 or 11 (64 bit), any current Linux, or a Steam Deck.
- A few GB of free space. The setup builds the game once, about 3 minutes on a desktop PC, longer on a laptop.

## Windows

1. Download `TS2-Recomp-1.4.3-windows-x86_64.zip` from [Releases](https://github.com/Destinity13/TimeSplitters-2-Native-Recomp-Windows-Linux-SteamDeck/releases/latest).
2. Extract it with **[7-Zip](https://www.7-zip.org/)** into a **new** folder, for example `C:\Games\TS2`. The built-in
   Windows extractor works too, but it is very slow with the 8000 small compiler files.
3. Run **`TS2-Launcher.exe`**. Windows may say it protected your PC: click **More info**, then **Run anyway**. The
   launcher is not signed because signing costs money every year.
4. Press **Set up** and pick your `.iso`. The launcher checks the disc, extracts it and builds the game.
5. Pick **Original** or **Online+** and press **Start Game**.

> [!WARNING]
> **Windows 11 Smart App Control** blocks every program that is not signed, and your game is built on your own PC, so it
> can never be signed. If the setup stops at "Recompiling", turn it off: Windows Security, App & browser control,
> Smart App Control settings, Off.

## Linux

1. Download `TS2-Recomp-1.4.3-linux-x86_64.tar.xz` and extract it: `tar -xJf TS2-Recomp-1.4.3-linux-x86_64.tar.xz`
2. Run **`./TS2-Launcher`** (or `TS2-Launcher.AppImage`). The only thing your system needs is `python3`.
3. **Set up**, pick your `.iso`, then **Start Game**.

## Steam Deck

1. In **Desktop Mode**, set it up like on [Linux](#linux).
2. In Steam: **Add a Non-Steam Game**, browse to the folder and add **`TS2-SteamDeck.sh`**.
3. Back in **Game Mode**, start it from your library. The launcher works fully with the Deck's buttons.

The Deck is detected automatically and gets settings for a steady 60 FPS (2x resolution). More in [STEAM_DECK](STEAM_DECK.md).

## Original or Online+

| | Original | Online+ |
|---|---|---|
| What it is | TimeSplitters 2 as it came out in 2002 | the same game with an online lobby on top |
| Unlocks | earned like in 2002 | everything unlocked from the start |
| Online | the PS2 LAN mode, through a gateway | lobbies, server browser, online Story co-op |
| Saves | its own | its own |

You can switch any time in the launcher. Crystal Cut content (new maps, characters and so on) works in both and has a
switch for every piece in **Options, Crystal Cut**.

## Updating

The launcher looks for updates when you open it and installs them by itself. **Check for updates** under the start button
looks for one at any time and asks before it installs. Your saves and settings are kept. If the update changes the game
code, the launcher sets the game up again by itself, which takes a few minutes. You do not need the disc for that.

Coming from **1.2 or older**? Extract the new version into a new folder and set it up once. To keep your saves, copy
the `savedata` folder from the old folder into the new one.

## Playing online

The launcher picks the **server**. The games themselves are created and joined **in the game**.

1. In the launcher open **Online**, enter a nickname and pick a server. The official EU server is already there.
2. Press **Play Co-op Story** or **Play Arcade**. After you picked your profile, the game opens the matching list by itself.
   Everybody who wants to play together picks the same server and the same button.

Already in the game? **Co-op Story** and **Multiplayer** are entries of the main menu.

### Story co-op, up to 4 PCs

1. **One player:** Co-op Story, **Create Co-op Game**, then choose level and difficulty.
2. **Everybody else:** Co-op Story, **Join** (name of the host), then **Ready**.
3. **The host:** **Start Co-op**. It starts once everyone is ready. The games restart by themselves and load the level.

Every player gets a full screen, cutscenes play for everyone. All PCs need the same version of Crystal Cut and the same disc
region (USA or PAL).

### Arcade, up to 8 players

1. **Multiplayer**, then **Server Browser** lists every open game, with **Create Game** on top. **Quick Match** puts you into the fullest open game.
2. In the lobby: pick your character, the host sets the match up, everyone votes on the map, then the host starts.

If a match is already running, you join for the next round. If it is full, you watch and take the next free slot.

## LAN and hosting your own server

**In one network (LAN):**

1. **PC 1:** launcher, **Online**, **Host your own server**, **Start server**. Pick it in the list (`localhost`) and press **Play Co-op Story** or **Play Arcade**.
2. **PC 2:** launcher, **Online**, press **Refresh**. The server of PC 1 shows up with a **LAN** mark. Pick it and press the same button.
3. Go on like above: one creates the game, the other one joins.

PC 2 doesn't see it? PC 1 shows its address under **Host your own server**. Type it into **Direct address** on PC 2 and press **Add**.
If it stays unreachable, the firewall of PC 1 blocks port **27713 (TCP and UDP)**. The router doesn't matter for LAN.

**With a password:** type it in before you press **Start server**. Your own launcher fills it in for you, everybody else is asked for it
and hears at once if it is wrong. The launcher on PC 1 has to stay open, closing it stops the server.

**For friends outside of your network:**

- **Easy way:** start the server in the launcher like above. Open port **27713 TCP and UDP**
  on your router and give your friends your public address. They add it under **Direct address**.
- **On a server or VPS:** `./ts2-server --name "My gateway"`. Options, building it yourself and a hardened systemd
  unit: [server/README.md](../server/README.md)

Running one that is online most of the time? Add it to [servers.txt](../server/servers.txt) with a pull request and it
shows up for everyone.

## Controls

**In the game:** F1, Guide or Select+Start opens the settings menu · F9 FPS counter · F11 or Alt+Enter fullscreen · F12 screenshot.

**Mouse and keyboard:** click into the game to capture the mouse. Mouse look, left fire, right zoom, middle or Q
secondary fire, E or Space use, R reload, C crouch, wheel weapon, WASD move. [More](MOUSE.md)

**Gamepads:** any modern pad through SDL3, with rumble. **Modern aiming** (aim with the right stick like in newer
shooters) and **auto aim** are options under Controls. **Steady crosshair** turns off the aim sway.

Everything can be rebound in the game menu.

## Weak PCs

1. In the launcher go to **Options** and pick the **Performance** preset, or in the game menu **Weak PC**.
2. Set **Resolution** to **1x** or **Auto**. On a laptop screen 1x already looks sharp.
3. Turn on the FPS counter (F9) and play a busy level. If it still drops, set **Anisotropic filtering** and **Sharpening** off.
4. Close browsers and other games in the background. On laptops plug in the charger, many slow down on battery.

Since 1.4.3 the game no longer copies the picture back from the graphics card every frame and is built with a profile
from real play. If your PC still can't hold 60 FPS, please tell us your CPU and GPU in an issue: that is exactly what
we want to fix.

## Problems

| Problem | What to do |
|---|---|
| The setup stops at "Recompiling" on Windows 11 | Smart App Control, see [Windows](#windows) |
| The setup stands still at 93 % on Windows | Since 1.6.7 it tries two other ways by itself. If all of them get stuck: restart the PC, keep the game folder out of OneDrive, put it on the exclusion list of your virus scanner for the setup, then try again. If that does not help, send `app/build/setup.log` |
| The game does not start on Windows, "exited (code 1)" | Since 1.6.8 the launcher shows the reason and starts the game even when PowerShell is locked on your PC. If Windows or a virus scanner blocks it, put the game folder on the exclusion list |
| "Disc not recognized" | Only the USA and PAL discs work, as a plain `.iso`. Compressed images (`.chd`, `.cso`) have to be converted back to `.iso` first |
| Black window or no picture | Update your graphics driver, then open an issue with `app/build/bridge.log` |
| No sound on Linux | Check that PipeWire or PulseAudio is running |
| The mouse does nothing | Click into the game window once to capture the mouse |
| High ping online | The official gateway is in Europe. A gateway near you helps, anyone can host one |
| Slow or stutters | See [Weak PCs](#weak-pcs) |

## Reporting a bug

**The quick way (from 1.6.9):** press **Report a problem** in the launcher, bottom right, or in the window that opens when something fails. It packs all logs into one zip (names, IP addresses and folders are taken out), opens a GitHub issue that is already filled in and shows you the zip. Drag it into the text box and send it. The second button does the same for our Discord.

By hand:

Open an [issue](https://github.com/Destinity13/TimeSplitters-2-Native-Recomp-Windows-Linux-SteamDeck/issues) with:

- what happened, and where in the game
- a screenshot or a short clip, if you can
- the file **`app/build/play.log`** from your game folder (and `app/build/bridge.log` for picture problems)
- your system: Windows, Linux or Deck, CPU and GPU

Reddit and YouTube comments work too. Every report helps, thank you!
