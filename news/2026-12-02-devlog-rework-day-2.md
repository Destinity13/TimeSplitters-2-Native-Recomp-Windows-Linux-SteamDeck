# Devlog: Rework Day 2

![Online story co op on two PCs, each player with their own full screen view](img/devlog-rework-day-2.jpg)

Day two of the full rundown. Lots of testing, a rebuilt co op and a few bugs that were hiding in plain sight.

## Story co op, rebuilt from scratch

Story co op now has its own entry in the main menu, right below Multiplayer. Open it, pick the level and the difficulty, press start. No more walking through hidden menus, no more players signing in as "A" and "B", everyone shows up with their own name and keeps their own graphics settings. It was tested with 2 and 3 players on one PC and with 2 and 3 PCs online, and every PC gets its own full screen view, in the USA and the PAL version.

Multiplayer works the same way now: pick the mode and the map, everyone lands in the match. Thanks to abouttimeaudio for pushing us to rethink the lobby (#47).

## Fixed (comes with the next update)

- **Medals in the PAL version.** Challenge times were checked with the 50 Hz values while the game ran at 60 Hz, so a gold time like 18 seconds on Pane in the Neck only gave silver. All challenge limits are converted now. Thanks to iOxyde_ for the report!
- **Health arc option.** The low stimulus option for the health arc also darkened tunnels, guns and other objects. It now works on the arc itself and nothing else.
- **Ultrawide in the PAL version** was always shown at 16:9 with bars. It now fills a 21:9 screen like the USA version.
- **Kill feed in story mode** ("Nikolai suicided" and similar) only shows in arcade matches again (#49). Thanks to PassengerConfident32 for reporting it too.
- **LAN gateways** now show up in the server list on their own, also when you host the gateway on the same PC you play on. No more typing IP addresses (#44). Thanks to envyeleven22 for testing it so thoroughly.
- **MapMaker key help.** If you play with keyboard and mouse, the MapMaker now shows which of your keys stands for which PS2 button.

## Tested

- Every graphics switch in every resolution and every aspect ratio, USA and PAL, almost 700 pictures, plus 21:9, aim mode, menus and cutscenes
- All 45 Arcade League matches, all 21 challenges, the original LAN mode of the game with two players, Extended Easy and the MapMaker options
- Slow PCs: the game holds 60 FPS even when we limit it to a single CPU core
- The full regression suite: 7 out of 7 passed

## Still open

- Ground textures that seem to change while the camera turns (new report, thanks PassengerConfident32). We are comparing it frame by frame with the original in PCSX2 right now.
- A crossbow test for #21
- Steam Deck, Windows laptop and real controllers before anything goes out

1.4.5.1 stays the current version until everything is green.

Lukas is next in line to test the new co op. He already asked if he can be player 1 and player 2 at the same time, so at least one of them wins.

Thanks for every report, clip and screenshot. All of it is on the list.
