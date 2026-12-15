# Stud Wars: LEGO Star Wars: The Video Game (GameCube) on Windows

Stud Wars is the port's name (since 2026-12-14; it was LSW). The executable is `StudWars.exe`, its
settings `studwars.ini` (an old `lsw.ini` is read when that is missing). Code, CMake target and test
switches keep `lsw` / `LSW_`; the memory card stays in `%APPDATA%\LSW`.

A port of the GameCube game (GL5E4F) built from its decompilation (`decomp/`), on
[aurora](https://github.com/encounter/aurora) (GX / VI / PAD / CARD on the PC) and SDL3.

## Build
`decomp\build_lsw.bat` (Visual Studio 2022+, CMake 3.25+, Python 3): configures `port\build`, builds
`StudWars.exe` (RelWithDebInfo) and runs the headless boot test into `decomp\port_boot_log.txt`.
Dependency sources (aurora, Dawn, SDL3, ...) are reused from the Sims 2 port's build
(`LSW_DEPS_FROM`, default `Q:/Claude/SIMMY/decomp/build/_deps`); empty = download.
A downloaded aurora gets the port's patches at configure time (`cmake/LswAuroraPatches.cmake`, the Sims 2 port's
five `cmake/aurora_patches`; the port needs 0003, `aurora_card_set_base_dir`). A reused tree already has them.

## Run
`port\build\RelWithDebInfo\StudWars.exe [--iso <image>] [--headless] [--frames N] [--level <name>] [--scene <path.csc>]`

Without arguments it boots like the game: the level loop starts at the titles level (stage 6).
- `--iso`: a plain GameCube .iso / .gcm (compressed images are refused with a message). Default: the .iso next to
  `decomp\` (found by CMake).
- `--headless`: no window (tests); default 60 frames.
- `--level <name>`: the game's "LEVEL <name>" boot argument: start in that level (table name, e.g. `Negotiations_A`;
  else the first containing the text; `map` = Map_E).
- `--scene <path.csc>`: draw this scene instead of the level's through the display-list manager, stand-in camera (e.g.
  `Levels/Episode_I/Chapter_01/Negotiations_a/negotiations_a.csc`).

Environment: `LSW_VIEW="yaw pitch distance"` fixes the scene camera (degrees, degrees, x scene radius);
`LSW_VIEW_AT="x y z radius"` orbits that point instead (the players' positions are in the log);
`LSW_WINDOW_PNG=<file>` with `--frames N` saves the frame drawn 10 before the end; `LSW_SCENE_SURVEY=1` loads
every scene on the disc, checks every display list, runs two manager frames per scene and exits (0 = all
parse, nothing refused). Debug: `LSW_FILE_ORDER=1` (old file-order walk), `LSW_DL_ITEMS_ALL=1` /
`LSW_DL_INSTANCES_ALL=1` (also prototype items / special instances), `LSW_DL_CHECK=1` (culling cross-check).
`LSW_LEVEL_SURVEY=1` sets up and loads every level once and exits; `LSW_LEVEL_CHANGE="<frames>:<name>[,...]"`
asks for the next level after that many frames (stand-in for the game code that does it).
The game camera (800AD4C4): the titles level's "point_cam" spline (mode 3), the player camera on the socks
(mode 1); only levels in another mode keep the orbit stand-in.
`LSW_PAD_TEST="<read>:<BUTTONS>[,...]"` holds buttons (A, B, X, Y, Z, START, UP, DOWN, LEFT, RIGHT, L, R joined
with `+`, or `0x` + a PAD mask) on pad 1 for 2 pad reads from that read, or `<read>-<to>:<BUTTONS>` over a range
(headless: pad 1 counts as plugged in).
`LSW_STICK_TEST="<from>-<to>:<x>,<y>[;...]"` holds pad 1's main stick (-1..1) for those reads.
`LSW_FOLLOW="radius [pitch]"` orbits player 1 (yaw from `LSW_VIEW`); the orbit goes through the game camera
record (left-handed: pictures before 2026-12-03 were mirrored). `LSW_TRACE_PLAYER=1` logs player 1 every 15 frames.
(with `ground` = +0x285 / +0x1065 / +0x107C, vy, the floor +0x220 and the flagged floor DAT_8040AE64). `decomp/tools/dolwatch.py` logs the same bytes from a running
Dolphin, once per game frame, to compare.
Terrain: `LSW_TRACE_TERRAIN=1` logs the terrain load and its platforms, `LSW_TRACE_SWEEP=1` player 1's terrain
sweeps (with the last contact record), `LSW_TRACE_NAN=1` NaN checkpoints in the sweep state (8040AE5C).
Platforms: `LSW_WATCH_PLATFORM=<n>[:<every>]` prints platform n's new / old translation every <every> frames (15),
`LSW_WATCH_PLATFORM_ROWS=1` adds the matrix rows, `LSW_TRACE_PLATFORM_TURNS=1` (or 2) the platforms whose heading
changes. Test hook (not in the original): `LSW_START_POS="x y z"` places player 1 there at spawn.
Pushers (801031E0): `LSW_TRACE_PUSHERS=1` prints pushes and every 60th list entry. Test hook (not in the
original): `LSW_PUSHER=<instance>` adds that display-scene instance as a pusher every frame (the producers
8010682C / 8012228C are not ported, so the list is otherwise empty).
Obstacles (config.c 8010CD84's obstacle section, `game/obstacles`): `LSW_TRACE_OBSTACLES=1` dumps every record
Obstacles also print each reset's ,shove parts with their platform and a part's first push (8010682C). Test hook
(not in the original): `LSW_OBSTACLE_RESET=<name>` resets that obstacle (80105DEC) on the first frame.
`LSW_TRACE_TUBES=1` prints each tube / zip-up as configured (8011A0EC / 80118A44) and each creature entering
or leaving a tube (800EC0A0). With it, zip-ups print their three points, and a creature that takes, tops or
lands from one (800EB958 / 800ED648) is logged. So is every jump and landing (800ED648; with kinds: flips, air jumps, Grievous' spin, lunges and slams). `LSW_WEAPON_OUT=1` (not in the original) keeps the players' weapon out (+0x7B4), for the air attacks. `LSW_TRACE_ATTACKS=1` logs drawing / putting away the weapon, combo swings, blocks, the attack behind and their targets; `LSW_TRACE_ANIM_BLOCKS=1` logs every anim record the characters' .txt anim blocks set (80114AE8). `LSW_TRACE_ATTACKS=1` also logs the blades' hits (800F13BC): the creature a blade touches, damage and hit points, deaths and removals, shield hits and smacked Force objects. `LSW_TRACE_AI=1` lists the level's .ai2 spawn records (80086A04) and logs the creatures placed from them (800A4E68), the counts at mode start (800A53DC) and what each death leads to (800D0964). `LSW_TRACE_SCRIPTS=1` logs the AI scripts: files loaded (8007E3CC), the scripts set (8007ECB8), each action started, state changes with the condition that caused them, messages and activations, and the words not ported yet. It also logs each creature snapped to a locator (SnapToLocator). `LSW_TRACE_MOVE=1` logs each AI creature's path, link, anchor, stick speed and velocity while it has somewhere to go (8008794C). `LSW_TRACE_AWARE=1` logs each creature's opponent as it changes (80127FF8) and each shot EngageOpponent fires (8012FD28). `LSW_TRACE_BLASTS=1` (not in the original) logs the creatures' shots (800F9374), each bolt spawned (800B6D94), its terrain tests and its end (800B7870). It also logs bolt hits on creatures (800B6078: deflections, ricochets), the end effects (800B5DB8) and the draw (800B7F70). `LSW_TRACE_SPECIALS=1` shows the game specials table's missing-special warnings (800BA628). `LSW_TRACE_DEBRIS=1` (not in the original) logs the particle effect files loaded (8006A6C8: records, emitters, bytes read), the effect tables (800911D0) and every effect call (800958F8 / 80095A44 / 800959D4) with its name, each spawn (instance, particles, blocks, the last particle made), each burst's blocks and end, the placed emitters started (8006AD0C), the level .anm's entries and effects (80065C14 / 80064E6C), and every 300 frames the particle pools in use; every 60 frames the draw's counts (nodes walked, quad lists, quads, shape tables; 80060F58). `LSW_NO_HAZE=1` (not in the original) skips the heat haze's pass (class 7, 80064984), for A/B tests.
and part; the line "[obstacles] N obstacles, M parts" always prints. `game/cut_names.inc` is generated by
`tools/dol_tables.py`.
At level start (801056B0, 80105884, 8010500C) the same trace prints lock doors and their interfaces,
gadgets' portal rooms and chains. Scene portal sets: `nu2/nuportal` (TROP, 8001E430).
Doors open and close (801070BC): the trace prints a line whenever a door's state bits change.
Door triggers (80118478 / 80107828): the trace lists each one's pads and prints when it fires.
Gadgets (80107DA4) and chain steps (801052F0): the trace prints each gadget start and chain step.
Force objects and blowups (force.cpp): `LSW_TRACE_FORCE=1` prints each record and blowup record.
It also prints players' Force uses, done records, records going back, records released for reuse and
records broken (80120EF8: effects, player, minikit ordinal); the record list shows each push radius.
Each line-of-sight check that hits terrain prints `[force] sight`: the hit platform, the record's own, blocked.
Test hook (not in the original): `LSW_WATCH_FORCE=<record>[:<every>]` prints that record's type 8 group (or the
record) every <every> frames (15): flags, animation time / end / rate, factor, +0x68, user, drawn; for a slide
record also its offset, place on the stack, offset below and its slide area (state, count, length, top).
Camera: `LSW_TRACE_SOCKS=1` logs the level's socks (splines, config blocks, points / bounds), `LSW_DUMP_SPLINE=<substr>`
prints matching splines' points, `LSW_TRACE_CAMERA=1` logs the camera every 15 frames.
Scene animation: `LSW_TRACE_SCENE_ANIM=1` logs the level scene's instance animations (LBAI records) at the first
update, then the playing ones every 60 frames.

## Controls
Keyboard on pad 1 (aurora): WASD main stick, IJKL C stick, arrows d-pad, Space / Enter A, Backspace B, E X, R Y,
Tab Z, Escape Start, Q / F L / R. F1: the options overlay. Gamepads through aurora. The title menu: up / down, A selects, Y goes back
(the game's own mapping). In a level the main stick (WASD or d-pad) walks player 1. New Game goes to the map; Options works (left / right for the volume); Load Game reads
the memory card.

## Launcher
`StudWars.exe` started by hand opens the launcher first (src/platform/launcher.cpp, PC only): pick the disc image (Browse...
or type the path), checked as LEGO Star Wars (any region, GL5xxx); once it checks out the launcher plays the disc's
own music until PLAY (default Dexter's Diner, Audio\_Music\DexInside.gcm; the Track list / arrows pick any of the
disc's Audio\_Music tracks, decoded like the game's streams). Settings in `studwars.ini` next to StudWars.exe (iso=, launcher=,
music=, track=, skipcuts=). "Skip cutscenes with A" (skipcuts=, on by default) is a PC addition, not in the original:
A skips the cutscene playing (Start still skips the opening crawl, as on the console).
In game, F1 opens the options overlay (PC addition, not in the original; the game is held while it is open): display
mode (window / borderless / exclusive full screen), aspect ratio (4:3 or widescreen), render resolution, anti-aliasing
(at the next start), anisotropic filtering, graphics API (at the next start), vsync and frame rate (60 as the original,
up to 240 or unlimited), "Skip cutscenes with A", Resume and Quit to launcher. Saved in studwars.ini (display=, window=,
mode=, aspect=, res=, msaa=, aniso=, api=, vsync=, fps=). Vsync off frees the frame rate only with Vulkan (Direct3D still
waits for the display). Skipped by --headless / --frames / --level / --scene /
--no-launcher / LSW_ROUTE (scripted runs), forced by --launcher; `--iso` overrides the saved image.
LSW_LAUNCHER_TEST=<s> presses PLAY after s seconds (tests).

## Play log
Every window run writes a play log to `decomp\playlogs\play-<date>-<time>.txt`: everything the port prints (unported
functions and AI script conditions / actions reached, menus not ported, unknown commands, crash reports), each line
stamped with the time, the frame, the level and player 1's character, position and hearts; plus `[play]` lines
(player 1's character changes, hearts lost, a heartbeat every 30 s). **F9** writes a `[play] MARK` line and a
screenshot beside the log (`_mark<n>.png`): press it wherever something looks wrong. On exit the log ends with every
unported function reached and how often it ran. `LSW_PLAYLOG_DIR=<folder>` another folder, `LSW_PLAYLOG=<file>` one
file (headless runs too), `LSW_NO_PLAYLOG=1` off; `LSW_PLAYLOG_MARK_AT=<frame>` presses F9 (tests). Most lines while a
level loads are the game's own "Unable to find special" messages (the original prints them too).

## Memory card
aurora's CARD as a folder of .gci files: `%APPDATA%\LSW\memcard\USA\Card A` (`LSW_MEMCARD_DIR=<folder>` for
another one; a GameCube save "4F-GL5E-FILE_V6.gci" can be copied in). `LSW_TRACE_CARD=1` logs the driver's
states. `LSW_CARD_TEST_SAVE="<slot>[:<studs>]"` saves the progress block to a slot (0..2) through the game's
save requests (the save menus aren't ported yet). While the card has no save, aurora logs "Failed to open file:
FILE_V6"; the game reads that as "no save data".

## Layout
- `src/platform`: PC side. `pc_main.cpp` (arguments, disc, aurora, frame boundary), `gcm_disc` (reads the disc
  image directly; from the CT port), `stub.cpp` (unported-function log), `crash_report.cpp`.
- `src/nu2`: the Nu2 engine (`nu2api.legogc`). `nufile` = nucore/nufile.c, `nustring`, `nugscn` = nu3d/ngc/nugscn.c
  (scenes), `ngc_tex` / `ngc_mtl` (textures, materials), `ngc_geom` (GEOMCALL / MTXLOAD), `nudlist`
  (nu3d/nudlist.c: the display-list manager), `ngc_light` (render state, LIGHTS, GX lights; TEV tables in
  `ngc_tev_init.inc`, generated by `tools/gen_tev_init.py`).
- `src/platform/scene_view.cpp`: the scene viewer (one game frame through nudlist; stand-in camera), `png.cpp` captures.
- `tools/dol_tables.py`: data tables copied from main.dol into `src/**/*.inc`.
- `src/game`: the game (`lego`). `main.cpp` = main.c main 800A0844 (level, mode and frame loops); `level.cpp` = the
  level table (`level_table.inc`, generated by `tools/gen_level_table.py` from main.dol) and the level worlds;
  `camera.cpp` = the game
  camera (800AD4C4 mode 3, 8001C20C); `titles.cpp` = the titles level's callbacks; `boot_checks.cpp`.
  `character.cpp` = character models / info / .txt layer masks (`char_tables.inc`, from `tools/gen_char_tables.py`);
  `creature.cpp` = creatures (spawn at the start spline, pad stick, on-foot movement, anim choice / update,
  matrices, draw, terrain move / gravity); `terrain.cpp` + `terrain_dec.inc` = gamelib/terrain.c (the decompile
  compiled over `gcmem`, the console's memory: hand-edited, do not regenerate). `socksys.cpp` + `socksys_dec.inc` = camera/socksys
  (the camera socks, same scheme: hand-edited, do not regenerate); the camera record 803E0118 lives in `gcmem`. `src/nu2/nuhgobj` = .chg
  characters; `src/nu2/nuanim` = .ca3 (ANI4) animations (decode, pose) and the format-2 node animations of
  scenes (80016944 / 80016C84 / 80018558); `src/nu2/nugscn` also keeps the scene's instance animations
  (LBAI / BILA) and their per-frame update (80029050).
- `gen/original_names.inc`: generated by `tools/gen_port.py` from `decomp/analysis` (every original function's name).

## Conventions
- Ported functions name their original (address in main.dol). Unported calls are `LSW_STUB(addr)`: logged once as
  `[stub #n] ADDR name`, in the order the original calls them.
- Data from the disc stays big-endian in memory; readers decode with `be32` / `be16` / `bef32`, and
  `NuFileReadInt` returns the decoded value. Self-relative offsets that the original fixes up into pointers are
  resolved when read (`Rel`, `CmdTarget`), so loaded files keep their disc layout on 64-bit.
- The original's buffer swap (80025A70) is `PcFrameBoundary()`: the aurora frame ends and the next begins there, so
  the game's own loops drive the frames.
