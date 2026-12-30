<sub>[← back to README](../README.md)</sub>

# Playing through RecompLauncher

[RecompLauncher](https://recomplauncher.com/game/timesplitters-2-native-recomp-windows-linux-steamdeck) installs the game, sets it up from your disc image, updates it and keeps your
achievements. Everything it needs to know is in [`recomplauncher.json`](../recomplauncher.json), which is at the top of every release package.

## For players

1. Install **TimeSplitters 2** in RecompLauncher and pick your disc image (`.iso`, USA or Europe). It is checked and the game is built from it, once.
2. Change resolution, picture shape, controls and so on under **Settings** on the game's page. The game's own menu (F1) has the rest.
3. Press **Play**. The game starts straight away, without our launcher in between.

After an update the setup runs again by itself. When nothing of the game changed, that takes a moment, otherwise the few minutes of a new build.

| What | Where, inside the game's folder of RecompLauncher |
|---|---|
| Saves | `savedata`, for Online+ `savedata_onlineplus` |
| Settings, profiles, Online+ statistics and rank | `recompdata/config/ts2-recomp` |
| Screenshots (F12) | `recompdata/screenshots` |
| Shader cache | `recompdata/cache` |
| Logs | `app/build` (`play.log`, `setup.log`) |

RecompLauncher backs up the saves and the settings after every session.

**You already played through RecompLauncher before this version?** Your saves stay where they are. The settings, the Online+ statistics and your Online+ rank
start fresh once, because they now live in the game's own folder instead of your user folder (`%APPDATA%\ts2-recomp`, `~/.config/ts2-recomp`). The old files
are not touched. To take everything along, copy that `ts2-recomp` folder into `recompdata/config` before you play Online+ again. Your rank hangs on the file
`onlineplus_profil.ini` in it.

**Our own launcher** still works from there: turn Easy Setup off for the game in RecompLauncher. Its updater is off in that case, RecompLauncher installs the updates.

## For developers: the command line

`TS2-Launcher.exe` on Windows and `TS2-Recomp.sh` on Linux take the same two calls, without any window of ours. Other launchers can use them too.

| Call | What it does |
|---|---|
| `--prepare --game=<iso>` | checks the disc image and builds the game. Prints `progress 0.42 text`, for a wrong disc image `wrong-input game <reason>`, and the reason last when it fails. Exit code 0 = ready. A game that was built from the same package and the same disc is kept: `progress 1 Already built` |
| `--play --game=<iso>` | starts the game and waits for it. The exit code is the one of the game |

| Exit code of `--play` | Meaning |
|---|---|
| 3 | the graphics could not start (OpenGL 4.5 is needed) |
| 4 | the disc image is not there |
| 5 | the game's folder cannot be written to |
| 6 | the game is already running from this folder |
| 7 | Windows did not let the game start (an antivirus for example). The reason is in `app/build/play.log` |

What is different when `RECOMPLAUNCHER=1` is set: settings, caches and screenshots go to `RECOMPLAUNCHER_DATA`, our updater is off, and with
`RECOMPLAUNCHER_MODE=bigpicture` the game starts full screen. Without these variables and without the calls above nothing changes.

`app/BUILD_ID` in the package is a checksum over everything the game is built from. The setup notes it in `app/build/ts2/BUILT_FOR` when a build has finished
and takes the note away before the next one starts, so a build that was cut short never counts as finished.
