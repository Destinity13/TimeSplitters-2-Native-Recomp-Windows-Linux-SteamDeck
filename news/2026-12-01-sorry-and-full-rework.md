# Sorry, and what happens next: a full rework of Crystal Cut

First of all: sorry. The last days were not good enough, and you deserve better.

1.4.3 brought online play and a big speed update. Then came 1.4.4, 1.4.5 and 1.4.5.1 within one day, each one fixing something the one before broke. Lights shone through walls because of a speed tweak. Mouse aiming got juddery because of a controller fix. Steady crosshair did not hold still. Online Story Co-op restarted the game on its own, signed players in by itself and let two PCs control the same player.

All of that came from the same problem: we kept stacking fixes on top of fixes instead of making sure the foundation is right. Every fix looked fine on its own, but together they got in each other's way, and our tests did not cover the setups you actually play on. That is on us.

## What we are changing

TimeSplitters 2 has been running cleanly in PCSX2 for many years, and the game is very well documented. That is our standard from now on. Instead of inventing our own workarounds, every part of the port gets rebuilt to behave exactly like the game does there.

- **A clean base.** Graphics, timing, input, sound, menus and networking run like the original by default. Shortcuts that change how the game works under the hood are going out.
- **Every feature stays.** Widescreen, mouse aiming, modern controller aiming, steady crosshair, the restored content, MapMaker, online and everything else. Each one becomes a clean option on top of that base, so switching one on can never break something else.
- **Checked against the original.** The same routes with the same input run in the port and in PCSX2 and get compared frame by frame: story levels, arcade, minigames, in-game monitors, lights, scopes and menus.
- **Tested on real setups.** Before any update goes out it has to pass every combination you actually use: mouse, mouse with a controller plugged in, classic and modern controller aiming, Steam Deck, weaker PCs, USA and PAL discs, and online with several different PCs.
- **Online Story Co-op, done properly.** No more automatic restarts or automatic sign ins. Every player keeps their own character and the normal resolution. It only comes back when it really works.
- **No new features until this is done.** No quick hotfixes either, unless something is completely broken.

## What this means for you

1.4.5.1 stays the current version for now. Arcade online, single player and everything else keep working as they do today. Known issues we are aware of: Story Co-op online, the Anaconda minigame and the uplink screen in 16:9, and LAN gateways not being found automatically.

We will post progress here as the rework moves along, with real comparisons against the original, not just promises. There is no fixed date. It comes out when it is right.

Please keep reporting on GitHub or Reddit. Your reports from the last days were clear, fast and full of screenshots, and they showed us exactly where things went wrong. Thank you for sticking with this project.

And thanks to Lukas, who has been testing every single one of these hotfixes and now says he trusts nothing anymore, not even his own aim. Fair enough, Lukas.
