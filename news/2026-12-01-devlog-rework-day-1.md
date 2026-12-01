# Devlog: Rework Day 1

![Siberia roof gun, mounted with modern controller aiming and firing](img/devlog-rework-day-1.jpg)

Quick update on what we are doing right now and why things look a bit quiet.

We stopped patching single bugs and started a full rundown of the game instead. The goal is simple: every level, every special object and every control setup has to work like on a real PS2, and we want to prove it with tests instead of guessing.

## What happened today

- We mapped every function in the game, over 6800 of them, and matched a big part to the names from the first TimeSplitters. We now know what each part of TS2 actually does.
- We built a tool that plays the same moment of a level in our port and in PCSX2 and compares the pictures. All 10 story levels went through it. Most match, and where they don't we now know why.
- We built tools that put the player right next to any object in any level and run the test on their own. No more walking there by hand.
- We listed every special thing in the story: turrets, remote guns, switches, levers, lifts, cameras and cartridges. Around 1200 objects with their position.

## Fixed (comes with the next update)

The turret bug many of you reported: fists instead of shooting. With modern controller aiming our aim helper undid the small turn the game does when you get on a gun, so you never actually got on it. That is fixed, and the Siberia roof gun was tested with classic controls, modern aiming and mouse.

## Tested

19 usable specials across all story levels with classic controls, modern aiming and mouse: alarm buttons, switches, lift buttons, security cameras, the NeoTokyo splitter switch, the Atom Smasher big switch, and the guns on Planet X and the Space Station. The Anaconda minigame starts and plays with all three.

## Next

- NeoTokyo rain looks stronger than in PCSX2, we are checking that
- Astrolander and RetroRacer
- PAL 60 Hz, Steam Deck and story co op checks
- Then the rest of the rundown, the new online and release 1.5

1.4.5.1 stays the current version until then.

Lukas helped too. He watched the bots shoot each other for an hour and called it QA.

It takes a bit longer this way, but it is going to be huge. Thanks for every report and screenshot you sent, they all ended up on the list.
