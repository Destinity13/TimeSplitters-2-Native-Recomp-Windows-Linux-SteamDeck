# Devlog: Our own renderer

![Anti aliasing off and 8x, 3 times zoomed](img/devlog-own-renderer-msaa.png)

Until now the picture of the port was drawn by the graphics part of PCSX2. Everything else (game code, VU1, sound processor) was already native. As of this week the picture is ours too: a GPU renderer built from the drawing code of the port, checked pixel by pixel against the old one.

## Why

With our own renderer we decide how the picture is made. That gives us things the old way could not do for this game, and it lets us fix the slowdowns on weak hardware at the root.

## What it does today

- Pixel exact: 120 of 120 test frames identical to the reference, with and without anti aliasing
- Real anti aliasing (MSAA 4x and 8x): 60.7 and 60.4 fps on PC
- 144 Hz with in-between frames: the game still runs its logic at 60, the renderer builds the pictures in between from the moving geometry
- AMD FSR 1 upscaling
- OpenGL and Vulkan, Vulkan is pixel exact as well

## Steam Deck

Same test scene, our renderer:

- 45 fps this morning, 60.9 fps now
- Worst second in the heavy part: 38 fps before, 58 now
- Seconds under 58 fps: 28 of 61 before, 0 of 54 now

The cause of the drops: the game reads one picture back from the GPU every frame for its light flare test, and the game thread stood still for up to half of every second waiting for that. The renderer now hands over the result of the frame before, which the GPU has long finished. The game plays exactly the same, we compared it at every test point.

For comparison, the old PCSX2 graphics on the Deck in the same scene: worst second 41 fps, 4 seconds under 58.

## PC

CPU use of the whole game with our renderer went from 0.365 to 0.213 cores today. One of the bigger changes: the parser used to be woken up 57,000 times a second, now it is about 750.

## What still needs to move over

Our renderer becomes the only renderer, the old one stays in as a hidden fallback. Before that goes out, everything the old one could do has to work with the new one:

- Higher internal resolution (real, not just upscaled)
- Texture packs and HD text
- FXAA, CAS, brightness, contrast, saturation and TV shaders (now fed through the same filter chain, being tested)
- Texture filtering options
- The Temporal Uplink map does not show yet, we found the cause area and are on it

After that: FSR 3 and 4, and a Windows test round.

## Lukas corner

Lukas asked why we need a new renderer when the old one worked. He also still uses the charger that came with his first phone.
