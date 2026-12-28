Boing Fluid Storm for the Amiga
===============================

Fire, smoke and a bouncing checkered ball in a box: a real 3D fluid,
simulated and drawn every frame by the Raspberry Pi 4's GPU through
ogles3.library (OpenGL ES 3.1 compute shaders, and geometry shaders); the
68k only says what to do.

It starts with the ball bouncing alone; after three seconds a puff of smoke
bursts out of it and fills the box. Then the looks change by themselves --
AQUAMARINE, INFERNO, HELLFIRE, CAMPFIRE -- each blending into the next, and
from time to time the word "PiStorm" is projected into the smoke.

  BoingFluidStorm [WIDTH=w] [HEIGHT=h] [WINDOW] [PRESET=1..9] [QUALITY=0..4]
              [NOAUTO] [EMIT=0..2] [NOBOING] [NOCHECKER] [NODOTS] [NOTRAILS]
              [DOTALPHA=pct] [TRAILLEN=ms] [BYSOURCE] [NOBOX] [NOROTATE]
              [VSYNC] [BLANKER] [TIMING] [FRAMES=n] [SETTINGS=file]
              [GRID=percent] [STEPS=n] [MARCHDIV=n] [CYCLES=n] [PCSOLVER]
              [FULLPRESSURE] [MACCORMACK=n]

  WIDTH, HEIGHT  the screen (640 x 480): a 32-bit RTG mode of that size
  WINDOW         a window on the Workbench instead (a 32-bit screen)
  PRESET         the look to start with (4, AQUAMARINE):
                   1 CANDLE      small, still and warm
                   2 CAMPFIRE    a tongue of flame under a rolling grey column
                   3 SMOKESTACK  almost no fire: a thick, lazy column of soot
                   4 AQUAMARINE  wide and bright, in blue and cyan
                   5 COLD FOG    no fire at all: pale fog that creeps
                   6 BLOWTORCH   a narrow, white-hot jet
                   7 INFERNO     a roaring wall of flame
                   8 WHITE HEAT  the hottest, cleanest fire
                   9 HELLFIRE    slow deep-red flames under heavy black smoke
                 Each look has its own pair of smoke colours. Looks tuned
                 on the PC (its look editor) come in BoingFluidStorm.looks,
                 beside the program
  QUALITY        0 to 4 (Q steps through them while it runs; the fire
                 lights again at each change):
                   0 FAST      the fastest, a faint checkerboard on the smoke
                   1 LIGHT     the default: about 35 to 45 frames a second
                               on a Pi 4 at 640 x 480 with everything on
                   2 BALANCED  sharper smoke
                   3 HIGH      finer smoke, a whole solver step a frame
                   4 ULTRA     the finest: the PC's advection and solver
  NOAUTO         no auto mode: the look stays as chosen (X toggles)
  EMIT           the smoke's source: 0 the burner only, 1 the ball and the
                 burner, 2 the ball alone (the default; E steps)
  NOBOING        no ball (B toggles)
  NOCHECKER      the ball's white checks do not light the smoke (K)
  NODOTS         no dots carried by the flow (D); NOTRAILS, no trails (T)
  DOTALPHA       the dots' opacity, percent; TRAILLEN, the trails, ms
  BYSOURCE       colour the smoke by its source (the burner's, the ball's)
                 instead of alternating every 5 seconds (G toggles)
  NOBOX          no box lines and floor grid (L toggles)
  NOROTATE       the camera stays still (A toggles; the right button
                 still steers)
  VSYNC          wait for the display (no tearing)
  BLANKER        behave as a screen blanker: any key, mouse button or mouse
                 movement quits (after a second's grace), and no pointer
  TIMING         print each stage's time every 5 seconds
  FRAMES         quit after n frames
  SETTINGS       a look tuned on the PC screensaver: its settings.ini (or
                 a presetN.ini), over PRESET; its quality settings ignored
  GRID, STEPS, MARCHDIV, CYCLES, PCSOLVER, FULLPRESSURE, MACCORMACK
                 the simulation's size and the solver, over QUALITY

Keys
----
  1-9     the looks (in auto mode the turn goes on from there)
  X       auto mode on / off
  M       the next pair of smoke colours, for this look
  G       colours alternating every 5 s / by source
  E       the ball emits smoke: off / with the burner / alone
  K       the ball's white checks light the smoke
  B       the bouncing ball
  D       the dots; T their trails; , . trails shorter / longer;
          [ ] dots more / less transparent
  R       start the fire again       Space  pause
  C       the camera back            A      the camera turning by itself
  L       the box lines and floor    Q      the next quality level
  S       save the settings (PROGDIR:BoingFluidStorm.prefs)
  F1/Help the keys on the screen     Esc    close the help, then quit

Each key shows what it changed at the bottom of the screen; the frame rate
is at the top right. Holding the right mouse button and moving the mouse
turns the camera round the box; moving the mouse stirs the smoke along the
line from your eye through the pointer.

Requirements
------------
A PiStorm with a Raspberry Pi 4 (or CM4), Emu68, AmigaOS 3.x with
Picasso96 or CyberGraphX, and ogles3.library 1.1 or newer (installed, or in
this drawer as libs/ogles3.library). A 32-bit RTG screen mode.

The compiled shaders are in the shaders/ drawer: keep it beside the
program and no shader compiler is needed. With LIBS:v3dglslc3 installed the
program also works without them (it compiles its shaders once, a few
seconds, into OGLES3Cache:).

If it does not start, T:ogles3.log says why.

Licence
-------
Copyright (c) 2026 Ladislav Vojnic (ladislawv), Aleksandar Vojnic
(R-Typer). Free to use and to pass on, with credit, under Creative Commons
BY-NC-ND 4.0: not for commercial use, and no modified versions. A program
only: the source is not distributed.
The details, and the notices of what is linked into it: LICENSE.txt
(BoingFluidStorm-LICENSE.txt in the ogles3 release's Examples drawer).
