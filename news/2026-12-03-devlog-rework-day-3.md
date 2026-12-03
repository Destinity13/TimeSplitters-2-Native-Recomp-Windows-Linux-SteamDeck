# Devlog: Rework Day 3

![Siberia at the same three spots: original look (top), remaster 4x (middle), remaster with a wider field of view (bottom)](img/devlog-rework-day-3.jpg)

Day three of the full rundown, and most of it happened overnight. We are still going through everything, system by system, against the original game. It takes a while, but every fix gets tested before it goes anywhere.

## Fixed (comes with the next update)

- **Mounted guns with the mouse** (#48). On the Siberia roof guns the mouse turned the player instead of the gun. Now the mouse turns the gun, tested on Siberia (USA and PAL), Planet X and the Space Station.
- **Modern gamepad aiming with a mouse plugged in** (#32, #50). A small push on the right stick for fine aiming fell back to the classic aiming. Now the pad keeps aiming until you really move the mouse. Tested with a real gamepad signal.
- **Dead right stick on guns and camera terminals.** With "mouse and gamepad together" the right stick of the pad did nothing on mounted guns and security cameras. Fixed.
- **Field of view slider is back.** Lamps keep their light stars at a wider view, effects and the gun in your hand stay in place.
- **PAL challenge timer** (#33): checked again, exact to the tenth.

## Tested

- Every graphics switch in every resolution and aspect ratio again, plus all 17 content switches
- No stutter in play: in Siberia and in a bot deathmatch not a single frame took longer than 25 ms, at 4x and auto resolution, even with the game limited to 2 CPU cores
- The current build is up to 10 percent faster than 1.4.5
- Story co op with a slow guest on a busy PC stays in sync for the whole level
- Frame by frame against the original in PCSX2, and the regression suite: 7 out of 7 passed

## Still open

- Ground textures while turning: we cannot reproduce it yet. A short clip and a play.log would help a lot.
- The remote controlled sentry guns need a save game further into the level to test
- Steam Deck, Windows laptop and real controllers before anything goes out

1.4.5.1 stays the current version until everything is green.

Lukas has been told the new co op is ready for testing. He replied by asking if the security cameras also work for watching his fridge.

Thanks for every report, clip and screenshot. All of it is on the list.
