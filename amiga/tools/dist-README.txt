VVVVVV for the Amiga 500
========================

VVVVVV is a commercial game! The author has given special permission to make
this port available for free. If you enjoy the game, please consider purchasing
a copy at http://thelettervsixtim.es

This is a non-commercial port to the Amiga (a platform without an official
build), made under the exception in the game's "License exceptions.md".
Game design, code, graphics and sound: Terry Cavanagh and contributors.
Music: Magnus Palsson (SoulEye). Amiga port: see the project page
https://github.com/mirq/VVVVVV (branch amiga-port).

Requirements
------------
- Amiga 500 or better, 68000 is enough, OCS chipset, PAL display.
- Kickstart 1.3 or later.
- 1 MB chip RAM and 1 MB other RAM (slow or fast).
- Hard disk for the version with music (the music is streamed from disk,
  about 20 MB). Without the music/ folder the game runs with sound effects only.

Installing
----------
Copy the VVVVVV drawer anywhere on your hard disk. Start vvvvvv.exe from a
Shell in that drawer (it loads data/ relative to the current directory):

    cd Work:VVVVVV
    vvvvvv.exe

Saves are written to the saves/ drawer next to the program.

Controls
--------
Keyboard: cursor left/right = move, Z / V / Space / cursor up/down = flip,
Enter = map, Esc = pause menu, R = restart from checkpoint.
Joystick in port 2: left/right = move, fire = flip, up/down = menus.

Differences from the PC version
-------------------------------
- The game logic runs at 25 ticks per second (PAL), 83% of the original speed.
- 32 colours on screen; the two rainbow rooms of the secret lab use 15 colours.
- Music is streamed at 8 kHz mono.
- No level editor, custom levels or translations.
