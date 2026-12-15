# Stud Wars

A native Windows port of **LEGO Star Wars: The Video Game** for the Nintendo GameCube (GL5E4F), rebuilt
from a decompilation of the game's own code. The game runs as ordinary C++ on the PC instead of under
an emulator. Graphics, input and the memory card go through [aurora](https://github.com/encounter/aurora),
and sound through SDL3.

This is a fan project and a work in progress. Much of the game runs and plays, but some parts aren't
ported yet. When the game reaches one of them, the port notes it in its play log (see below).

## You need your own copy of the game

This repository has **no game data**. You need a disc image of *LEGO Star Wars: The Video Game* for
GameCube that you made from your own disc, as a plain `.iso` or `.gcm`. Compressed images (`.rvz`,
`.wia`, `.gcz`, `.ciso`, `.nkit`) are refused; Dolphin can convert them to a plain `.iso`.

## Building

You need:
- Windows 10 or 11, 64-bit;
- Visual Studio 2022 or later, with C++;
- CMake 3.25 or later;
- Python 3;
- Git.

Then run:

```
decomp\build_lsw.bat
```

The script configures and builds `decomp\port\build\RelWithDebInfo\StudWars.exe`, then runs a short
start-up test without a window. On the first build, CMake downloads the dependencies (aurora, Dawn,
SDL3 and others), which takes a while, and applies the port's small changes to aurora
(`decomp/port/cmake/aurora_patches`).

Put your disc image (`.iso`) in the repository's top folder before building, and the build uses it as
the default: the start-up test runs on it, and the launcher starts with it already chosen. Otherwise
the test stops with "No disc image given", and you pick the image in the launcher.

## Playing

Start `StudWars.exe`. The launcher opens first:
1. Pick your disc image with **Browse...**. The launcher checks it, then plays the disc's own music.
2. Press **PLAY**.

Your choices are saved in `studwars.ini` next to the program.

**Keyboard** (a gamepad works too):

| Keys | GameCube control |
| --- | --- |
| WASD | main stick |
| IJKL | C stick |
| arrow keys | d-pad |
| Space / Enter | A |
| Backspace | B |
| E | X |
| R | Y |
| Tab | Z |
| Q / F | L / R |
| Escape | Start |

**Other keys:**
- **F1** opens the options: display mode, widescreen, resolution, anti-aliasing, frame rate, skipping
  cutscenes, and Quit to launcher.
- **F9** marks a moment in the play log and saves a screenshot beside it. Press it when something looks
  wrong; that helps track down the problem.

Saves go to a virtual memory card in `%APPDATA%\LSW\memcard`.

## What's in this repository

| Folder | Contents |
| --- | --- |
| `decomp/port` | the port: game code (`src/game`), the engine (`src/nu2`), the PC side (`src/platform`), build files and generators |
| `decomp/tools` | Python tools used to study the game: disc reader, disassembler, symbol matching, Ghidra scripts |
| `decomp/analysis` | function names and address tables the build uses |
| `decomp/docs` | notes on the decompilation, stage by stage |

`decomp/port/README.md` goes into more detail: command-line options, test and trace switches, the play
log, and the code layout.

## Legal

Stud Wars is an unofficial fan project, not affiliated with or endorsed by LEGO, Lucasfilm, Disney,
TT Games, Eidos or Nintendo. *LEGO*, *Star Wars* and the game itself belong to their owners. No game
code or data is included here; you need your own copy of the game to play.

The project's own code, tools and docs are under the MIT License (see `LICENSE`).
