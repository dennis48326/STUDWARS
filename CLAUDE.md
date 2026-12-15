# Project: LEGO Star Wars: The Video Game (GameCube) -> native Windows port

## Goal
Decompile the GameCube version (GL5E4F) and turn it into a native Windows application.

## What's in this folder
- `LEGO Star Wars - The Video Game (USA).iso` (~1.46 GB): the disc image.
- `decomp/`: tools, analysis, docs (and later the Ghidra project and `decomp/port`).
- `LEGO Star Wars II - The Original Trilogy (USA).iso` + `tot/`: the second game (GL7E64), a separate project with its
  own `tot/CLAUDE.md` (stage 1 done 2026-12-15).

## Background
- Gekko PowerPC, big-endian: every function becomes real C before it runs on Windows; every data file needs byte swapping.
- Engine = Traveller's Tales **Nu2** (`nu2api.legogc`, `gameapi.legogc`, game `lego`), written in **C**, compiled with
  **SN ProDG (GCC)** (libgcc / libsn / newlib), Dolphin SDK 0x2301 (2004). About 4,100 functions.
- Sister project for methods and tools: `Q:\Claude\CT` (Splinter Cell CT; same pipeline, Unreal engine). Sims 2 port at
  `Q:\Claude\SIMMY\decomp\port` (aurora pattern, SDK map+ELF for signatures).

## Plan
1. Disc survey + function list + SDK names (done, stage 1).
2. Ghidra project (Gekko language extension from CT: `Q:\Claude\CT\decomp\ghidra\GekkoPPC`), names from the SDK matches and
   assert strings (source file per function), data types for Nu2 structures.
3. Data formats: .fpk packs, RNC compression, .nus/.gsc scenes, textures, .dsp audio, HVQM4 movies.
4. Port scaffold: CMake + aurora (GX/VI/PAD/CARD), SDL3 audio, DVD -> files from the ISO. Boot to main() with stubs.
5. Decompile layer by layer: nucore, numath, nu3d, gameapi, game; keep it non-matching but faithful.
6. Replace platform code (NGCSound, NGCStreaming, card, HVQM4) with Windows equivalents.

## Status
- Stage 1 done (2026-12-03): see `decomp/docs/stage1.md`. Rebuild with `decomp/run_stage1.bat`.
  4,126 functions (`decomp/analysis/functions.tsv`), 702 SDK/runtime names by signature (`analysis/sdk_matches.tsv`),
  100 source paths from assert strings. No symbol files on the disc.
- Stage 2 done (2026-12-03): see `decomp/docs/stage2.md`. Rebuild with `decomp/run_stage2.bat`; decompile with
  `decomp/decompile.bat <out> <addr>...`. Ghidra project `decomp/ghidra/project/LSW.gpr` (4,311 functions, 0 decompile
  failures in the sample). r13 = 8040FA40, r2 = 8041FA40, main = 800A0844. 594 names (553 SDK, 39 from messages,
  hand-kept `analysis/manual_names.tsv`), 610 functions assigned to source files (plate comments, `<stem>_<addr>`).
  NuDebugMsgProlog 80009970 (file, line) -> printf-style function.
- Stage 3 done (2026-12-03): see `decomp/docs/stage3.md`. `run_stage3.bat` -> `analysis/calls.tsv` + `analysis/dec/all.c`
  (all functions decompiled, for grep); `ghidra_run.bat <Script.java> args`. main's level loop (level table 801D68E0 x
  0xA8, areas 801DC074 x 0x68) and mode / frame loop mapped. File API named (NuFileRead/ReadInt/Seek, memory files 0x400+,
  blocks {tag, size incl. header} BE). GameCube data = the `c`-prefixed files (.csc scenes, .ctr terrain, .chg chars,
  .ca3/.can/.cbs anims); .nus / .ter are little-endian PC leftovers never opened. All 171 .csc parse (`tools/nublk.py`).
  Audio .gcm/.dsp = Nintendo DSP ADPCM; movie = HVQM4 1.5. Note: cmd can't find .bat files by bare name here: use full paths.
- Stage 4 done (2026-12-03): port scaffold, see `decomp/docs/stage4.md` and `decomp/port/README.md`. Build:
  `decomp\build_lsw.bat` (or `cmake --build port\build --config RelWithDebInfo --target lsw` from PowerShell; Git Bash
  mangles `/m`). `lsw.exe [--iso] [--headless] [--frames N]`. Disc read directly; nufile.c ported (disc + memory files,
  blocks); 5 boot checks pass; window via aurora; GameMain = main 800A0844 with LSW_STUB(addr) for unported calls;
  the swap 80025A70 = PcFrameBoundary (aurora frame). Open: x64 layout of in-place pointer data (.chg, scene display data).
- Stage 5 part 1, first picture (2026-12-03): see `decomp/docs/stage5.md` (pictures in `decomp/docs/img`).
  `lsw.exe --scene <path.csc>` draws a level scene: NuGScnLoad/Read (8002A4B0 / 80029EC8), textures (0TST, table
  8021FCB0), materials (80032CB4 compile, 800316D4 bind), GEOMCALL 8002EC3C, MTXLOAD 80030A64. Scene data stays
  big-endian with offsets resolved on read (no 64-bit layout needed); the scene's own GX display lists go to aurora
  as they are. All 171 scenes / 80,434 display lists parse (LSW_SCENE_SURVEY=1, tools/gscn.py). STAND-INS: file-order
  command walk + orbit camera (LSW_VIEW), one-stage TEV, no culling. LSW_WINDOW_PNG captures a frame.
- Stage 5 part 2, scene render pass (2026-12-03): stage5.md "Part 2". port nu2/nudlist.cpp = the display-list
  manager: NuDlSceneRender 80011864 (item cull 80011214 + frustum 80023628, matrices 8002C324, instances 800119C8
  with flag 2), flush 80010C30, update 8001280C, runner 8002BFC0, end 800128B0. Instances without flag 2 = specials
  drawn by game code (80013070, unported). All 171 scenes: 0 refused; LSW_DL_CHECK culling cross-check 0 wrong.
  STAND-INS: orbit camera, LBAI matrices, FACEON / LIGHTS / CAMERA, dynamic materials. LSW_FILE_ORDER /
  LSW_DL_ITEMS_ALL / LSW_DL_INSTANCES_ALL debug views.
- Stage 5 part 3, TEV tables and lighting (2026-12-03): stage5.md "Part 3". Tables 80030E3C (80220CB0.., generated
  ngc_tev_init.inc), channel records 8003117C, compile stages / bind / 0xA5 (80032958); render state 803127F0
  (nu2/ngc_light), LIGHTS via 8002D770 per block (instances: global state; items: scene snapshot), 80032768 GX lights.
  aurora reads a missing CLR0 as 0 (console: white): emulated per draw in ngc_geom. STAND-INS: default lights 8013FB08
  every frame (no .rtl ambient), dt 1/60, texgen kinds 2/3/4/6 matrices, indirect stages, video textures.
- Stage 6, level loop (2026-12-03): see `decomp/docs/stage6.md`. The level table 801D68E0 is STATIC DOL data (127 x
  0xA8; game/level_table.inc from tools/gen_level_table.py). game/level.cpp: 800C9E44 first level (none -> 0x7C titles),
  worlds 803DB158 / 803DCF70, 800CAC5C set-up, 800CAEC0 load (config text 8011A96C, 8010CB48 options, scene; rest stubs),
  800CB8F0 start. main.cpp runs NewLevel / NewMode / frame loops. `lsw.exe` alone boots to the title logo; `--level
  <name>` = boot arg "LEVEL". LSW_LEVEL_SURVEY=1 (108/108 scenes). STAND-IN: LSW_LEVEL_CHANGE="<frames>:<name>,..."
  sets the next level (804093B0); no localized titles, language 0, loader thread run inline.
- Stage 6 part 2, title screen (2026-12-03): stage6.md "part 2". Titles callbacks 800BB5A8 / 800BB6D8 / 800BB7CC (game/titles:
  "title" special flown up over 3 s, alpha 8040B0BC x 8040B150 x (1 - cos)); specials nu2/nuspecial (80012D00 / 800133FC /
  80013200 / 800272A0 -> 800119C8); splines 0TSS (80028DAC, record + its points) + 800B4758's 9 names; game/camera = 800AD4C4
  mode 3 ("point_cam": eye pt 0, look pt 1) + 8001C20C (fov 0.75 rad, aspect 0.75). Nu view = GX view with z negated = a
  MIRROR: the orbit stand-in shows other levels flipped. No menu yet (800B0DB8).
- Stage 6 part 3, front-end menu (2026-12-03): stage6.md "part 3". Text table 803DED88 (800E333C / 800E2944: stuff\<lang>.txt),
  QFont lego_font_06 (nu2/nuqfnt: .cqf glyphs + .ctx C4; 8001FBB0 mode 3 = x -1..1, y 1..-1 over 640 x 224), 8007AC80 text
  (game/gametext). Menus (game/gamemenu): tables 801BB52C (1000..) + 801D576C (0..), stack 803D906C, 80075D00 set / 80076034 pop /
  80078E40 reset / 800762B0 update / 800769B4 item / 80076B94 draw / 800B203C input. Menu 1 = game/frontend (800B11B4 / 800B0DB8):
  New Game -> level 0x7B. Pads nu2/nupad (800340E0 / 800395E8), game/gamepad (8009ED84), platform/pad_input (keyboard,
  LSW_PAD_TEST="<read>:<BUTTONS>,..."). STAND-INS: other menus refused, font TEV x2, no screen fade / sounds / attract demo.
- Stage 6 part 4, options menu (2026-12-03): stage6.md "part 4". Menu 4 = game/options (800B2F60 / 800B08D8 / 800B05CC /
  800B2FB8): options 0xC bytes 803E029C (defaults 800B3D88: rumble 1, volumes 10, music on), edited copy 803E04B8, Accept keeps,
  back discards (800A20AC re-applies). Menu BACK = Nu 0x10 = PAD_BUTTON_Y (table 801B1CF8), A selects. No audio / rumble (kept as values).
- Stage 6 part 5, Load Game (2026-12-03): stage6.md "part 5". Card driver nu2/ngc_saveload (80042730 state machine, status 800424F4,
  "FILE_V6" 0x6000 bytes: 3 slots of 0x1C04 at +0x64C, checksum +0x5A58) on aurora CARD (%APPDATA%\LSW\memcard or LSW_MEMCARD_DIR);
  game/apisave (8007A448: progress block 803E0298, 0x210 bytes + word-sum checksum); game/cardmenus (1012 load, 1013 confirm, 1014
  loading, errors 1004/1005/1006/1007/1015/1016/1017/1021/1022/1023), slots 800B2E10 / 800B02F0, MenuPopQuiet 80076194, title 80078EE4,
  multi-line text 8007B298. A good load sets 80408A30 -> level 0x7B. Autosave slot 80408234 is always -1 (menu 1010 unreachable).
  Test hook LSW_CARD_TEST_SAVE="<slot>[:<studs>]". Card menu texts are English literals in the DOL.
- Stage 6 part 6, characters on the map (2026-12-03): stage6.md "part 6". Areas: 800B3D88 sets level +0x44/+0x45 from the area
  table 801DC074 (Map_E = area 0x15; hub lists 800AB9F4: players {3, 4}, models {3, 4, 0x49}). Models 800CA388 -> 80092230 (.chg via
  nu2/nuhgobj, game/character; char table 801D2DD0 + info 800A2100 + .txt layer masks 80114AE8 in char_tables.inc). Creatures
  game/creature: 800C8E38 start spline, AddCreature 800A55D4, players 800A489C (level flag 2; +0x34 list), 800A39A8 angle, matrix
  800A8FF4, draw 800AA92C -> 80024F68 with CPU skinning 8002BB60. LSW_VIEW_AT aims the stand-in camera.
- Stage 6 part 7, character animations (2026-12-03): stage6.md "part 7". 80092230 loads each anim list record (0x40: name, index, u16
  flags, 13 floats) as chars\<dir>\<name>.ca3, else .can (flag 4), .cbs (flag 8) through a path cache (0x380). nu2/nuanim: ANI4 decode
  80020BC8 (code 6 = packed rows of 4 frames, >= 0x10 constants), compose 8001B22C (flag 0x20 bind = the joint record's matrix +0x00,
  NOT the local matrices +0x18; z flip), RotXYZ 8000D010. game/creature: anim state +8 (80095558), update 80093654 / 80093428 (30
  units/s, loop flag 2), draw 800944CC simple path. Idles play on Map_E / Negotiations. Not yet: blends, old .can format (8001678C /
  80016A98: Saucer, PK droids, pods), the AI-driven speed. Next: player input / movement, player camera.
- Stage 6 part 8, player input and movement (2026-12-03): stage6.md "part 8". 800D197C's pass: 800A696C pad stick (dead zone 42.5,
  speed by |stick| < 0.2 / 0.5 / 0.8 = 0 / tiptoe / walk / run from info +0x10..0x18), 800E8B1C on foot (want = stick + camera yaw,
  turn 800CFF84 at 8 x info +0x98, velocity toward the anim's travel speed or sin/cos x speed, ease info +0x4C), 800A76AC order,
  anim callbacks 800FD538 / 800FC98C (800F8414 tiptoe 5 / walk 0 / run 4, 800F8618 run hold). .txt key table 801DEE38 (107 keys,
  first case-insensitive hit outside anim blocks). FIXED: the orbit stand-in was mirrored (right-handed MTXLookAt); now GameCameraLookAt.
  STAND-INS: position += velocity x dt (no terrain), camera yaw from the orbit. LSW_STICK_TEST, LSW_FOLLOW, LSW_TRACE_PLAYER.
  Next: terrain collision (sweep, floor, gravity), player camera.
- Stage 6 part 9, terrain collision (2026-12-03): stage6.md "part 9". gamelib/terrain.c (8004C118..8005A72C) = Ghidra's
  decompile compiled as C++ over emulated console memory (game/gcmem: main.dol at its addresses, heap 8040D000, emulated
  C + scratch stacks; terrain_dec.inc hand-edited, do not regenerate). Load 8004C538 (flag 8), level start, platforms
  from the display scene (emulated GScn / PSID), 800A76AC's sweep 80059300 + floor 8005A470 / 800D2C5C, gravity
  800E6638. Fixes over Ghidra: float bits in word slots (U4), pointers in float registers, 8004F6B8's stack arg,
  8000D364's dropped source (the platform record), NaN-taken branches (bge / cror un) at 80051E28 / 80053110 / 80053134
  / 80053170. STAND-INS: sweep step 0, no ledge doubling; platforms don't move (no scene update); no respawn.
  LSW_TRACE_TERRAIN / _SWEEP / _NAN. Next: the player camera.
- Stage 6 part 10, player camera (2026-12-03): stage6.md "part 10". socksys.c (80095BA0..8009C2A4) compiled over gcmem
  (socksys_dec.inc, hand-edited): socks built at load (world +0x2DC), config sock_start blocks, per-player tracking
  80098190 / 80098858 (AI +0x730), 8009AFE0 places eye / target. 800AD4C4 mode 1 over the record 803E0118 (blends,
  easing, angles, matrix); reset 800AFF58 at NewMode. All 69 levels: story levels mode 1, no crash / NaN. Not ported:
  modes 0 / 10 (orbit kept), shake, frustum planes, hidden-player test. LSW_TRACE_SOCKS / _CAMERA, LSW_DUMP_SPLINE.
- Stage 6 part 11, scene update (2026-12-03): stage6.md "part 11". nugscn 80029050 each frame (dt x 60; 0 at level start)
  between terrain 8004D4D0 / 8004D600: LBAI instance animation records (800286B4, instance +0xC4) and BILA format-2
  animations (80028860) evaluated by nuanim 80016944 / 80016C84 / 80018558 (native, nu2/nugscn + nu2/nuanim). The draw,
  specials and the terrain's platforms use the record's matrix. Not ported: game code starting / stopping animations,
  0SAT / TROP blocks, 800BA1AC's second scene. LSW_TRACE_SCENE_ANIM.
- Stage 6 part 12, platform ride (2026-12-03): stage6.md "part 12". The carry was already in the sweep (800581A8:
  p - old t through inverse(old 3x3) and the new matrix; table terrain +0x198 by result record) but 8000D364 had a
  translation (original: 3x3 inverse, row 3 = 0,0,0,1): fixed, players ride Factory_D's lift. Turning with a platform
  (800A76AC: 8005A7F8, headings 8000ABDC of (0,0,1), change added to +0x27E / +0x1066 / +0x1068) ported (Maul_A 18).
  Not ported: the creature's own platform (+0x1090). LSW_START_POS (test hook), LSW_WATCH_PLATFORM=n[:every],
  LSW_TRACE_PLATFORM_TURNS.
- Stage 6 part 13, pushers (2026-12-03): stage6.md "part 13". 801031E0 (moving specials push creatures: list
  8010438C / 8010439C, 64 x {special, centre, r, platform}; line from the creature box's low to high corner vs the
  special's box grown by r + 0.1 (8000C1B8), deepest wins, push replaces the mover's target velocity) and the
  creature's own platform +0x1090 (out of the collision during its sweep, 8005A65C) ported; box 800D3814 plain path
  (+0x84 = velocity STAND-IN). Producers 8010682C / 8012228C not ported: list empty in play. Platform +0x4A is NOT
  the display instance (match by matrix). LSW_PUSHER=<instance> (test hook), LSW_TRACE_PUSHERS.
- Stage 6 part 14, obstacle list (2026-12-03): stage6.md "part 14". ConfigureLevel 8010CD84's obstacle section
  ported (game/obstacles: world +0x238 / +0x23C from obstacle_start..obstacle_end blocks; parts obj=".." with
  ,no_collision 1 / ,ter_collision 2 / ,stop 4 / ,trigger 8 / ,anim_trigger 0x10 / ,cam_follow 0x20 / ,shove 0x40;
  record flags by substring, sfx / splines / cut_scene (801DF4E0) / trigger_sock / chain keys; box of the
  collidable parts). Sound ids -1 (STAND-IN: 8006B244's table not ported). Every level's count = its config's
  blocks. Unused yet: next 80105884 (level start stops part anims), 80105DEC, 801070BC, 8010682C.
  LSW_TRACE_OBSTACLES.
- Stage 6 part 15, obstacles at level start (2026-12-03): stage6.md "part 15". 801056B0 (lock=interface doors
  mark the obstacle nearest their lock spline's first point, 0.2 box / 1.0 squared: +0x18 |= 0x10000000),
  80105884 (part positions; part animations STOPPED, doors also lose 0x18000000; gadgets' portal room of the
  magnet point) and 8010500C (chains: link 0 shown, later links hidden + 0x20000; world +0x290 lengths) ported.
  Scene TROP portal set (80028B88) + 8001E430 point -> room in nu2/nuportal. Obstacle animations now wait for
  the obstacle update (801070BC, gadget path: not ported). 59/65 lock doors mark (6 splines not in their scene).
- Stage 6 part 16, the door update (2026-12-03): stage6.md "part 16". 801070BC per frame after PushersClear:
  doors open for the nearest door-using creature (+0x105C bit 0; foot point +0x1AC) or the camera in a mode, within
  0.9 / 1.1 x range (hysteresis); filters players_only / 1_and_2 / active, droid / protocol, check_ground platforms,
  ter_type (+0x650 / AI +0x7E7). 80106A30 open (rate0 +0x54, sounds stub_hit), 80106CD8 close (door_close_delay),
  80106EE8 all_players, 80105DEC reset, relock. Not: camera splines 80106128, level-0x14 doors (800BDF60), party +0x105C.
- Stage 6 part 17, door triggers (2026-12-03): stage6.md "part 17". Config pass 80118478 (doortrigger_start: door=,
  trigger= pads, force_name= x2, no_finish, freeplay_count=) -> world +0x248; 80107828 per frame after the doors: all
  pads opening (0x80) -> door unlocked + opened, door and pads kept open (0x20) unless no_finish. 80107740 = debug-menu
  unlock (ported, unused). STAND-IN: force list not ported, so force-named triggers wait. 21 triggers on 11 levels.
- Stage 6 part 18, gadgets and chain steps (2026-12-03): stage6.md "part 18". 80107A6C start (start_wait via +0x8C,
  auto_start skips ,stop parts, cut scene / camera / sounds), 80107DA4 per frame (delay, auto_start, anim_trigger parts
  at their end -> start / back at start -> stop, trigger_sock players; magnet pull stubbed), 80105194 link done + 801052F0
  chain step (hide + reset, next link shown, +0x250). STAND-IN: animless chain parts held (+0x5D4 list, 801177C0 not
  ported). 600 frames, all levels: 35 gadget starts, 9 chain steps. PodRace_C avalanche not skipped (800B4DF0).
- Stage 6 part 19, Force objects and blowups (2026-12-03): stage6.md "part 19". game/force.cpp: .for table (801270F8 ->
  80127770, LITTLE-ENDIAN, v0x12; world +0x57C gate = entry flags 0x5000), records 8011F17C (+0x58C, 0xF4: special,
  pos, portal, box, range^2, _shadow / _decal / type-0xB b parts), lookup 8012724C, reset 8011FCCC from NewMode after a
  world start (+ 80105A04: trigger parts -> records, else no special), blowups 801177C0 (+0x5D4). Stand-ins of parts
  17 / 18 retired: 9 door triggers wait on Force objects; 66 levels, 4495 records, 1211 blowups; chain steps 9 -> 19.
- Stage 6 part 20, Force use (2026-12-03): stage6.md "part 20". force.cpp: record update 8012228C (factor eased 5/s,
  springs back unless held / taken at its end, done, type 9 returns after t68), player use 800F3A84 from the Jedi /
  generic control callbacks (800E6BF8 clears look_on each frame; pick in range + in front, press state 9, hold 0.5 /
  0.2), hold step 80125108 (types 5 / 9 play to the end, type 0 shake), release for reuse 8011FB44 from chain steps.
  Kamino_C vend handles 1-4 open doors, start gadgets, step chain 29. Not ported: type 8 groups, slides, push,
  breakables, line of sight 80059C44, sounds. OPEN: standing grounded flag alternates per frame (odd presses lost).
- Stage 6 part 21, grounded flag (2026-12-03): stage6.md "part 21". Checked in Dolphin (tools/dolwatch.py: MEM1 of a
  running Dolphin, player creature per frame): standing, +0x285 = 3 / 2 alternately (800E6638 clears bit 0), never 0.
  FIXED: bit 1 = 800D51E4 (floor within max(r / 0.225 x 0.025, 0.025) below the centre; NOT water) was missing, and
  the sweep's step (80059300 arg 1, 800A786C: info[0] x +0xB8 x dt when idle) was a stand-in 0. Port = Dolphin pattern;
  Force presses work on every frame. Original dt varies (E98 x (missed retraces + 1)); port fixed 1/60.
- Stage 6 part 22, Force groups (2026-12-03): stage6.md "part 22". force.cpp: type 8 records grouped by entry +8
  (world +0x598, 0xC0 x 0x80; 8011F17C), group update 8012184C once a frame (DAT_8040052C; back when let go, done
  members wait entry +0x20), group hold 80123B34 (all forward, done past the start, 0x100 when +0x20 = 0), centre
  +0x204, and the group branches of 801268CC / 8011FB44 (returns 1) / 800F3A84. Maul_E pot_shot + lights, Temple_B
  9-brick build -> door_2b group released, used, back after 2 s. LSW_WATCH_FORCE=<rec>[:<every>].
- Stage 6 part 23, flagged floor (2026-12-03): stage6.md "part 23". Temple_B's +0x285 1 / 0 spot = a slope whose
  +0x61 byte is set: 80050C5C returns only plain surfaces (flagged ones -> DAT_8040AE64), 800A76AC keeps the return,
  so 800D51E4 sees the level below. Original behaviour, no change. 8005A470's first argument is unused (checked in
  the machine code). Traces: sweep contact record, player floor + flagged floor (TerrainFlaggedFloor).
- Stage 6 part 24, Force push + break (2026-12-03): stage6.md "part 24". force.cpp force_push = 801220A8 (type 0x1A,
  proximity-set +0x20 & 2: animation to its end at factor -> 1, else entry +0x20 wait, then break + rumble), force_break
  = 80120EF8 (hidden, 0x101, decal shown, blowup 801276E4 + minikit ordinal, ,on / ,off parts, debris random draws kept,
  saved bits +0x110 / +0x70, DAT_803ED4B0 cleared at 800CB8F0), also from 80125108's breakable hit. Vader_A's
  chain-released explosions and Jedi_B's mines break; effects are stubs. Reset's +0xE0 restore not kept.
- Stage 6 part 25, Force slide areas (2026-12-03): stage6.md "part 25". force.cpp: areas (world +0x594, 8 x 0x14: state,
  count, members, full, length, top, user) as stacks (80126A84 push / 80126B44 pop; their state byte goes to area 0:
  quirk kept), holds 80123E98 (forward, onto the stack) / 80124438 (from the end, off it), 8012228C's slide parts
  (80122F10 is a label in it), 800F3A84's busy skip + top redirect + 80126BF0. Only type 10 on the disc (72 records).
  Negotiations_A stack_box_01..04 pile up at 0 / 0.245 / 0.489 / 0.734 and come back down.
- Stage 6 part 26, Force line of sight (2026-12-03): stage6.md "part 26". Record +0x22 = the platform built on its
  instance (reset: 8005A5F8 of 800135B0's id; platform +0x4A = instance +0xC0). 800F3A84 checks the oldest candidate:
  80059C44 from +0x90 to the record, blocked when 8005A82C's platform != +0x22 (type 8: no group member on it).
  terrain.cpp TerrainLineCheck / TerrainPlatformOfId. Also: pick skips the creature's own platform, 8012228C adds
  animating platform records to the pushers (8010439C). Blocks on Bonus_B, Map_E, Negotiations_A.
- Stage 6 part 27, obstacle pushers (2026-12-03): stage6.md "part 27". obstacles.cpp ObstaclesPushers = 8010682C
  (after the door triggers): ,shove parts (0x40) with a platform (+0x32) go on the pusher list while they animate;
  +0x1F / +0x20 part count (state 1 only from 8010624C, not ported; see part 30); animating sound +0x2C once.
  +0x32 is set only by the reset 80105DEC, so shove parts push only after one. LSW_OBSTACLE_RESET=<name> (test).
- Stage 6 part 28, tubes and zip-ups (2026-12-03): stage6.md "part 28". obstacles.cpp: config 8011A0EC (tubes: 3-point
  spline = centre / radius / bottom / top, speed=, trigger_force, trigger_chain) / 80118A44 (zip-ups), enables 80109314 /
  8010443C (Force record done + chain at link). creature.cpp: 800EC0A0 tube check (state 0x15, +0x7CF), 800E8B1C rise
  at the tube speed (+0xF40). Kamino_D tube1 lifts the player. Not ported: zip-up use 800EB958, markers 800EBF2C.
- Stage 6 part 29, using zip-ups (2026-12-03): stage6.md "part 29". creature.cpp zipup_use = 800EB958 (generic callback,
  char flag 0x1000000, X): nearest enabled zip-up within radius + 0.25 -> state 0x14, climb to point 1 at 2 (pitch +0x794),
  then jump off (state 0 kind 6) toward point 2; jump_states = 800ED648's landing (state 1, anim 8) and +0x7A2 reset;
  jump_anim 800FB024. Rescue_A: Leia climbs zipup_1 and lands on the ledge. The jump itself still not ported.
- Stage 6 part 30, the jump (2026-12-03): stage6.md "part 30". creature.cpp jump_states / jump_start = 800ED648 as the
  generic callback calls it (mode 0: no flips / double jumps): A on the ground or within +0x6E8 (0.2 s) -> state 0, up
  at info +0x34, anim 7; landing after 0.1 s -> state 1 (anim 8) or -1; A held again jumps again (80108DB4 obstacles).
  +0x6E8 / +0x760 (800D51E4) kept. CORRECTION: the obstacle start is 8010624C (part 27 said 80106250, uncalled).
- Stage 6 part 31, the Jedi's jump (2026-12-03): stage6.md "part 31". 800FCD28 calls 800ED648 with mode 0xB (type 0x71:
  0): 1 = a jump within +0x6EC of a landing is a second one (info +0x40, anim 0xB), 2 = flip on a skid / turned landing
  (kind 1, anim 0xE; Grievous: spin state 0x25 = 800ED4A0), 8 = the air jump to info +0x48. Landings: kind 2 state 4,
  kind 1 state 3, second jump state 2; anims 800FB024 / 800FB26C / 800FD538's first part; mover aims for them. Not
  ported: air lunge / slam (kinds 3 / 4, states 0xE / 0xF), the back flip's start (800F08B0 / 800F22E4).
- Stage 6 part 32, air lunge / slam (2026-12-03): stage6.md "part 32". B in the air with the weapon out: after a first
  jump the lunge (kind 3, info +0x58, target = nearest other-team creature or (player) Force object in front within 2;
  mover turns to it, backs off within 3 radii), else the slam (kind 4, info +0x5C). Landings: states 0xE (hit at anim
  0x24's event: +0x7D0 |= 5) / 0xF (+0x7E1 from param_7); B held after -> attack state 0x1C (+0x796, 0.3 s). Damage,
  weapon drawing, debris not ported. Test hook LSW_WEAPON_OUT=1.
- Stage 6 part 33, weapon and ground attacks (2026-12-03): stage6.md "part 33". Jedi callback 800FCD28's rest: draw
  (B: state 8, anim 0x13) / put away (X or pad 0x2000: state 7, anim 0x12; X near a Force object = Force use first) /
  fade 800ED214, combo state 5 (800F22E4: sets 0x3A / 0x32, three swings, 0.2 s window, back flip, type 8 spin 0xA),
  attack behind 0x13 (800F3608), block 0xD / 0x1C (800F08B0 / 800F06D8; unreached), fall landing 800FC5C0, targets
  800ECE68. The .txt anim blocks (80114AE8) now set anim records (cycle, events, blends, ...): combos no longer loop.
  Damage (800F13BC / 800F1ECC) next. LSW_TRACE_ATTACKS, LSW_TRACE_ANIM_BLOCKS.
- Stage 6 part 34, the weapon's hits and damage (2026-12-03): stage6.md "part 34". Locators (8002B518 / 8002B49C) ->
  AI +0x194 each pose (also headless: CreatureDraw(false)); blade ends = .txt streak_%i_locators (info +0xD2..).
  800F13BC per blade (by type after 800FC5C0): creature tests (800CFEE8), knockback, 800F0E34 -> 800D407C (hp,
  800D3704 hit anim, 800D3054 death) / 800D4810 deka; dead removed by 800D0964 -> 800D05E0. Force objects: 80125EA8 ->
  801259FC. Checked: Obi-Wan kills player 2 in 4 hits. Not: trails, effects, studs, debris, player respawn.
- Stage 6 part 35, the AI spawn records (2026-12-03): stage6.md "part 35". game/aisys: the .ai2 (80086A04 /
  80085A50, little-endian, v14; paths, areas, locators, 0xA8 spawn records, 8012A138 tail) at level load;
  mode start 8012C884 -> 800A4C78 (inactive creatures, groups 8008F180 / 800868B4) + 800A53DC; 800D0964's waits
  and deaths (placed again / done by +0x89..+0x8A); 800A4E68 placing; 80129F6C areas. Difficulty = 800B43F0's 5.
  Checked: Negotiations_A 12 placed, area triggers, kills. Not: scripts (.scp; InActive = STAND-IN), paths, AI.
- Stage 6 part 36, the AI scripts (2026-12-03): stage6.md "part 36". game/aiscript: .scp parser (8007E3CC /
  8007D248, nested STATEs, word lists 801E0D08 / 801BC090 / 801E1158 / 801BC288), link 8007E97C, contexts
  (creature +0x2A0, level world +0x2F0), set 8007ECB8, tick 8007F354, messages DAT_80408F58. Ported words: timers,
  random, trigger areas, messages, ObstacleChainPhase, Idle, SetState, ResetTimer, SetMessage, Activate.
  STAND-IN: other conditions 0, other actions done at once. InActive now by script. Not: the AI's behaviour words.
- Stage 6 part 37, the scripts' setter words (2026-12-03): stage6.md "part 37". aiscript.cpp: flags (DontPush,
  CanSeeBehind, FlatTerrain, IgnoreWallSplines, RequiresLOS, CannotBeSeen, CanOpenDoors ...), senses (SetView/Hear
  Distance, Min/MaxViewHeight: path creatures only), SetSide, SetInvulnerable, SetHitPoints, Keep/SnapWeaponOut,
  BreakFormation, SetVisibility, SetLocator / SnapToLocator, FacePlayer; character= = 8012D23C. The game word list
  shadows the system one (DontPush 80130820, SetLocator 8012E2F4). Creature path +0x3AC / link +0x3B0 kept.
  Not: movement words, hints, CreateCreatures, CnxController.
- Stage 6 part 38, AI movement (2026-12-03): stage6.md "part 38". aimove.cpp: destination 8008F45C, link tracking
  8008A04C / 80089440 / 8008B204 (corridor 8008ACD8), route 8008EAC4 -> 8008CF0C (node distances 8008A370), the
  point walked to (8008794C's end), the AI stick (800A696C) into the players' mover chain; every creature has a pad
  record (STAND-IN: by index). Words GoToLocator 800820DC, GoToOrigin 80081B7C (+ RUN / WALK / TIPTOE 8012D0A4).
  +0x44C from 800A3650. Not: path sets, node specials, formation moves, modes 2 / 4, special links, corner cut.
- Stage 6 part 39, following (2026-12-03): stage6.md "part 39". FollowPlayer (game 8013C4F4 / system 8007FF9C:
  the lead player's +0x124 point and path ref, mode 1; swap timer DAT_804099B0 not ported = 0), FollowPath 80085628
  -> anchor mode 4 = 8008E650 (random link at each node, turn back at dead ends). Open: Map_E's party creature
  stops short of its exit locator walking straight off its link. Not: 8008BCC0 corners, mode 2.
- Stage 6 part 40, corners (2026-12-03): stage6.md "part 40". 8008BCC0 / 8008BA28: the two corner points (+0x14C /
  +0x158, +0x1A0 bits 0x4000000 / 0x2000000, cached per link pair +0x144 / +0x148) where the tangent lines of two
  links meet near their shared node (8000CED8 closest points; 8000EE1C = d1 x d2). Used by the route and the wander
  when the aim is outside the current link's corridor. Not: anchor mode 2 (8008E494).
- Stage 6 part 41, awareness (2026-12-03): stage6.md "part 41". aiaware.cpp: 80128D58's sides (+0x208 bit 0
  baddie, bit 2 neutral), near table 8008FCD0 (world +0x2E0 header: masks +0x08, view distance / heights +0x234..
  +0x240, LOS 8008FB18 unless DontRaycastLOS), awareness / targets / opponent 80127FF8 (record +0x78 aware, +0x5C
  nearest, +0x6C target, +0x64 opponent after a stable round), 8012CD28, GotOpponent 8008454C, anchor mode 2
  8008E494. Next: EngageOpponent 8012FD28.
- Stage 6 part 42, EngageOpponent (2026-12-03): stage6.md "part 42". 8012FD28: goal / fire ranges, modes 2 back
  off / 1 close in / 3 circle round the opponent's path point, +0xF24 0x8000000, the attack button on a timer when
  sensed, drawn (+0x28C) or offscreen and in range (fires on 7 levels, reaching the shooting stub 800F99D4).
  OpponentIsAThreat 80084578. 80128D58's per-creature buttons (aiaware.cpp AIPrepare / AIButtons: melee when close,
  SetDefensive +0xF08, weapon drawn while engaged). Next: the shooting 800F99D4.
- Stage 6 part 43, shooting (2026-12-03): stage6.md "part 43". 800F99D4 (creature.cpp generic_attacks: kind by
  type, draw / put away, anim 0x19 / 0x42, state 0xB second shot, +0x7BC), 800F9374 / 800F87C4 (blasts.cpp: muzzles,
  aim, auto target 800D4A50, lead, miss spread), bolts 800B6D94 / 800B7870 / 800BA444 (32 x 0x110 at 803E8690, terrain
  tests every 0.2 s). LSW_TRACE_BLASTS. Next: bolt hits 800B6078 / 800B6BBC / 800B5DB8 / 800B5F34, draw 800B7F70.
- Stage 6 part 44, bolt hits + draw (2026-12-04): stage6.md "part 44". 800B6078 (blasts.cpp hit_creatures: deflect by
  state (80103DC0), sent back (led at a live owner, random turn unless a player blocks), deka ricochet, damage 800D407C,
  push), 800B5F34 (platform -> Force record 8012647C), 800B5DB8 effect ids (effects stubbed), draw 800B7F70 (bolt + glow
  specials, off-view drop via 80013070's result). Specials table 800BA628 / 800BA6AC (world +0x76C, 801D5AA0 from the
  DOL), stuff\things.gsc loaded at boot. LSW_TRACE_SPECIALS. Stubs: 8040AEFC records, world +0x578 / +0x1980, 800D4FDC.
- Stage 6 part 45, particle effects (loading half) (2026-12-04): stage6.md "part 45". debris.cpp: .ptl reader
  (8006F0BC.., LITTLE-endian), records 80069C40 (0x418, version-dependent, ids 1..0xFF) + 80069ACC, placed emitters
  (803AC5B8, 0x54), slots 0 general / 1 char / 2..7 level (8006A6C8, freed 8006AE9C + 8006B03C), lookup 800633A4,
  tables 800911D0 (0x42 names at 801DE70C + every record), boot 800CA018 (global DAT_80408F74), level 8010BC60 (world
  +0x5E0 / +0x1B8). Spawn calls 800958F8 / 80095A44 / 800959D4 wired (bolts, jumps, deaths, blades, Blowups); all 96
  disc .ptl parse to the byte. LSW_TRACE_DEBRIS. Next: particles 8005F114 / 8005F254 / 8005FF74, update, draw.
- Stage 6 part 46, particles (spawning half) (2026-12-04): stage6.md "part 46". debris.cpp: pools 8005CDF4 /
  8005CB34 (record 0 = 801BAFC0 "null"; 0x100 + 0x20 blocks, 0x200 instances, timers, draw nodes), instances
  8005D9C0 / 80060120 / 8005EF6C, spawn 8005F254 (camera distance gate, steps, 8 instance slots +0x3C8, blocks,
  draw nodes, type-1 timers, trail history), bursts 8005F114, 8005FF74, all 13 generators 801BB3D8 + motion
  functions, clocks 80062FF8 / 80062DA0, wheel 80062B38, 800621C8, stops 8005EB80 / 8005E80C / 8005ECC8. Ghidra
  drops the generators' position / velocity adds (in the disassembly). Next: 80061454 (timers), 8005DA6C /
  800622F0 (bursts), placed emitters 80064E6C, then the draw.
- Stage 6 part 47, particles (per-frame half) (2026-12-04): stage6.md "part 47". debris.cpp: timers 80061454
  (32-frame laps; type 1 block life -> 2 -> 3 back to the pool, 0 / 7 detached blocks, 5 ground / 6 plane bounces),
  block-count sync 8005DA6C (+0x10C wanted; fewer = blocks detached with their own draw nodes), wheel instances
  800622F0 (camera range on / off, +0x14 steps, on / off phases, bursts end at 8005E2EC). Particles expire and
  pools empty; bursts work (Kashyyyk_A). Sounds 8006DA58 / 8006B328 stubbed; DAT_8040840C (8006497C) stays 0.
  Next: placed emitters 80064E6C, then the draw.
- Stage 6 part 48, placed emitters (2026-12-04): stage6.md "part 48". 8006AD0C(slot) from 800CB8F0 and 8010B5F0
  (each new mode; also DAT_8040840C = 1): waiting emitters (99999) get instances (name -> 800631DC, 80060120) and
  their settings (800644E4 / 80064730 matrices, 8005EF6C times, 800648B4 command, 80064860 hits, 800648D8 area,
  800648F4 portal room over the slot's scene DAT_803B6DB8). 59 levels, 1848 emitters; near ones emit. CORRECTION:
  80064E6C / 80066524 are the .anm scene-object effects (80065C14, world +0x5E8), not placed emitters.
  Next: the .anm effects (80065C14, 80066524, 80064E6C), then the draw.
- Stage 6 part 49, the level .anm (2026-12-04): stage6.md "part 49". Table DAT_8038E840 (64 x 0x2D4; 80066328 at
  boot); 80065C14 loads <base>.anm at world start (800A1E64, world +0x5E8): entries on scene specials (name 0x13
  chars), up to 8 effects (rate, always / while animating, offset, z / y turns) and sounds, platform drift (8005A72C).
  8006638C turns it on each new mode; 80064E6C after the scene update drives the specials' animations by mode
  (command DAT_8038E7A0; distance 8006EB90 is always 0) and spawns effects in the animated frame. Sounds dead
  (8006648C -1). 33 files, 252 entries on specials; 12 levels spawn. 80066524 = the .obj objects (80068F14): stub.
  Next: the draw (or the .obj objects 80068F14 / 80066524).
- Stage 6 part 50, the particle draw (2026-12-04): stage6.md "part 50". 800A0474 after the blasts: 80060F58 list 1,
  flush, rate 8005D8BC + one sort step 8005D6E4, list 0, flush, list 2 when class-7 blocks exist (80064984). Block
  headers are DMA tags the draw walks (8003A0E0 chains them; not cache flushes). Shape tables 8006E3E0 (64 frames:
  corners from the width / height / rotation / wobble curves, colour, UVs), bounds 80060BF8 + box test, wrap box
  80019F58 / 800265C4, quads 80026F0C / 80026710 (billboard, depth >= +0x44, f32 / RGBA8 / s16 frac 14) into 9
  materials on stuff\particle.ctx registered as dynamic materials (nudlist: fake scene range 0x100, NuDlRunAll).
  Stubs: class 7 heat haze (0x97 + screen texture 80063BCC), pass 4 (800D8038); STAND-IN portal test 8001FAEC.
  Next: the heat haze (80063BCC + the 0x97 branch) or the .obj objects (80068F14 / 80066524).
- Stage 6 part 51, the heat haze (2026-12-04): stage6.md "part 51". Class 7 = mode 4 with material [7] (0x97): 80026710
  makes 4 triangles round M = (A + B) / 2 (normals = billboard rows x +0x140 / +0x144 x 0.05, corners alpha 0),
  GX_TRIANGLES + f32 normals. Screen materials 0x82 / 0x84 / 0x97 (flag 0x100): half-size RGB565 EFB copy
  DAT_8040A3D4 once a frame (800370E8; 0x2000 = every bind), texgen 3 = TEXMTX0 screen projection (DAT_801B1C74 x
  model-view) + TEXMTX1 normal -> indirect texture DAT_802211BC (A = 4x, B = 4y ramp) warping the last TEV stage by
  +0xDC. 80063BCC only sets DAT_80408428 (its texture / material are dead). LSW_NO_HAZE (A/B). Stub: texgen 4 (0x84).
  Next: the .obj objects (80068F14 / 80066524), or texgen kind 4.
- Stage 6 part 52, the .obj objects (2026-12-04): stage6.md "part 52". DEAD in the shipped data: "<base>.obj" loads
  (800A1DF4 -> 80068F14) only with level flag 0x8000 = config keyword ".obj" (8011AFA4), in no level .txt, and the
  disc has no .obj file. Ported what runs: reset 800698B8, scene 800698B0 / 80066474, 80066524 = take the terrain
  contact record (8005A7A4, its only reader: TerrainTakeContact) + clock DAT_804085D0; format / update mapped
  (keyframed platforms with effects and sounds). game/obj_effects.cpp.
  Next: texgen kind 4 (0x84, Kamino / Kashyyyk_B), pass 4 (800D8038), or the portal test 8001FAEC.
- Stage 6 part 53, texgen kind 4 (2026-12-04): stage6.md "part 53". Screen material 0x84 = the haze's EFB copy warped
  by DAT_802251E0 (64x64 RGBA8 repeat, A = (sin(x/64 turn) + 1) x 127, built in 8003117C, tiled 80030B7C) through
  indirect matrix DAT_801B1CE0 (0.01); TEXMTX1 = DAT_801B1CA4 {{1,0,0,F28},{0,0,1,F2C},{0,-5e-5,0,-0.5}} on the model
  position; F28 / F2C += retrace step x 0.1 x 3.5 (80033A88, frame end) while DAT_80407EF4 (80030A0C: 0.1 x dt x 60, 0
  in a paused menu; 80030A20 sums it) != 0. Kamino A/C/E/F and Kashyyyk_B seas refract. LSW_NO_RIPPLE (A/B).
  Next: texgen kind 6 (8002E53C, reached on the same five levels), pass 4 (800D8038), or the portal test 8001FAEC.
- Stage 6 part 54, texgen kind 6 (2026-12-04): stage6.md "part 54". Special 0x86 = the Kamino / Kashyyyk_B sea's wave
  texture: TEXMTX0 = kind 5's UV scroll (+0x94 / +0x98) added twice with flag 4 (always: 0x86 forces scroll mode 2),
  TEXMTX1 = kind 4's ripple DAT_801B1CA4. The bind sets the indirect stage but NO warp / matrix / texture: an earlier
  kind 3 / 4 warp left on the TEV stage applies (port already did this). Was drawn with a stale matrix before.
  Next: texgen kind 2 (light record environment matrix, 22 levels), pass 4 (800D8038), or the portal test 8001FAEC.
- Stage 6 part 55, texgen kind 2 (2026-12-04): stage6.md "part 55". Special 0x81 = chrome env map on the normal:
  800256E4 (light dir DAT_801B18B8 half way to the view axis in camera space -> frame {vz,0,vx}/len.., translation
  0.5, columns pulled to L by d^32 when facing the light) -> 8002DD60 state +0x88 / +0xC8; callers 8001C20C (0, 0) and
  800AFDC0 (dir (0.75, 0.9, 0.25), -0.7071 x3 for level 0x7E / flag 0x4000, world +0x768 = .rtl entry: STAND-IN,
  8013F9E0 unported). TEXMTX0 = (nrm x inv(view, z negated), no translation) x record +0x38; rows x f / -f (+0xDC),
  row 2 (0,0,0,1). Vader's helmet in Bonus_A shines. LSW_NO_ENVMAP, LSW_TRACE_ENVMAP. 8002E53C has no stubs left.
  Next: pass 4 (800D8038), the portal test 8001FAEC, or the .rtl lights (8013F9E0).
- Stage 6 part 56, .rtl lights (2026-12-04): stage6.md "part 56". game/rtl.cpp: loader 800701F8 (+ swap 8006FA14, v3
  widened; uids, intensity >= 1), id-1 lookup 80071668 / 80071CC8 -> world +0x768 (now 800AFDC0's env direction; 11
  levels), update 80071848 / 800712E4 (flicker, fade, oscillate), sample 80071720 (8007042C, 80070C0C, 8007057C,
  80070690, 80071128) and apply 800716D4; 8013FA74 lights the level scene. STAND-IN: characters keep the default
  lights (per-creature 8013FB54 / 800D149C / 8013F548 unported); dynamic list empty. LSW_NO_RTL. 63 / 66 levels.
  Next: per-creature .rtl lighting (8013FB54), pass 4 (800D8038), or the portal test 8001FAEC.
- Stage 6 part 57, characters lit by the .rtl set (2026-12-04): stage6.md "part 57". 8013FB54 at placement (AddCreature,
  800A39A8), 800D149C per update when drawn (sample at +0x90 -> +0x468; surface fades AI +0x70C / +0x710 from 801DCA34
  flags 8 / 0x10; eased +0x5AC / +0x5B8 / +0x5DC at 5/s), 8013F548 = the character system's light callback (+0x34)
  before each creature's layers (hit red, highlight, respawn blink, surface tint; type 0x24 one light). Part 56's
  creature stand-in retired. 801D59A6 never written (8013FBB4 dead).
  Next: pass 4 (800D8038), the portal test 8001FAEC, or the dynamic lights (8006F8B0).
- Stage 6 part 58, the 2D pass + particle list 4 (2026-12-04): stage6.md "part 58". main.cpp pass_2d = 800D8038's
  decisions (menu, loading line, controller-removed lines 750 / 818 via 800A1B50 (not ported: present), level 0x7E /
  0x4000 branch, HUD, +0x2C callback); phase 0 in level_draw (display lists), phase 1 after them (QFont text).
  80060F58 pass 4: matrix x frame camera (80023D8C), always clock. Only GENERAL.PTL PANEL_TEST is list 4, never
  placed (LSW_LIST4_TEST). Stubs: HUD 800D756C, 800D6028, 800D5EC8, 800D8B70, 800D6F58, 80023D5C.
  Next: the in-game HUD (800D756C: icons, hearts, studs), the portal test 8001FAEC, or the dynamic lights (8006F8B0).
- Stage 6 part 59, the players' HUD (2026-12-04): stage6.md "part 59". game/hud.cpp: 800D756C (icon ring 0xC9 /
  0xC8 + char table +0x3E icon, 800D6968; hearts 0xE9 800D7B64; studs AI +0x140 with commas 800E33CC + coin
  AI +0x148 -> pan coin; "Press START" 735), specials at (x 640/1222, y 224/572.5, depth) x frame camera; slide-in
  fade DAT_8040A6BC (800D64B0 / reset 800D97BC), clocks 8040AFA0 / 803E8394, mode-start coin pick (800B44EC).
  Level load now loads stuff\vehicle_things.gsc for area flag 1 (areas 3 / 10 / 13; gunship icons). Area records
  801DC074 (+0x18 / +0x1C true-jedi targets, +0x33 minikits) are static DOL data. Not yet: pick-ups 8013E34C,
  800D7274 / 801417E0 (area HUD), 800A1B50.
  Next: the area HUD (true-jedi bar 800D7274, minikits 801417E0), the stud pick-ups (8013E34C), the portal test
  8001FAEC, or the dynamic lights (8006F8B0).
- Stage 6 part 60, true-jedi bar + minikit count (2026-12-04): stage6.md "part 60". hud.cpp: area record 801DC074
  (+0x18 / +0x1C targets, +0x33 minikits; +0x40 -> progress +0x110 + area x 8: +2 award, +4 kits). 800D7274 (10
  coin_side 0xF4..0xFD), 801417E0 (mini_kit_pickup 0xEA turning + "%i/%i" pink), fades A6C0 / B1BC / B1DC on timers
  B1E0 / B1C4 set by pick-ups (not ported: hidden in play), B1A8 / B1AC studs vs target, 800C9238 area start.
  LSW_HUD_AREA_TEST=<studs>. FIX: CreatureDraw tests the view (80023628) BEFORE the light callback, as 800944CC.
  Next: the pick-ups (8013E34C: studs, hearts, minikits), the portal test 8001FAEC, or the dynamic lights (8006F8B0).
- Stage 6 part 61, pick-ups (2026-12-04): stage6.md "part 61". game/pickups.cpp: <base>.cns v9 (8013EF38 / 8013D550,
  LE, sorted by type; links per type list), types 801E15E8 (silver / gold / blue 10 / 100 / 1000, heart, minikit),
  mode start 8013DB18 (taken mask from the level state record 803EB190 + entry +0x45 x 0x1D8), store 8013DE58, update
  8013E4DC, draw 8013EA90, collect 8013E34C -> 8013DF98 / 8013E8F8 / 8014165C. hud.cpp fly-to items 803FD4E0 (800D5680 /
  59F0 / 5EC8 / 6028). nudlist.cpp face-on instances (8002C178 view x identity, 8002B54C camera-facing quads, flags
  0x10E80): the studs were invisible before. Mode clocks 803E04B0 / 803E04B4. STAND-IN: every portal room seen.
  LSW_TRACE_PICKUPS. Next: the portal test 8001FAEC, the shadows 80027C58, the spawned studs 8013CBAC, or the
  dynamic lights (8006F8B0).
- Stage 6 part 62, portal walk (2026-12-04): stage6.md "part 62". nu2/nuportal.cpp: 8001F804 (eye's room 8001E430,
  whole view 8001EB60, rooms walked 8001F548 through portals: 8001EE20 test, 8001F254 edge frustum, 8001EFA4 box
  clip; frusta 8001DCEC on scene +0xB8 / +0xF8, eye room +0xFC, rooms +0x10 bit 0x20000000), item bits DAT_80340588
  (80037C20 / 80037D3C; PSID +0x88 always-seen) gate items with flags & 0xC == 4 in 80011214 (8000F488 runs the
  walk: PSID +0x78 = the scene record, set by NuGScnRead). 8001FAEC sphere test (debris). game/level.cpp LevelPortals
  = 8009EB80's walk + PTR_DAT_80408F94 (802D9F19; [-1] = 1): pick-ups. Negotiations_A start: 3 / 12 rooms, items
  159 -> 50, same picture. LSW_TRACE_PORTALS, LSW_NO_PORTALS. Next: the shadows 80027C58, the spawned studs
  8013CBAC, the dynamic lights (8006F8B0), or 8000F488's other visibility inputs (+0x1B4..+0x1C4).
- Stage 6 part 63, blob shadows (2026-12-04): stage6.md "part 63". nu2/ngc_shadow.cpp: queue 80027C58 (0x80 x
  0x18 at 8033EAD8, in view by 800239E4, caller's point +0.01; r5..r8 unread), draw 800253A0 (flat XZ quads,
  colour (0,0,0,alpha byte), UV 0 / 0x3FFF, flags 0xE80 via the dynamic list = NuDlDrawDynamic) from 800A0474 after
  the pick-ups; material DAT_8040AF7C (800CA018: stuff\gradient, blend, z no write, sort 0xFF). Pick-ups 8013EA90:
  floor + 0.005, r 0.045 (minikit: type +0x14), alpha entry +0x42 x (1 - d2/25). LSW_TRACE_SHADOWS, LSW_NO_SHADOWS.
  Mapped, not ported: creature shadows 800A8DAC (+0x108 from 800A8FF4, fade +0x1050 800D3ACC, +0xF4C), locator
  shadows 800A2498 / 800A2A9C (record +0xBA), 8011C4B8. Next: the creature shadows, the spawned studs 8013CBAC,
  or the dynamic lights (8006F8B0).
- Stage 6 part 64, creature shadows (2026-12-04): stage6.md "part 64". Distance 800D5264 (+0x1048 from 803E01F4),
  fade 800D3ACC (+0x1050 by entry +0x80 / +0x84; 0 while DAT_8040AFC4 = 0; its layer LOD not ported), flagged
  floor +0x224 / +0x287 (800D2C5C), floor angles 800CFD80 turned by 800CFF84 (800D2E44 mode 2; body tilt not
  ported), shadow matrix +0x108 in 800A8FF4 (RotZ / RotX now NuMtxRotateZ / X), main shadow 800A8DAC, locator
  shadows 800A2498 / 800A2A9C (info +0xBA mask, AI +0x00 records, one probe a frame by AI +0x7C0). Feet shadows
  (mask 0x30) on Negotiations_B / Kamino_A / Bonus_A. LSW_NO_CREATURE_SHADOWS. Not ported: reflection +0x148,
  8011C4B8. Next: the spawned studs 8013CBAC, the dynamic lights (8006F8B0), or the layer LOD / reflections.
- Stage 6 part 65, spawned studs (2026-12-04): stage6.md "part 65". game/parts.cpp = lego part.c's pool (80071E9C, 32
  x 500 bytes): add 80072410, update 8007373C (bounce, look-ahead 80072028 over TerrainLineCheckR, radius phases),
  draw 80074374, remove 80074880 (emitters / lights / spins not ported). pickups.cpp 8013CBAC (studs split + hearts
  as parts; scatter 800B8BD4), collide 800B9164, rest -> dynamic pick-up 8013CA3C, 8013C8E8 / 8013F4CC / 8013F1B0 /
  8013F1DC / 8013F304, hearts for a kill 8013EDCC. Wired: deaths 800D407C, Force records (7 sites). LSW_TRACE_PARTS.
  Next: the dynamic lights (8006F8B0), the layer LOD / reflections, or the part emitters 80072D10.
- Stage 6 part 66, dynamic lights (2026-12-04): stage6.md "part 66". rtl.cpp: the dynamic list DAT_804087D8 = pool
  (80040B4C..80040E14, allocation order) of 16 RtlLights (80071E0C from main): add 8006F8B0, setters 800718FC / 80071A70 /
  80071AEC / 80071B78 / 80071C04 / 80071D08, switch 80071D90, clear 80071DA0 (WorldStart); gathered before the set in
  80071720, animated in 80071848. creature.cpp: players' lights 800A474C (AI +0x820), off in 800E6BF8, saber light 800F1ECC
  (blade middles, info +0xC5 colour). LSW_TRACE_DYNLIGHTS, LSW_NO_DYNLIGHTS.
  Next: the layer LOD / reflections, the part emitters 80072D10, or the other control callback 800FDA20.
- Stage 6 part 67, layer LOD and reflections (2026-12-04): stage6.md "part 67". 800D3ACC's layer part (+0x1060: dead
  info +0xAC, else +0xA0 / +0xA4 / +0xA8 by camera distance at +0xB0 / +0xB4; type 0x43 / 0x71 rules). Mirrors: 800D2C5C
  (+0x107F axis, +0x1040 plane: floor surfaces with flag 2; level 0x5C z at -39.2), 800A8FF4 +0x148 = 800CF9D8 within
  entry +0x88, 800944CC's second draw at +0x148 with the forced LOD DAT_80407D6C = 1 (NuDlSetForcedLod). 19 levels.
  Not ported: 800AA4A8 (weapon parts, their reflections). LSW_NO_REFLECTIONS, LSW_TRACE_REFLECT, LSW_TRACE_LAYERS.
  Next: the weapon parts 800AA4A8 (sabers 800A9794), the part emitters 80072D10, or the control callback 800FDA20.
- Stage 6 part 68, weapon parts (2026-12-04): stage6.md "part 68". 800AA4A8 after a drawn creature: sabers / guns
  800A9794 (locators info +0xCC + k; handle / blade / glow / glow2 specials by type, dead = handle only, glow2 jitter
  AI +0x5D4 now kept), deka shield 800AA178, walkie-talkie 800AA2F4 (+0x6B4: 800FAE64 unported, so 0), moustache;
  each with its "_ref" reflection. Extras flags (801D59A6 + i x 0x10) all 0. Not ported: 800AAA2C (vehicle models
  never loaded), 800F78FC, the type 0xF part. LSW_NO_PARTS, LSW_PARTS_FULL, LSW_TRACE_PARTS.
  Next: the part emitters 80072D10, the control callback 800FDA20, or the walkie-talkie control 800FEBEC.
- Stage 6 part 69, part emitters (2026-12-04): stage6.md "part 69". game/emitters.cpp: .par loader 80075760
  (templates 80074F48, all versions 1..12; every disc .par to its end; Vader_C / Factory_B / Dogfight_A / Gunship_A
  place emitters, GENERAL.PAR empty), level load 8010BCF0 (+0x5E4, table 80109550 at +0x1BC), boot general.par,
  80072D10 (clock 900 / 800, on / off, range gate, EmitterRand seed 0x5C0999), 80074D14; parts' spins, carried
  effect (800608E0 prewarm), trails, hit / end bursts, sub-template. STAND-IN: sounds by name (8006DDC4).
  LSW_NO_EMITTERS, LSW_TRACE_EMITTERS.
  Next: the control callback 800FDA20, the walkie-talkie control 800FEBEC, or the code callers of 80074D14.
- Stage 6 part 70, Yoda's control callback (2026-12-04): stage6.md "part 70". 800FDA20 (only Yoda, type 0xF) +
  his anim callback 800FDDF4: saber away -> hover jump 800EF000 (into-hover 0x4E / state 0x17, hover +0x7CB 1 with
  0x11 / 0x29, hops, out-of-hover jump 0x4F, landing 0x50 / 0x1D; also type 7 from 800FC72C), else 800ED648 mode
  0x18; 800E6638's hover path (height 0.175 / type 7 0.25 / states 0x23 0x28 0.2, eased toward +0x1BC = floor +
  height); hover dust effect 0x33; states 0x19 / 0x26 timers in all three callbacks. Not ported: Yoda's Force moves.
  Next: the walkie-talkie control 800FEBEC, Gungans' 800FE2A0, R2's 800FE5B0, or the code callers of 80074D14.
- Stage 6 part 71, battle droids' callbacks (2026-12-04): stage6.md "part 71". 800FEBEC (types 2, 0x3F..0x41):
  weapon always out (+0x7B4, +0xF24 0x10000000), state 0x1B timer, 800F99D4(attack, 0, 0, 0, 0), the commander's
  walkie-talkie 800FAE64 (Force button, state 0x1E, anim 0x1B, +0x6B4 ramped by its event times 80095724); anim
  callback 800FEE14. Placed droids now shoot (Retake_A). The AI never presses the walkie's button (player only).
  Next: the Gungans' control 800FE2A0, R2's 800FE5B0, C-3PO's 800FFD70, or the code callers of 80074D14.
- Stage 6 part 72, Gungans' callbacks (2026-12-04): stage6.md "part 72". 800FE2A0 (types 9, 0xB, 0x20): no attack,
  800ED648 mode 9 (double + air jump); anim callback 800FE40C. No Gungan is a live creature in story play (Gungan_A's
  Jar Jar is InActive by script). Test hook LSW_PLAYER1=<hex type> (player 1's character; free play not ported).
  Next: R2's control 800FE5B0, C-3PO's 800FFD70, the boys' 800FF9FC, or the code callers of 80074D14.
- Stage 6 part 73, R2's callbacks (2026-12-04): stage6.md "part 73". 800FE5B0 / 800FE878 (types 0xA, 0x2C): the hover
  (800ED648 mode 4 = jump kind 5 + 800E6638's state-0 block: +0x7CB 1 rise, 2 held info +0x64 s, 3 slow fall), panels
  800FAB34 / 800FA8A8 (lock spline, mask 0x10: doors unlock + open, gadgets start), the zap 800FA340 -> knock-down
  800D4FDC (state 0x1B, anim 0x47, 8 s). LSW_START_POS takes a 4th value (facing, hex).
  Next: C-3PO's control 800FFD70, the boys' 800FF9FC, the destroyer droid's 800FF374, the PK droid's 800FF014,
  or the code callers of 80074D14.
- Stage 6 part 74, C-3PO's callbacks (2026-12-04): stage6.md "part 74". 800FFD70 / 800FFF50 (types 0x1D, 0x1E):
  panels with mask 0x410, knock-down, anims by health +0x7D7 (801044F0 down, 801045E4 panel; fall / idle / walk),
  the mover's 0x1D / 0x1E speed. FIXED: AddCreature (800A55D4) now sets +0x7D7 = 4 (players had health 0).
  Next: the boys' 800FF9FC (Anakin_Boy 0x14, BobaFett_Boy 0x35), the destroyer droid's 800FF374 (0x01), the PK
  droid's 800FF014 (0x2B), or the code callers of 80074D14.
- Stage 6 part 75, the boys' callbacks and vents (2026-12-04): stage6.md "part 75". 800FF9FC / 800FFB84 (types 0x14,
  0x35): jump mode 0, the vent crawl 800EB3B8 (state 0x12, stages 1..3 by +0x7CA) through the level's teleports
  (ConfigureLevel's "teleport_start" -> world +0x220, 4-point splines; finder 800EB1F0). FIXED: format-2 (.can) anim
  lengths (800215F0 on the relocated anim: were 0). LSW_TRACE_VENTS.
  Next: posing .can anims (80016A98; 855 character anims), the destroyer droid's 800FF374 (0x01), the PK droid's
  800FF014 (0x2B), or the code callers of 80074D14.
- Stage 6 part 76, posing .can anims (2026-12-04): stage6.md "part 76". nuanim.cpp NuAnimPoseCan = 8001BD70's
  format-2 branch: time record 80016A98 (32-frame blocks, s16 count), curves 80016E28 (types 1-6: float / packed
  Hermite keys, steps, bits), joints 80019248 + 80017EA0 (no override; flags 1 rot, 0x20 bind, 8 scale, 0x10 parent
  scale undone, 0x40 root scale; joint +0x51 bit 8 pivot +0x40). Pointers = file + (value - base). The creature
  draw poses the 855 .can anims (was the rest pose). LSW_TRACE_CAN.
  Next: the destroyer droid's 800FF374 (0x01), the PK droid's 800FF014 (0x2B), the code callers of 80074D14, or
  anim blending (800944CC's second set / blend, still the rest pose).
- Stage 6 part 77, the destroyer droid (2026-12-04): stage6.md "part 77". Droideka (0x01) control 800FF374 (guns
  out, state 0x1B, 800F99D4 fire / 0x80, roll 800FB364: stick at info +0x18 - 0.1 -> state 0x10 anim 4, released ->
  fold 0x11 anim 0x27; shield 800FB548: +0x6AC -> 1 / 0 at 5/s) and anims 800FF584 (0xB +0x79C, 0x11 0x27, 0x10 4,
  walk 5 / 0 by half of info +0x10 + +0x14). LSW_TRACE_DEKA.
  Next: the PK droid's 800FF014 (0x2B), the code callers of 80074D14, or anim blending (800944CC's second set /
  blend, still the rest pose).
- Stage 6 part 78, the PK droid (2026-12-04): stage6.md "part 78". PK droid (0x2B) control 800FF014 (shared steps,
  state 0x1B, Force use, landing; no weapon / jump / attack) and anims 800FF1D8 (0x19 / 0x1B +0x7A6, 0x20 0x2F, flag 8
  fall 6, else 800FC4F4 + 800F8414(1, 0) + 800F8618). Its anims are .can (part 76).
  Next: the code callers of 80074D14, anim blending (800944CC's second set / blend, still the rest pose), or
  800F77A4 (every control callback's shared step, still stubbed).
- Stage 6 part 79, anim blending (2026-12-04): stage6.md "part 79". 80093654's blend (set-up when both anims
  have data and blend times > dt; +8 / +0xC clock; both clocks run; DAT_80408DE4 re-blend rule off (2)), the
  draw's 80019F30 (ANI4: 80020BC8 + 80021010 (no -1s) + 8001B7E8; .can: 8001752C). FIXED: the single pose
  (8001B22C) adds the key's z as it is (the port mirrored joint offsets: capes in front). LSW_TRACE_BLEND.
  Not ported: flag-0x20 callbacks, the second set +0x52. Next: the code callers of 80074D14, or 800F77A4.
- Stage 6 part 80, the Force push-back (2026-12-04): stage6.md "part 80". 800F77A4 (shared control step): inside
  radius - 0.2 of the source (80103F70; script SetForceBack 8013C0C4, Dooku_C only) -> 800ABA78 + 800A2F94, state
  0x28 for 0.5 s (backs off at 1.2 facing the source), out past radius + 0.2 -> -1. LSW_TRACE_FORCE_BACK; test
  hooks LSW_CHEAT_PROGRESS=N, LSW_CUTSCENE_DONE. Not ported: the bubble 80103F84 (Dooku_C level update 800C4614).
  Next: the code callers of 80074D14, or Dooku_C's level callbacks (800CE1EC / 800C4614).
- Stage 6 part 81, 80074D14's callers (2026-12-04): stage6.md "part 81". Lookups 8009587C (debris index) / 8010B6FC
  (part template) from the tables' +0, 8010B780 (part effects 0..5). Blowups' deb_name / part_effect_name now resolve and
  burst at a break (80120EF8); CreatureKill 0x5E's TRAINING_P; script AddPartDebris 80132C40 (Grievous_A ROCK_FALL: as
  data, it frees before its first throw) and NearestPlayerToLocator 80084A74. Not ported: the PK droid crate 800D07B0
  (world +0x175C), Dogfight 8014626C, pod mines 8014D490.., blast-hit part handlers 800B97DC / 80120AEC, 800BDA3C.
  Next: Dooku_C's level callbacks (800CE1EC / 800C4614), BigJumpToLocator, or the PK droid crate.
- Stage 6 part 82, Dooku_C's level callbacks (2026-12-04): stage6.md "part 82". src/game/level_cbs.cpp (from
  RunLevelCallback): mode 800CE1EC (DookuFight = 0, ShowHearts, special dooku_force), update 800C4614 (Dooku (0xE,
  SetBoss 80138220 bit 2) dead or 0 HP -> next level 0x52 Dooku_Outro; then the Force bubble 80103F84 at the source),
  2D 800CE280 (ShowHearts == 1 -> boss HUD 800D95B8; the 2D callback now also runs in the specials phase).
  CreatureFindType 800D515C. Not ported: free play's 800BB3FC, 8009E8B4. LSW_TRACE_LEVEL_CB.
  Next: BigJumpToLocator, the other bosses' level callbacks, or the PK droid crate.
- Stage 6 part 83, BigJumpToLocator (2026-12-04): stage6.md "part 83". Script BigJumpToLocator 8012E9AC / BigJump
  8012EC80 (tgt_character=, slam) -> 800EF8F4 (state 0x24: flight anim 0x14 / 0xB / 7, start +0x5EC, end +0x5F8,
  +0xF30 factor) and 800EFB08 after the control callback (line + 2 sin x info +0x48 x factor; landing anim 0x15 / 0xC /
  8). +0x9C kept (frame start). 800D1174 the last safe position (+0x1C4) ported: BigJump aims at it, respawns use it.
  Not ported: the slam's blast 800BA2E8, sounds / shake / rumble, AI path jump links (+0xF38). LSW_TRACE_BIGJUMP.
  Next: the other bosses' level callbacks, the AI special links (8012AD98: jumps, ladders), or the PK droid crate.
- Stage 6 part 84, AI special links (2026-12-04): stage6.md "part 84". 8012AD98 (route hook: flag-4 links, jumps 1 / 2 /
  0x20 stages +0x347 0..5 with take-off at B's edge, zip-ups 0x18, 0x20000000, tubes 0x40, big jump 0x1000), 8012A8C8
  (special node +0x3D8 in progress, +0x108A/B/C), 8012A718 (warp to a node when out of view 1 s: 80023F80 =
  NuViewSphereOutside), 8012A2EC (2 s at a wall +0x1E8 -> big jump to the checkpoint). Path +0x38 = last frame's +0x58.
  Not ported: node specials (8008A914), swap timer DAT_804099B0, link switchers 8012BF24 (+0x21). LSW_TRACE_SPECIAL_LINKS.
  Next: the other bosses' level callbacks, the link switchers 8012BF24, or the PK droid crate.
- Stage 6 part 85, Dexter's Diner locators (2026-12-04): stage6.md "part 85". Map_E (0x7B) callbacks 800C7DB4 ->
  800C6FB8 (rooms' areas / paths / doors, CounterA/B pairs), 800CF1BC (Room 0xFFFF), 800C8014 -> 800C757C ->
  800C78EC (room by player 1's start position: its path current = 8008F294 (AiSys::cur_path), players re-tracked,
  tables Table_%d). Actions SetCounterLocator 80139278 (800C72D4), SetTableLocator 80139324 (800C71AC), CallDexter
  80139388 (800C749C). Player 2 (script party) now goes table -> exit. Not ported: spawns 8012C1C8 (customers, Dexter,
  waitress), Kill 80138500, the hub's other update parts.
  Next: Kill 80138500 / the creature spawn 8012C1C8, the other bosses' level callbacks, or the link switchers 8012BF24.
- Stage 6 part 86, script spawns + Kill (2026-12-04): stage6.md "part 86". 8012C1C8 = CreatureScriptSpawn (type,
  pos, angle, script, path ref, no_snap), Kill 80138500 (800D3054(c, 5), respawn flags), GotLocator 80083B90 (was a
  0 stub: scripts skipped their locator steps), +0xEF4 dead callback, player death -> stand up after 2 s. Diner: model
  streamer 800AB534 (Dexter, waitress, 0x5E, unlocked hub characters; DAT_80408DF4 = add), customers / Dexter /
  waitress spawned; Dexter serves player 2. Unlocked list = {3, 4} (unlocking not ported: no customers yet).
  Next: the character unlocks (801D56C8), the other bosses' level callbacks, or the link switchers 8012BF24.
- Stage 6 part 87, character unlocks (2026-12-04): stage6.md "part 87". Unlocked list 801D56C8 (count DAT_8040B044,
  save bits 803E0470 = progress +0x1D8): 800AC304 CharUnlocked, 800AAE44 CharUnlock, 800AC384 rebuild (new game 800B43F0
  |= 0x18, after a load), 800AC444 range. IAmAPartyCharacter 80135DDC (player 2 now follows, not a customer). Test hook
  LSW_UNLOCK_CHARS=N: diner customers come, get served, leave. Not ported: rewards 800DA478, shop 80147F90.
  Next: the level-end rewards 800DA478, Dexter's shop 80147F90, the other bosses' level callbacks, or 8012BF24.
- Stage 6 part 88, status screen (2026-12-04): stage6.md "part 88". <chapter>_Status levels = menu 27 (update
  800DA478, set up by 800D9BB8 at the level change, chosen by 800CB8F0). Steps: first completion, characters,
  gold brick / true-jedi bar, studs into 803E049C, minikits + award, story / free-play choice, autosave, exit 800DF0D0
  (next chapter or hub). game/status.cpp, LSW_TRACE_STATUS. Not ported: the draw 800DD1C8, the brick burst 800DCB80.
  Next: the status screen's draw 800DD1C8, Dexter's shop 80147F90, the other bosses' level callbacks, or 8012BF24.
- Stage 6 part 89, status screen draw (2026-12-04): stage6.md "part 89". 800DD1C8 in two phases (StatusDraw3D in
  pass_2d phase 0: models / specials; StatusDraw: text). Minikit vehicle world +0x208 (80141B38 / 80141358) and gold-brick
  runner +0x214 (80141958), drawers 800DC454 / 800DBDE0, records 802E0C94, award burst 800DCB80, rumble kick 800DF1AC.
  Camera mode 10 (status: eye 0, target +Z); scene-less levels draw their frame in a window; the 2D pass is lit by the
  default lights 8013FB08 (main loop order). LSW_STATUS_KITS=<n>.
  Next: Dexter's shop 80147F90, the other bosses' level callbacks, 8012BF24, or the hint panel 800D8B70.
- Stage 6 part 90, text run colours (2026-12-04): stage6.md "part 90". 8007B298's "~c" run colour indexes 801BBFEC /
  BFF8 / C004 by the raw byte: digits read past the 12 zero bytes ('0' white, '1' red, ...); button glyphs now show.
  Next: Dexter's shop 80147F90, the other bosses' level callbacks, 8012BF24, or the hint panel 800D8B70.
- Stage 6 part 91, Dexter's shop (2026-12-04): stage6.md "part 91". game/shop.cpp = menu 22: setup 801474EC, opening
  in 800C8014 (surface 0x1B), states 801492C4 (top 80148CC4 / shelf 801486FC / code 80149420), buying 80147F90 /
  80147E3C, on offer 800AAD10, draws 8014BCCC (Map_E +0x28) / 8014BD04 (+0x2C) / 800B359C, camera mode 11 (shop_cam
  sway, 8014BE18), GameCameraBlend 800B00B8. LSW_SHOP_OPEN / _STUDS / _CODE, LSW_TRACE_SHOP.
  Next: the hint panel 800D8B70, the other bosses' level callbacks, 8012BF24, or the save menu 1000.
- Stage 6 part 92, pad records (2026-12-04): stage6.md "part 92". The Rescue_E divergence was an OUT-OF-BOUNDS
  read: players 2..7 had +0x61C = GamePadRecord(player) past a 2-entry array, reading gametext.cpp's globals as input.
  Now the original's pool: AddCreature 800A55D4 takes the first free of 0x40 records at 803D9A58 (+0x58 bit 0x8000;
  records 0 / 1 = the pads) + 800A30A8's reset; 800D05E0 / 800D4DAC free. socksys_dec.inc's mfcr saves = 0 (UB only).
  Sweep 6443 -> 6378 (partners no longer act on garbage). Tools: Debug "[rtc]" reports, CMake LSW_ASAN (build-asan).
  Gotcha: a build-dependent result = check ASan first (/RTC1 misses out-of-bounds reads and array elements).
  Next: the hint panel 800D8B70, the other bosses' level callbacks, 8012BF24, or the save menu 1000.
- Stage 6 part 93, hint panel (2026-12-04): stage6.md "part 93". game/hints.cpp: records 801DCB5C (28 x 16: id, flags,
  time, repeat, delay), once-only bits = progress +0x208 (803E04A0), show 800D875C / hide 800D9A60 / update 800D88B8 /
  draw 800D8B70 (info special 0xEB; status screens centred + mirrored). 8007B298's word fill (flags != 0) + DAT_8040AF2C
  (GameTextLinesWidth / Measure). Wired: shop hints shelf, status choice 0x2AA, creature hints 0x274 / 0x276 / 0x25E /
  0x279 / 0x26B. LSW_TRACE_HINTS.
  Next: the other bosses' level callbacks, 8012BF24, the save menu 1000, or the hint show sites (8013AAB0 script).
- Stage 6 part 94, script hint words (2026-12-04): stage6.md "part 94". aiscript.cpp: SetHint 8013AAB0 ("id=" via
  80083958 -> 800D875C(id, 0)), SetHintComplete 8013AB40 (800D99C8), CancelHint 8013ABCC (800D9A60), conditions
  CurrentHintId 80137984, HintAvailable 801379F8 / HintComplete 80137A3C (parse 801379C8 atoi; id in r7). 14 level
  scripts use them (Negotiations_A 601 checked in the window). LSW_DUMP_SCRIPTS=<dir>, LSW_TRACE_AREAS.
  Next: DoorLocked 801357CC / ForceComplete 801363C0 / EitherPlayerIs 80136084 / DoorOpened 8013581C (the hints'
  gates), the other bosses' level callbacks, 8012BF24, the save menu 1000.
- Stage 6 part 95, door / force / player conditions (2026-12-04): stage6.md "part 95". aiscript.cpp: DoorLocked
  801357CC / DoorOpened 8013581C (obstacle +0x18 8 / 0x1000), ForceComplete 801363C0 (force record +0x20 bit 1),
  EitherPlayerIs 80136084 (DAT_80409004 / 08; not found = absent player 2 = 1). Negotiations_A hints run end to end.
  Next: Retake_G's newly reached LockDoor 8013AD6C / CloseDoor 8013ADE4, the other bosses' level callbacks, 8012BF24,
  the save menu 1000.
- Stage 6 part 96, script door words (2026-12-04): stage6.md "part 96". aiscript.cpp: LockDoor 8013AD6C (80108710:
  +0x18 |= 8), UnLockDoor 8013ADA8 (801087C4), CloseDoor 8013ADE4 (80106CD8), OpenDoor 8013AE20 ("stayopen" = keep,
  80106A30), DoorSetStayOpen 8013AEC8 (0x100, "FALSE" clears 0x120). Args r6, count r7, run r8. Retake_G checked.
  Next: Kamino_E's newly reached SetDoorFinished 8013AF84, the other bosses' level callbacks, 8012BF24, the save menu
  1000.
- Stage 6 part 97, SetDoorFinished (2026-12-04): stage6.md "part 97". aiscript.cpp: 8013AF84 = the door's +0x18 |= 0x20
  ("FALSE" clears it). Kamino_E Jango's R4_door_10 checked.
  Next: the other bosses' level callbacks, 8012BF24, the save menu 1000.
- Stage 6 part 98, Grievous_A / Maul_F callbacks (2026-12-04): stage6.md "part 98". level_cbs.cpp: Grievous_A start
  800CE834 (rocks_02 hidden after minicuts 0x4B + 0x4C), mode 800CE8C0, update 800C4EA0 (type 0x4A down -> minicut 0x4D),
  2D 800CE8FC; Maul_F start 800BE118, update 800BE284 (Stage 3 + type 8 down -> minicut 0x25; pipe sounds), 2D 800CD6A8.
  Minicut table 803EACC4[0x60] (STAND-IN: none played), 8011E9C4 stub. LSW_BOSS_DOWN=<n>, LSW_SET_MESSAGE=<name>=<v>@<n>.
  Next: Kamino_E (Jango) / Vader_C (Anakin) callbacks, the minicuts 8011E9C4, 8012BF24, the save menu 1000.
- Stage 6 part 99, turrets (2026-12-04): stage6.md "part 99". game/turrets.cpp = turret.c: world +0x578 (32 x 0x78),
  ConfigureLevel's turret_start blocks (shared number word local_12c; hitpoints= from the whole text), 801407F8 platforms,
  801403BC mode reset / 8014093C saved bits, 8013FCA0 aim + fire (base-pose frame, limits, ease 8, 800B6D94), 80140504
  hits (blowup break, disables / destroyed), 80140918 level target; TurretAlive / ActivateTurret. LSW_TRACE_TURRETS.
- Stage 6 part 100, Kamino_E / Jango (2026-12-04): stage6.md "part 100". level_cbs.cpp: start 800CD928, KaminoEReset
  800C0164, update 800C0EC0 (type 7 down -> 0x3B; doors open -> turrets active), Slave I 800C04C4 (states 0-5, hover,
  two-gun bolts at the turret target or nearest player), 800C0438 ResetTurrets, 800C03BC (bolt on Slave I), 2D 800CD980.
  LSW_SET_MESSAGE takes several ';'-separated entries.
  Next: Vader_C (Anakin) callbacks, the minicuts 8011E9C4, 8012BF24, the save menu 1000.
- Stage 6 part 101, Vader_C / Anakin (2026-12-05): stage6.md "part 101". level_cbs.cpp: start 800C67B8 (FinalFight,
  locator Bigjump_0, rock1..8/10/11 platforms), mode 800CF02C, update 800C6900 (Bigjump_0 follows player 1; both pad
  players on rocks -> FinalFight = 1 + "door_fight" 800C9648: STUB, the world +0x240 sock list isn't ported), 2D 800CF03C
  (the other pad player's hearts). LSW_START_POS2 places player 2.
  Next: the level doors (sock_start blocks, world +0x240, 800C9648 / 800C9AF4), the minicuts 8011E9C4, 8012BF24, the save menu 1000.
- Stage 6 part 102, level doors (2026-12-05): stage6.md "part 102". game/level_doors.cpp: ConfigureLevel's door_start
  blocks (world +0x240, 0x94 each; part 101 said "sock_start": wrong), 800C9490 planes, 800C9AF4 crossing per player,
  800C9648 travel (own level = mode restart 800B9D2C, now GameSetNextMode; map -> area status level; hub -> chapter menu
  0x18, not ported), 800C8E38's arrival part + 800C8CE4 (points 4,6.. = start positions). Arrival camera values kept,
  unread. LSW_TRACE_DOORS, LSW_DOOR_TEST=<door>@<n>, LSW_OPEN_AREAS=a,b. Negotiations_A -> B through door_to_room4.
  Next: the arrival camera (803E83FC, DAT_80409094), the chapter menu 0x18, the minicuts 8011E9C4, 8012BF24, the save menu 1000.
- Stage 6 part 103, chapter menu (2026-12-05): stage6.md "part 103". Menu 0x18 in game/level_doors.cpp (ChapterMenu*):
  800E27CC enter, 800DF360 update (A story -> DAT_8040B1B0's level; 0x10 "Y" back -> the door used DAT_8040B190 +
  mode restart; free play -> menu 0x19, not ported), 800DF8A8 draw (800E2398 area name / chapter / kits + jedi bar,
  800DF6A0 rows, icons in the 3D pass). STAND-IN: DAT_8040B174 = the door's area. LSW_OPEN_AREAS "a+" / "a*".
  Next: character select 0x19, the hub's area signs (800C8014), the arrival camera, the minicuts, the save menu 1000.
- Stage 6 part 104, free-play select (2026-12-05): stage6.md "part 104". Menu 0x19 in game/freeplay_menu.cpp (800DFC04 /
  800E0790 / 800E283C / 800DFAB0 / 800E0518 / 800CC830); team 800BA87C + 800BA74C = character.cpp CharFreePlayList;
  HudCharGrid's list args (800AAF44). Free play (DAT_804091F8) is now a real flag (GameFreePlay) read by the level start
  (8040B024 / 803E82B4), doors, hints, obstacles, AI "Freeplay", true-jedi target. Area +0x3A / level +0x45 are
  boot-written: use AreaLevels / raw[0x45], not the DOL bytes. Map_E -> free play -> TC-14 in Negotiations_A.
  Next: the free-play swap (L / R), the hub's area signs (800C8014), the arrival camera, the minicuts, the save menu 1000.
- Stage 6 part 105, free-play switch (2026-12-05): stage6.md "part 105". creature.cpp CreatureFreePlaySwitch = 800A5DBC
  (L back / R on, held 1 s then 0.25 s (AI +0x764); order 801D5358, 56 types; loaded + hub + unlocked; not in the hub /
  story) and CreatureSetCharacter = 800A41D8 (another character in place: link / hit points kept, floor re-set, 0xF
  hover offset). AI +0x6F8 (icon blink, 2 s) now counts down (800D197C). The game reads L / R from the analog
  triggers: LSW_PAD_TEST's L / R push them. LSW_TRACE_SWITCH.
  Next: the hub's area signs (800C8014), the arrival camera, the minicuts, the save menu 1000.
- Stage 6 part 106, hub doors and signs (2026-12-05): stage6.md "part 106". hub_doors.cpp = 800C7DB4 / 800C8014 /
  800C88E0's door parts: area records' chapter (+0x44) / control-room (+0x48) doors and ep1-3 locked / unlocked by
  progress (one opening locks the rest), episode / chapter / control signs (fades 2 / s; DAT_8040B174 now feeds
  800E2398, the part-102 stand-in gone), bonus door "%i/%i" gold bricks + bar, control door 2 s -> menu 0x17 (not
  ported). FIXED: the episode count (+0xC) is boot-written (800B3D88), the DOL's is 0: EpisodeAreaCount (episode
  doors / shop rule 3 never saw an area). LSW_TRACE_HUB_DOORS, LSW_GOLD_BRICKS, LSW_AREA_KITS.
  Next: the minikit model on control doors (800E2220), the arrival camera, the minicuts, menu 0x17, the save menu 1000.
- Stage 6 part 107, minikit count model (2026-12-05): stage6.md "part 107". hud.cpp HudKitsCountText / Model = 800E2220
  ("%i/%i" + the turning mini_kit_pickup, special 0xEA at y -0.475, 0.25 x sin(show)) and HudSpecialRotated = 800D93AC
  (order 2). Used by the chapter sign / menu (800E2398, x -0.3 with the true-jedi bar) and the control-room doors.
  Next: the arrival camera, the minicuts, menu 0x17 (control room), the save menu 1000.
- Stage 6 part 108, arrival camera (2026-12-05): stage6.md "part 108". camera.cpp mode 5 of 800AD4C4: a door's
  cam_spline (eye p0, target p1 or the players' mean with cam_lookatplayers, held while cam_wait runs), else one
  frame; leaving it blends over cam_blend_time (delay cam_wait without look-at). GameCameraCut = DAT_8040AFA8 (1 in,
  2 held, 3 out): no stick at 2, no player damage / free-play switch, InMiniCut, hints, AI pads. 800C9238's clear.
  10 doors on 9 levels. Next: the minicuts (8011E9C4), menu 0x17 (control room), the save menu 1000, the scripted
  camera (mode 2, 800B01C4).
- Stage 6 part 109, minicuts 1: loading (2026-12-05): stage6.md "part 109". nu2/gcutscn.cpp = 8003A244 (.cct / .cc2:
  base-relative pointers stored as file offsets; camera / locator / rigid / character / trigger fix-ups, 8001678C
  animations), the instance 8003A878 (systems not ported). game/minicut.cpp = 8011E8D4 / 8011C168 (8 slots, level
  entry +0x30 list), config_801171A0 (24 keywords, next_cut_scene / goto_level), 8011E9F8, 8011E9C4. LSW_MINICUT_SURVEY:
  96 / 96 load, 0 bad pointers. LSW_TRACE_MINICUTS=1|2. Next: minicut playback (8011E308 start, 8011D78C update,
  the systems' instances / evaluation, the camera), then the callers; menu 0x17, the save menu 1000, camera mode 2.
- Stage 6 part 110, minicuts 2: playback (2026-12-05): stage6.md "part 110". gcutscn.cpp: the instance (time / flags,
  global list, 8003AD00 / 8003AEA4 / 8003ABC4 / 8003B118 / 8003B310, 8003F02C -> 8003BA5C with loops, chains, repeats)
  and the camera system (8003F6E4, 8003F794, 8003C924: switches 800407F4, node via nuanim NuAnimCutNode = 80016A98 +
  800187F4, placed by +0x18). minicut.cpp: 8011E308 (placement, rate, flag-1 active cut), 8011D78C (each frame; end:
  next_cut_scene / door / new_mode / goto_level), 8011EA74, 8011E968, 8011D4F8 (level intro cut, entry +0x40), counters
  803EACC4 / 803ED44C. 800AD4C4 takes the cut camera; 8009FB78 skips creatures / obstacles / pick-ups while active.
  Not yet: the cut's rigid / character / locator / trigger systems (8003DA04, 8003E5C4, 8003E0B4 ...) and its sounds.
- Stage 6 part 111, minicuts 3: the cut's actors (2026-12-05): stage6.md "part 111". gcutscn.cpp: rigid system (fix-ups
  8003FC1C / 8003FD38, instance 8003DA04, eval 8003DD80, update 8003E0B4, draw 8003E328) and character system (8003E5C4,
  eval 8003E9B8 via NuAnimCutCurves, draw 800403FC); 8003F0E0 -> 8003C754. game/cut_chars.cpp: cut.c callbacks (8011E864:
  CUT_FindCharacters 8011EE98 = level model list DAT_804093E8 by name, 8011F0F4, 8011EF88, draw 8011C4B8 with blend /
  lights 8013FC1C / blob shadow / reflection, rigid reflection 8011D30C) and 8011E1EC MinicutsDraw. Flag-2 cuts skip the
  creatures and world block; the scene only with draw_world. Not yet: morphs 80019634, locators 8003F4DC, triggers, sounds.
- Stage 6 part 112, minicuts 4: the cut's soundtrack (2026-12-05): stage6.md "part 112". First audio: nu2/nusound.cpp =
  the two stream voices (NGCStreaming 800466E4 / 80047978: messages 1-7, states 0-4, 0x10000 chunks = 0x8000 L + 0x8000 R
  DSP ADPCM into a 2-half ring, history reset at each wrap, stop after 4 silent chunks), platform/pc_audio.cpp (SDL3).
  Streams = music table 801DD388 (246: 118 music, 128 cut soundtracks; "X_L.dsp" -> "X.gcm"). game/music.cpp =
  8006C9E0..8006E288 (state 801BB44C, fades, 8006D69C per frame, cut soundtrack 8006CF50 / wait 8006CECC). Mono (DAT_804082C0
  never written), soundtrack gain 1.6 (0.5% clips). LSW_TRACE_MUSIC=1|2, LSW_AUDIO_WAV, LSW_NO_AUDIO. Next: level music
  callers (800E4DF4.., table 801DD10C), sound effects (NGCSound, Audio.cfg).
- Stage 6 part 113, the level music (2026-12-05): stage6.md "part 113". game/level_music.cpp = 800E595C (level start,
  entry +0x3C), 800E5714 per frame (800E4DF4 levels' rules, 800E5454 after soundtracks 801DD2F8), 800E5C14 (options Accept),
  800E6320. Pairs 801DD10C (Quiet / Action: a player fighting = +0x304 or +0x2F4 alive within 3; 6 s hold; the Action staged
  at volume 0), ambience 801DD294 (music option off = options +5). Start times go to 801BB460: never read (tag 10). Music
  volume 8006DF68 wired. Stubs: trigger area 800984DC, pod race moments. LSW_MUSIC_OPTION. Next: sound effects (NGCSound,
  Audio.cfg), the trigger area (800984DC).
- Stage 6 part 114, sound effects (2026-12-05): stage6.md "part 114". game/sfx.cpp = Audio\Audio.cfg (8006C748: 550
  samples, 44 groups; lookups 8006B244 CRC / 8006DDC4 prefix), 8006B328's rules (groups by LCG, near / far, cull, volume x
  effects option, 2D pan, loops by position pointer); nu2/nusfx.cpp = Audio.fpk DSP ADPCM samples, 64 voices, 2D / 3D mixes
  (800451BC / 800452FC), keep-alive 800460C4 (STAND-IN: SDL stream, linear resampling). All stubbed callers wired (creatures,
  landings 800E6208, deaths 800E3824, bolts, force, pickups, HUD, obstacles, turrets, emitters, particles, menus). Names from
  the DOL: s_MK_Loop = "MK-Loop". Open: force records +0xE0.., rumble 80034FD4, level callbacks' sounds, footsteps 800E36B4.
  LSW_TRACE_SFX, LSW_SFX_WAV. Next: rumble, footsteps, the trigger area (800984DC).
- Stage 6 part 115, footsteps (2026-12-05): stage6.md "part 115". creature.cpp footsteps = 8010B35C (800A76AC after the
  anim advance; not blending, list record flag 0x100 "footsteps"; frame3= / frame4= always, frame1= / frame2= for types
  2 / 0x3F / 0x40 / 0x41; crossed between +0xC and +8, wrap aware) -> 800E36B4 at the feet (FS_WaterWade, FS_PWalkM,
  Kas_Walker_FS, FS_CreaRun, FS_DWalk / FS_JWalk M or S: M by level 0x45 / 0x46 sock, area 7, entry flag 0x20000).
  Test: LSW_STICK_TEST walks the player. Next: rumble (80034FD4), the trigger area (800984DC).
- Stage 6 part 116, rumble (2026-12-05): stage6.md "part 116". nu2/nupad.cpp motors = 800340E0's tail (per port: state
  1 start / 2 run / 3 fade / 4 stop, pattern (tick & mask) % 3, fade chance by 8000C038, 600-frame run then 300 rest),
  80034FD4 / 80034A9C / 80035050 / 800451B4 / 80044F6C / 80044F28; per frame in 8009FB78 (option + player creatures).
  CreatureRumble = 800ABFCC, PlayersRumble = 800AC0C0; 800AC020 / 800AC058 are dead (sustain = fade = 0). Sounds,
  status screen (800D9AB0 -> 80039CB0), options toggle wired. LSW_TRACE_RUMBLE. Next: the trigger area (800984DC).
- Stage 6 part 117, the camera's sock (2026-12-05): stage6.md "part 117". The "trigger area" DAT_803E0198 +1 = the sock
  the game camera follows (camera record 803E0118 +0x80, filled by 8009AFE0 in mode 1); 800984DC is the sock walk.
  camera.cpp GameCameraSock() feeds the Kamino music tests (800CC558 / 800CC5D8) and turrets' level 0x39 test.
  Not ported: 800CD8E8 / 800C10CC (DAT_8038E7A1). Next: the Force records' sound ids, the levels' callback sounds.
- Stage 6 part 118, the Force records' sounds (2026-12-05): stage6.md "part 118". force.cpp ForceSoundsConfigure =
  80119B00: config "forcesfx_start" blocks, forcename=" -> processsfx=" (+0xE0) / completesfx=" (+0xE4) / returnsfx="
  (+0xE8), each searched after the last (8006B244 ids); type 8 groups share the first set (test +0xE8 != 0, kept).
  55 of 63 play levels use it. 800E3928 (the level's sound users) still a stub. Next: the levels' callback sounds.
- Stage 6 part 119, the level callbacks' sounds (2026-12-05): stage6.md "part 119". level_cbs.cpp: Maul_E (laser
  gates), Cruiser_G / Negotiations_A (coin door; handles -> pickups PickupsAppear 8013F0AC), Retake_E (lifts, shutter),
  Maul_A (racks, starfighters, doors, Maul's run, 2D hearts), Factory_G (prisons, Obi-Wan held, minicut 0x34),
  Factory_D (buckets). Hooks LSW_CB_ANIM / LSW_FORCE_DONE. Not yet: Factory_B (conveyor 8014C728..), Cruiser_D.
- Stage 6 part 120, Factory_B's conveyor and colour game (2026-12-05): stage6.md "part 120". Minicut 0x33 started by
  800B4DF0 (level 0x42 case only), stopped at frame 20 by the stop_conveyor gadget (state DAT_8040B18C), belt loop +
  ConveyorStopped, creature belt push (800E8B1C). Colour game 8014C728..8014D01C (valves, pipes, 3 right -> mini_tube).
  Hook LSW_OBST_OPEN ("!gadget" starts one). Next: Cruiser_D's lift chase, 800B4DF0's other level cases.
- Stage 6 part 121, Cruiser_D's lift chase (2026-12-05): stage6.md "part 121". 800C48A4 / 800C4978 / 800C4A8C: the
  lift special kills players on its platform or past its Z while moving, LiftChase message, r2_lift sends it back,
  held at its end once Cruiser_E is visited. Level state record visited bit (+0x1D0, 800CB8F0), cleared at area change
  (800C910C); FIXED PickupsStore wiped the record. OPEN: obstacles / doors / terrain platforms are global, not per world.
- Stage 6 part 122, per-world level data (2026-12-05): stage6.md "part 122". load_level moves each module's per-level
  globals (obstacles, turrets, Force records, doors, pick-ups, AI, terrain / socks bridges with an arena per slot) to
  a stash per world slot (WorldStatesSwitch / WorldStatesReset, level.cpp): a cached world comes back as it was left.
- Stage 6 part 123, the player's death and respawn (2026-12-05): stage6.md "part 123". 800D3054's player part (rumble,
  camera blend, put back at +0x1C4, AITrackLinks), 800D0964's stand-up (2.5 s immunity +0x102C), 80103590
  CreatureSpecialEnd (Force record flags, state reset, 0.5 s camera blend; force.cpp).
- Stage 6 part 124, the mode start's level switch (2026-12-05): stage6.md "part 124". 800B4DF0's switch
  (level_cbs.cpp LevelModeSwitch: pod races, Maul_A / Dooku_B chains, Cruiser_A / Temple_B starts, Retake_F's
  platters) and tail (DAT_8040915C 0x10 / 0x20 / 0x40); 80105500 ObstacleChainSet, 80107BFC / 80108EEC, 801209A4
  BlowupsShow, 800B4C28 OptionsLevelVolumes (area volumes + sound distances).
- Stage 6 part 125, Kashyyyk_D / Gunship_B starts (2026-12-05): stage6.md "part 125". 800C5498, 800C3FB8,
  800CE144 + 800C3A24 (laser delays) in level_cbs.cpp; 800B4DF0's cases for both now real. Updates not ported.
- Stage 6 part 126, Gunship_B's update (2026-12-05): stage6.md "part 126". 800C42A0 (poop gadget, 45 s
  countdown, cubes -> minicut 0x3B), 800C3B54 lasers (hits), 800CE18C / 800D7ED8 HudCountdown (hud.cpp).
- Stage 6 part 127, Kashyyyk_D's update (2026-12-05): stage6.md "part 127". 800C5B9C (pod_a1 -> minicut 0x51,
  a boulder every 8 s), 800C5A10 (ball part), 800C5640 / 800C582C part callbacks. Break-up 80120AEC: stub.
- Stage 6 part 128, boulder break-up (2026-12-05): stage6.md "part 128". 80120AEC = force.cpp BlowupSpawn
  (Lego pieces); piece callbacks 8013F24C / 8013F1B0 / 8013F1DC + cooldowns (pickups.cpp). 80120EF8's: stub.
- Stage 6 part 129, Force-record flying parts (2026-12-05): stage6.md "part 129". 80120EF8's blowup parts now
  fly as Lego pieces (force.cpp force_break: entry +0x38 normal / +0x44 magnitude, user velocity push).
- Stage 6 part 130, blowup explosion (2026-12-05): stage6.md "part 130". Explosion ring 803EAAA0 in blasts.cpp:
  800BA2E8 add, 800BA390 per frame, 800BA2AC clear, 800B87BC blast (hit once, -1 = kill, push 2.0).
- Stage 6 part 131, blowup minikit (2026-12-05): stage6.md "part 131". force_break's first break of a minikit
  blowup calls 8014165C (hud.cpp HudMinikitPickup: flyer, count, MK-Pickup).
- Stage 6 part 132, free-play level end (2026-12-05): stage6.md "part 132". 800BB20C = level_cbs.cpp
  level_end_free (records -> delay -> LevelAreaExitLevel); Factory_G / Kashyyyk_D use it. Cruiser_F / Temple_C next.
- Stage 6 part 133, Cruiser_F's update (2026-12-05): stage6.md "part 133". 800CE490 (handle1 / 2), 800C4C4C
  (both done -> 2 s -> level 0x5F; free play 800BB20C). +0x24 800CE6B4 not ported.
- Stage 6 part 134, Temple_C's update (2026-12-05): stage6.md "part 134". 800CEC90 (force_end, dark_pullout*),
  800C6094 (force_end done -> minicut 0x54 at once; free play 800BB20C, no delay). +0x24 800C61DC not ported.
- Stage 6 part 135, Temple_C's +0x24 (2026-12-05): stage6.md "part 135". +0x24 runs every unpaused frame (8009FB78) and
  picks DAT_804093B8 = g_preload_level (load-ahead level; 800CC0F8 not ported). 800C61DC: players' centre 800AAC04 + sock / split.
- Stage 6 part 136, Cruiser_F's +0x24 (2026-12-05): stage6.md "part 136". 800CE6B4: players' centre past the split
  spline -> 0x5C (Cruiser_E), else 0x5F (0x61 in free play).
- Stage 6 part 137, the other +0x24 callbacks (2026-12-05): stage6.md "part 137". 39 of 41 ported (level_preload:
  29 split-spline levels by table, socks / fixed for the rest); extras = stubs; Negotiations_B / Kamino_A not ported.
- Stage 6 part 138, Kamino_E's extras (2026-12-05): stage6.md "part 138". DAT_8038E7A1 = emitter command 1 (Kamino_E
  minicut / camera sock 0x1E; Kamino_A 800CD8E8 the reverse); 800BE9B0 rain splashes (effect spawn 80141158 = stub).
- Stage 6 part 139, level effects (2026-12-05): stage6.md "part 139". game/effects.cpp: config rippleeffects (80118E74,
  <= 2 entries, types by 80141090), pool 801409B4 / add 80141158 / update 80140ACC / draw 801410F4; Kamino_E rain uses it.
- Stage 6 part 140, creature surface effects (2026-12-05): stage6.md "part 140". 8010980C (creature.cpp surface_effects):
  force-field sparks on wall types 0xC / 0xD (+ SabFField, AI +0x830) and water ripples at the feet; 800CFBFC axis turn.
- Stage 6 part 141, ledge-edge gravity (2026-12-05): stage6.md "part 141". 800E652C (creature.cpp ledge_edge): a player
  pushing into a wall 0.035..0.125 x (+0x1F0 / 0.21) above the floor, the wall ahead along +0x1068: gravity doubled.
- Stage 6 part 142, play types (2026-12-05): stage6.md "part 142". AI +0x7E5 from DAT_8040B004 (entry +0x43 / first
  player's sock +0x68; +0x7E6 for script spawns), ConfigureLevel's keyword pass (playtype= only), 800EA994 circle mover
  (Gunship_B) + 800E6E28 sock pull. 800E7684 (needs the view planes) and vehicle movers 800E7CE0: stubs.
- Stage 6 part 143, view planes (2026-12-05): stage6.md "part 143". 800ACCC8 = CameraViewPlane(0..5) (803E82F8..,
  corner rays +-0.85 x screen half size, near -0.333 / far +5, normals inward), 800AD23C players hidden from the
  camera (+0xF28 0x80 / 0x40 after 0.5 s, +0xF20), 800E7684 circle mover's screen-edge push.
- Stage 6 part 144, player marker (2026-12-05): stage6.md "part 144". 80102BE0 = creature.cpp player_marker: the
  icon + ring HUD flyers over a hidden (+0xF28 0x40) or blinking (+0x6F8) player; the swap pick (+0x7E4, pad 0x10,
  0.7 ahead). Swaps themselves (800EC68C / 800EC1C8, 800D197C's two-player tail): stubs.
- Stage 6 part 145, character swap (2026-12-05): stage6.md "part 145". 800EC68C swap_roles (pad, player bit, slot,
  studs, +0x208 0x46F8, hit points; 800AB98C script to Base), 800EC1C8 / 800EC2F4 sparkle trails (effects 0x25 / 0x26),
  800D197C's two-player request tail. Y beside the partner swaps (Gungan_A checked). 800D1840 = drop-out (part 147).
- Stage 6 part 146, players kept in view (2026-12-05): stage6.md "part 146". 800A647C keep_in_view (two human players
  only): a player outside the near / side / top-bottom planes gets the push +0x210 / +0x218 = v - n(v.n) + n x info
  +0x14; AI +0x770 = time held (drop-out at 2 s: part 147). +0xF28 0x100 = drawn once. 800A616C: stub.
- Stage 6 part 147, co-op drop-out / drop-in (2026-12-05): stage6.md "part 147". NO split screen: 800D1840 drops a
  player (bit off, script to Base, hit points kept, camera blend) when held 2 s by the view or undrawn off screen
  (800D197C pick); 8009F224 rejoins on Start / the 2-s timer (own character on screen, else 800EC9B8); 8009ED84 read
  modes 0 / 1 / 2 (Start only). Gungan_A checked with a hook. 800EC9B8 path untested; level 0x7B 80078F68: stub.
- Stage 6 part 148, vehicle movers (2026-12-05): stage6.md "part 148". Play type 1 dispatch: area 3 pods 800E83E4
  (throttle 80409760/68, floor tilt), else flyer 800E7CE0 (variant 8 + sock: track 800E7870, Gunship_A). Scroll push
  DAT_8040B000 (sock +0x6C) x DAT_8040AFE8 (80103D18) x (AI +0x724 + 1). AI +0x708 = 0 holds pods (race number
  DAT_8040B068 stays 1: pod-race mode callbacks not ported). Stubs: 800E7400, 800EA630, 800EA4B4, 80141E64.
- Stage 6 part 149, pod-race callbacks (2026-12-05): stage6.md "part 149". Lap DAT_8040B108 = 1 at an area change;
  mode callbacks set race DAT_8040B068 (B 1/4/7, C 2/5/8, A 3/6/9). Block world +0x198C (+0xB000 countdown, +0xB004
  clock, +0xB008 time left); 8014E468 clock, 8014E734 2D, 8014E9B8 HUD fades. Pods still hold: control callback
  80100478 not ported. LSW_TRACE_PODRACE.
- Stage 6 part 150, pod control callback (2026-12-05): stage6.md "part 150". 80100478 (creature.cpp pod_control):
  AI +0x708 eases to (2 - b) x boost + b (A held b 1 at 5/s, else 0.333 at 3/s); boost 800FC39C (surface 0x11,
  +0x774), catch-up 800E7238 (+0x724), walls 80100378 (inert outside the demo), engine loops. Pods now race.
- Stage 6 part 151, matrix turn orders (2026-12-05): stage6.md "part 151". 800A8FF4 by +0x107E: 0 Y8000 X Y Z,
  1 Y(ry+8000) X Z, 3 (vehicles) Y8000 Z X Y, 2/other Y(ry+8000) Z X (4/5 AI +0x594: stub); then own-axis AI +0x7AA z,
  +0x7AC x, +0x7AE y. Pods lean on slopes, gunships bank.
- Stage 6 part 152, pod creation (2026-12-05): stage6.md "part 152". .FSP race splines (80142BA8, LE v5; Catmull-Rom
  801425D0, by distance 80146B8C), CreatePod 8014F3EC (type via 8012CD50/8012CE4C: DAT_80408D08 IS set, by 8012A5D0),
  SetLapTime, RaceLap, mover 8014DDEC + 8014DB7C, matrix modes 4/5. Opponent pods race in B, C, A.
- Stage 6 part 153, Sebulba and mines (2026-12-05): stage6.md "part 153". Mines 8014D490 (special "mine" in the
  VEHICLE scene +0x1C8) / 8014DA40 / 8014D5A0 / 8014D7C8, pod-record lobs (80103BC8), sebulba.scp 8014F86C (killed by
  its own Kill: runs 1 frame), rotational mover 800EA630, non-player sock tracking. LSW_PODRACE_LAP=<n>.
- Stage 6 part 154, PodRace_C snipers (2026-12-05): stage6.md "part 154". 8014D0A8 (spline Sniper<lap> point pairs,
  up to 10) / 8014D1F8 (fire every 0.25 s when a player is within 90; within 2.5 lock 2 s and lead the player, kind-6
  bolts). DAT_80409004/8 = aisys p1/p2 (pad players), NOT 801D5338[0]/[1]: pod code fixed (pod_p1/pod_p2).
- Stage 6 part 155, pod-race lead marker (2026-12-05): stage6.md "part 155". 8014EBBC: a blinking special 0xD1 (green
  arrow) HUD flyer over the pacemaker pod's top (creature +0x1A0 = box top centre, 800D3814; Creature::head), alpha
  pulse sin x 128. Flyer r/g/b colour text only; specials draw their own model.
- Stage 6 part 156, bolt hits on parts (2026-12-05): stage6.md "part 156". 800B6BBC: alive parts with move 800C5640
  (Kashyyyk_D boulders) or remove 800B97DC (the bosses' Force throws, 800F5C34: part 157); box, then points 2..0 in the
  +0xE4 ellipsoid; end effect + BlastHit + rumble 0.7, boulder 800C582C(p, 0) directly. LSW_BOLT_AT_BOULDER=1.
- Stage 6 part 157, Force throws (2026-12-05): stage6.md "part 157". The throwers are bosses (Dooku_C, Maul_F, Maul_A)
  via script UseForce 80134574 (pad 0x2000, +0x620); 800F5C34 picks / throws a part (remove 800B97DC: effects by level),
  80139C90 removes them; 800B9164's damage branch (800D407C dmg +0x1E8 = 1, blocks 800B8DD0 + sparks 800F1220, push).
  Remove callback runs twice per hit (as in the original). LSW_SCRIPT_STATE=<from>:<to>[,..], LSW_PART_BLOCK=1.
- Stage 6 part 158, camera shake (2026-12-05): stage6.md "part 158". Jolt 800AFFD8(a, rec, axis, at) -> +0x130/+0x134/
  +0x176/+0x177, a damped sine (546 x sin, cycles per 0.333 s) turning the record's +0x40 matrix in 800AD4C4; noise 800AC8C8
  (+0x144 eased at 2/s, random points +0x10C/+0x118/+0x124); timed 800B02E0 (+0x148/+0x14C/+0x150). 13 jolt callers wired,
  scripts JudderGameCamera / CameraShake, minicut 0x16 tremor. LSW_TRACE_SHAKE=1.
- Stage 6 part 159, look-at + joint turns (2026-12-05): stage6.md "part 159". 80103680 = look-at request (key +0xFFC,
  point +0x1000, prio +0x1088; ForceUse / ForceThrow / zip-up / AI opponent / FaceCamera). Joint turns 3 x 0x34 at +0xF60
  (count +0x1083) from the callbacks' tails: head 800FB6B0 / 800FBB08, cloaks 800FBF98 / 800FC1BC; applied in ANI4 (8001AF8C),
  .can and rest poses (game/head_turn.cpp, nu2/nuanim.cpp). LSW_TRACE_HEAD=1.
- Stage 6 part 160, jedi Force moves (2026-12-05): stage6.md "part 160". game/force_moves.cpp: ForceFreeze 800F68D8
  (+0x650, states 0x22 / 0x23; script ForceFreeze 80138C90, UsingForceFreeze 80137AF8), Force on a part 800F4E8C (+0x64C,
  0x21; PartPick 800B99D0), grip 800F5504 (+0x678, 0x1F / 0x20), lightning 800F72B8 (+0x654, 0x27; part 800F6C98 / 800B96A8;
  SetForceLightningTarget 8013C1F4). 801261FC rewritten (other states: no 80103590). Pad Force = X. LSW_TRACE_FORCE_MOVES=1.
- Stage 6 part 161, partners' deflect (2026-12-05): stage6.md "part 161". Dooku_C's AI partners (Party.scp / FreePlay.scp):
  PlayerDeflectingPart 801362E8 = player 1 holds a part; DeflectPlayersPart 8013BF90 sets / clears f28 0x80000 (800F4E8C
  then holds player 1's part: three holders send the lightning ball to Dooku's hands). Fixed the holder bit for player -1.
- Stage 6 part 162, BeenHit (2026-12-05): stage6.md "part 162". Script condition 80136BFC = +0x1044 > 0 or +0xF24 bit 31
  (both from 800D407C). Used by every NonJedi.scp and the bosses (Dooku_C Stage4_BeenHit, Maul_F, Grievous_A, Jango, Vader_B).
- Stage 6 part 163, Force highlight (2026-12-05): stage6.md "part 163". 800F7B44 (fade 0..0.1 toward the latched look
  target, box -> +0x604 / +0x74C) and 800F78FC (two spinning camera-facing specials, info +0xC0 / +1). FIXED: 800A2100's
  info +0xC0 / +0xE4 now in the record (the jedi / Yoda param_7 read -1 before).
- Stage 6 part 164, lightning bolt draw (2026-12-05): stage6.md "part 164". 800282DC is an empty function (blr), as are
  800282E0 / 800282E4: the Force lightning's bolt is compiled out of the GameCube build; 800F7160 now ends with no stub.
- Stage 6 part 165, rumble sustain (2026-12-05): stage6.md "part 165". 800AC020 passes 0 / 0 to 80044F28, whose test
  (f2 or f3 > 0) fails: it never rumbles. CreatureRumbleSustain replaces its stubs.
- Stage 6 part 166, obstacle start (2026-12-05): stage6.md "part 166". ObstacleStart 8010624C (parts back at +0x10,
  animations playing, sounds, camera, rumble) from 80108DB4, 80106398 (touch / push back, Creature::prev_mid +0xA8)
  and Gungan_B's columns (800CCC98 / 800CCD14 / 800BC4FC: falling by sock 1 distance, Jar Jar hint 0x275).
- Stage 6 part 167, pod-race music (2026-12-05): stage6.md "part 167". The music's Tusken / Sebulba / explosion
  tests (8015015C / 801500F0 / 80150068); script actions MushroomCollapse 8014EDCC (arms PodRace_B's lap-2 cut
  machine) and EnableSock 8013A608 (sock +0x64 bit 0x200). Lap 2 plays Ep1_MawhonicCrash with minicut 0x17.
- Stage 6 part 168, pod steering hook (2026-12-05): stage6.md "part 168". LSW_POD_AUTOSTEER (+ LSW_TRACE_AUTOSTEER)
  steers player 1's pod to the sock centre line. Races still stall (PodRace_B 109.7, PodRace_C 147.4): the player's
  sock record (80098190) stops advancing and the pod drives into the wall. Open.
- Stage 6 part 169, pod stalls (2026-12-05): stage6.md "part 169". NOT the track search (80098190 / 80097948
  right: the pod is in its segment); the pod hits rocks mid-track that the test steering can't avoid. Hook gains a
  wall dodge and LSW_POD_WARP=<from>,<to>[,<step>]: Tusken (182, PodRace_B) and Sebulba (195, PodRace_C lap 3) reached.
- Stage 6 part 170, clone walker / Palpatine (2026-12-05): stage6.md "part 170". Control 801025A8 / 8010286C and
  anim 80104DA4 / 80102A3C callbacks (Kashyyyk type 0x5D, Cruiser type 0x64) in creature.cpp; CreatureHeadTurn.
- Stage 6 part 171, idle variants (2026-12-05): stage6.md "part 171". 800A5C64 (every anim callback), 800A5A3C
  (a random anim with list flag 0x10, minreps..maxreps), 800ABEB0 (reset, from AddCreature / spawn); AnimState idle_*.
- Stage 6 part 172, blob shadow keys (2026-12-05): stage6.md "part 172". level.cpp keyword values (int / float as
  8010CD84) and blobshadow_alpha= / fadenear= / fadefar= into the level entry +0x42 / +0x80 / +0x84 (+0x80 <= +0x84).
- Stage 6 part 173, Force record sounds (2026-12-05): stage6.md "part 173". 801237E4 / 801236A8 in force.cpp
  (own +0xE0 or the level default by entry +0x4C nibble, else "LegoForm"); ConfigureLevel default_sfx -> world +0x1E04.
- Stage 6 part 174, level sound users (2026-12-05): stage6.md "part 174". level_sounds.cpp: world list +0x1998
  (800E3928 from 6 callers, 800E64DC), sfxremove mask 8011A678, 800E3DC4 request bits (+ 800E3A74), 800E6504 per frame.
- Stage 6 part 175, creature speeds (2026-12-05): stage6.md "part 175". 80094FA0 CreatureSpeeds: Creature +0x230
  hspeed (x / z), +0x22C speed (full, or |vy| with no horizontal motion); readers 8010A0D8 / 800913BC not ported.
- Stage 6 part 176, AI stick speeds (2026-12-05): stage6.md "part 176". 800A696C's AI branch: run / walk from
  +0xF10 / +0xF14 (SetRunSpeed / SetWalkSpeed, not ported) else info; +0xF28 0x20000 at the walk cap when off screen
  1 s or rejoining -> 800A76AC sweeps x / z x 2.5 / run speed; 0x2000 / 0x20000 cleared each frame.
- Stage 6 part 177, script speeds (2026-12-05): stage6.md "part 177". SetRunSpeed 801326F0 (+0xF10: value, or
  multiply= / max= / max=default) and SetWalkSpeed 80139D84 (+0xF14: value, "default" = 0) in aiscript.cpp. Used by
  Maul_B / Dooku_B (SetRunSpeed "2" in Base).
- Stage 6 part 178, AI spawn set-up (2026-12-05): stage6.md "part 178". 800A30A8 ai_record_reset (AI fields,
  pad record, locator shadow floors, 80103EA8 Force highlight), 800ABC50 entry_sizes (shared with the character
  switch), 800A2F94 ai_reset completed (+0x71C / +0x594 left out).
- Stage 6 part 179, debris area (2026-12-06): stage6.md "part 179". 8006497C DebrisSetCurrentArea (DAT_8040840C):
  a playing minicut's render group (8011D6A4), 1 with none (8011D78C) or at a new mode; instances of another area
  stop. LSW_TRACE_DEBRIS_AREA.
- Stage 6 part 180, gunship trail (2026-12-06): stage6.md "part 180". 8010A0D8 gunship_trail: area 10, effect 0x2B
  at 75 x +0x230 / info +0x18 a second between last / this frame's floor points; area 3's 80109C50 a stub.
  LSW_TRACE_TRAIL.
- Stage 6 part 181, pod trail (2026-12-06): stage6.md "part 181". 80109C50 pod_trail (effect 0x17 under locators
  1 / 2; players' instances of effects 0x36 / 0x37 at them, 80064670), 8010BD90 PodTrailReset (801DEC0C..28 are
  debris instances, not sound handles). 800957E0: negative rate = 1 particle (fctiwz, unsigned compare).
- Stage 6 part 182, default lights (2026-12-06): stage6.md "part 182". 8013FB08 (SceneViewDefaultLights) now
  called by the main loop before the clear / world draw; pass_2d's own call kept as a stand-in.
- Stage 6 part 183, path-connection controllers (2026-12-06): stage6.md "part 183". game/pathcnx: pool 8012CA84
  (world +0x570, in AiSys) / reset 8012CB04, CnxController 80133AD8, create 8012BD1C (link 8008A6D4), frames
  8012CBA8 (bits transposed), update 8012BF24 after the turrets: links' flags / +0x21 follow a special's or cut's frame.
- Stage 6 part 184, SetPathCnxFlag (2026-12-06): stage6.md "part 184". 80134A14 (aiscript.cpp): one-off set / clear
  (FALSE) of 8013392C flags on the current path's link from -> to (8008A6D4 = AIPathFindLink), bothways (OBSTACLE implies it).
- Stage 6 part 185, object controllers (2026-12-06): stage6.md "part 185". Pool 80108AAC (world +0x574, AiSys objctrl) /
  reset 80108B3C (0xA8-stride overlap quirk), create 80108BE0, frames 80108D2C, update 8010859C (16 specials shown by a
  special's frame), script word ObjectController 80133EB0: no level uses it (pools stay empty).
- Stage 6 part 186, creature array header (2026-12-06): stage6.md "part 186". 80095038 (world +0x2E0: 0x218 header + 0x40 x
  0x1098 records) = AIAwareHeaderCreate (near table / pair / DontRaycastLOS per world slot); 800D4C88 (world start) =
  CreaturesWorldStart (array zeroed, DAT_8040B058 = 0; pads / players untouched).
- Stage 6 part 187, pick-ups world start (2026-12-06): stage6.md "part 187". 8013C620 = PickupsWorldStart (records on,
  flags |= 0x1C, draw range DAT_80409A08 16 / 128 in area 3: was a hard-coded 10). World +0x710 (no_pickups) = area
  record +0x32 bit 1 (AreaFlags from AREA_RAW: Pod Race, Gunship, Dogfight) or flags 0x5000: no .cns there.
- Stage 6 part 188, burnout (2026-12-06): stage6.md "part 188". game/burnout: 8010BBD8 (world start) / 8010BC08 (target
  = entry +0x8C..+0x94) / 8010B464 (cut flag 0x800 values, snap on DAT_8040B0AC, ease 0.5/s) / 8010BC24 -> 800282E4 =
  blr; every entry (1, 0, 0): dead. DAT_8040B0AC = minicut.cpp's ended flag (MinicutEndedActive).
- Stage 6 part 189, clocks (2026-12-06): stage6.md "part 189". 800B9928 = ClockSet (time, prev, fmod 1, frames), 800B3980's
  step = ClockTick (level.hpp GameClock). g_world_clock 803EAB60 (world start; no reader), g_area_clock 803EAB70 (area
  change; status start copies it). Pause clock 803E0108 not ported.
- Stage 6 part 190, fade specials (2026-12-06): stage6.md "part 190". game/fade_specials: 802DA1F8[8] cleared at world start,
  hidden by 800CC500, drawn by 800CBD6C (alpha by eye distance 0.5 (Retake_F 1.0) .. 2.0; Retake_F rays wait for platform
  records' 0x101). Retake_F start 800BD7BC ported; Map_E fade_window1..3; Kamino_C's 800BEE34 not ported.
- Stage 6 part 191, world-start menu (2026-12-06): stage6.md "part 191". 800CB8F0's 80075D00: 0x1B status, 0x1A credits
  (+ 8010C8C8 unported), titles in FrontEndStart, else -1 (no menu); MenuClearTop first; hub area 0x15 clears free play.
- Stage 6 part 192, mode start 800B9E4C (2026-12-06): stage6.md "part 192". After a world start DAT_8040B0C8 = 0 (level end
  timer + shop reopen timer); B128..B140 write-only; 8010BB08 frees the blade trails (8010A318 unported: empty list).
- Stage 6 part 193, mode start 800B44EC (2026-12-06): stage6.md "part 193". In order: clocks (g_creature_clock 803E8420, no
  ticks in flag-1 minicuts, now read by 800E6638 / 800E7684 / 80100378; g_save_icon_clock 803E8650), flag 2 -> no menu,
  placements + 80103D18 + 800ABCC8 + HudReset, kits found 803E03AC, pods 800E82B8 (rate spread STAND-IN), +0xF28 flags;
  800E6338's list (800E6394 / 800E346C) not ported.
- Stage 6 part 194, sound queue (2026-12-06): stage6.md "part 194". game/sfx_queue: 802E18F4[32] cleared by 800E6338, filled
  by 800E6394 from PlaySfx (80134C48, ported), played by 800E346C (delay / count / interval). Only user: Negotiations_A's
  IntruderAlert. x/y/z position copied (the original keeps a stale stack pointer).
- Stage 6 part 195, HUD flyers clear (2026-12-06): stage6.md "part 195". 800D97F8 (mode start, after 800AFF58): the 64
  fly-to records stopped (+0x8B = 0), DAT_80409484 = -1 (HudFlyersClear).
- Stage 6 part 196, anim root offsets (2026-12-06): stage6.md "part 196". 800A2370 (level start): slots 0..30, each
  loaded anim posed at 0 (80019248 + 800AC7AC): root (x, 0, z) -> CharAnim f[10..12] (CharAnimRootOffsets).
- Stage 6 part 197, character config at boot (2026-12-06): stage6.md "part 197". 800CC970 = 80116FEC(1) = CharConfigLoad
  (charstxt.fpk is not on the disc: the per-file branch); the leftover stub marker removed.
- Stage 6 part 198, joint shadow parameters (2026-12-06): stage6.md "part 198". 800ABE30 -> 80027C0C(50, 50, (0, -6.25, 0),
  0x17 << 24) (NuJointShadowSet); r13 globals never written. Their consumer, 80024F68's records (803378CC), not ported.
- Stage 6 part 199, boot setup (2026-12-06): stage6.md "part 199". 8009CC00: argument loop 8011A83C whole (COINTOTAL
  unread, LEVEL, NOSOUND = BootNoSound, unwired; LSW_BOOT_ARGS), cut actors registered at boot, dt by 80027348;
  8009E174 (screen materials) now its own stub.
- Stage 6 part 200, screen materials (2026-12-06): stage6.md "part 200". 8009E174: four materials (screen_mtls.cpp;
  A = the frame texture, id -1). NuMtlCompile now takes ids -1 (flag 8, full-size frame copy 8003708C, asked by
  80037170, taken at the frame end 80036858) and -100 (flag 0x4000). Users / askers not ported.
- Stage 6 part 201, frame end (2026-12-06): stage6.md "part 201". 8009E8B4 (frame_end.cpp): frozen-screen flag
  DAT_80408F20, frame-copy requests, pause music; screen level DAT_8040AF74 -> AF88 (ScreenLevel*). Menu / wipe /
  load inputs constant; DAT_80408F2C's level-end writers not wired; its draws (8009E6FC / E310 / 800B4A88) stubs.
- Stage 6 part 202, letterbox (2026-12-06): stage6.md "part 202". 8011EC88 (letterbox.cpp): cut-scene bars h =
  0xE00 x 0.1 (0.2128 on 0x77 / cut 0x5F) x sin(level), level DAT_8040993C eased by 8011E134 (2 dt); fade materials
  8009D9D8 (AF68 / AF6C / AF70, sort 100). Drawn after the 2D pass (STAND-IN). LSW_TRACE_LETTERBOX.
- Stage 6 part 203, cut stream / slots free (2026-12-06): stage6.md "part 203". 8011EB18 (CutStreamService): a
  streamed cut's block (DAT_804081A8) -> loader thread 8009D160; no cut on the disc is streamed (96/96 [14] = 0):
  never taken. 8011EB70 (MinicutsFree): instances then cuts of world +0x64C's 8 slots, from WorldFree and boot.
- Stage 6 part 204, ConfigureLevel (2026-12-06): stage6.md "part 204". 8010CD84's last two sections (level.cpp):
  settings (first settings_start= block: far / near clip, fog, back colours -> entry +0x48..+0x61; 63/65 configs)
  and equivalentobject groups (world +0x2D0 / +0x2D4; reader 8012A3F4 not ported). LSW_DUMP_CONFIG=<dir>.
- Stage 6 part 205, loading screen (2026-12-06): stage6.md "part 205". 800CA4AC (main.cpp loading_screen): area
  flag 1 -> DAT_8040AFB8 (AreaFlag1; its ~30 readers still take 0); short screen, or the crawl (from the hub, or
  after a chapter's status screen: 25 s / skip 0x4000, 1 s fade; draw 800E2D08 stub). LSW_PREV_LEVEL, LSW_TRACE_LOADING.
- Stage 6 part 206, vehicle areas' flag (2026-12-06): stage6.md "part 206". DAT_8040AFB8 (AreaFlag1) = the vehicle
  areas 3 / 10 / 13 (not a two-player demo); all its port readers wired: creature checks, AI +0x7B0 0x4000000 for the
  dropped second player (its follow 800E7400 now reached: stub), trails only when drawn, force studs by broken bit,
  shakes -0.4, hearts (0xE, odds << 14), bolts, mode flag 0x40. Not: 8013CBAC's vehicle studs, 801040CC / 80104054.
- Stage 6 part 207, partner follow (2026-12-06): stage6.md "part 207". 800E7400 (creature.cpp follow_partner): the
  out-of-play vehicle (AI +0x7B0 0x4000000) eases to its partner player's position at min(1, 8 dt) (others: the two
  players' average), aim 0 + the scroll push, velocity = aim, the partner's facing; track / flying / pod / circle
  movers. LSW_TRACE_FOLLOW. Not yet: callers 800E8910, 800EAD30, 80141E64.
- Stage 6 part 208, on-foot track variant (2026-12-06): stage6.md "part 208". 800E8910 (creature.cpp
  move_track_on_foot) for variant 8 on a sock: stick + camera yaw, turn at info +0x98 x 8, aim by stick speed or push,
  eased at info +0x4C; states 0x29 / 0x2A stop; out of play -> 800E7400. Reached only on the gunships' first frame.
- Stage 6 part 209, sock-frame movers (2026-12-06): stage6.md "part 209". 8009C2A4 (socksys.cpp SockFrame, mode 5:
  the sock rails' Hermite-blended frame), 800EAD30 (creature.cpp move_sock_frame, play type 4: unreached on the disc)
  and 80141E64 (move_dogfight: Dogfight_A's ships, types 0x54 / 0x55; aim x 0.75 in the frame, roll 25 deg at 6).
- Stage 6 part 210, boot logos (2026-12-06): stage6.md "part 210". 8014C20C (main.cpp boot_logos): font, texts, card
  check menu 1018 (cardmenus.cpp: no card / wrong / damaged / no room, Retry / Continue without Saving), the legal
  screen stuff/legal_CUBE_<lang>.gsc (8014BFEC; fade 0.5 s, boot loads 800CA018 at 0.6 s), 1.8 s blank. Headless
  runs skip the screens unless LSW_LOGOS=1; LSW_TRACE_LOGOS.
- Stage 6 part 211, loading fade (2026-12-06): stage6.md "part 211". 8009D5D0 (main.cpp loading_fade): alpha over
  0.3 s, frame camera, 'icons' = 800D6968 by name from things.gsc (801D5AA0; hud.cpp HudIconThings) sliding in; boot
  (18 cleared frames), map loading screen in (800CA4AC) and out (WorldLoad, LoadingIconsOut). Fixed 1018's enter
  (DAT_80408C4C). LSW_TRACE_LOADING, LSW_TRACE_ICONS.
- Stage 6 part 212, start-up table (2026-12-06): stage6.md "part 212". 8015A9C8 (main.cpp StaticInitOnce) runs
  8015A938 once: the function table 8018CB00 last to first (count, or -1 = up to a zero word). On the disc it is
  {-1, 0}: nothing runs (not hardware set-up, not GXInit).
- Stage 6 part 213, chris.c free (2026-12-06): stage6.md "part 213". 80147088 (level.cpp ChrisLevelFree, from
  WorldFree) clears world +0x1984 (level 0x56's 0x63F40-byte block from 80146018) and +0x1988; DAT_80409AF8 /
  +0x1988 have no other writer (always 0). 800B9164's 0x1984 / 0x1988 loads are constants at 801A1984 / 88.
- Stage 6 part 214, free camera switch (2026-12-06): stage6.md "part 214". 800AFEEC (camera.cpp FreeCameraSet):
  record 801D5744 {mode, player 1's +0x90 at +4, pad +0x24}; main (0, 0) after each level, menu 800B14B8 entry
  0x12 cycles 0 -> 1 (803D9A58) -> 2 (803D9AB4); 800AFF3C = FreeCameraMode. Camera mode 8 (800AE9D0..) not ported.
- Stage 6 part 215, vehicle models (2026-12-06): stage6.md "part 215". 800AC248 (level.cpp vehicle_model_load):
  chars\<n>\<n>.gsc + special <n> into world +0x1CC + i x 0xC: mtt 0x80, att 0x100, republicgunship 0x400,
  gunganbongo 0x800, royalnaboostarship 0x2000 (level flags; Gungan_C + cut-scene levels). Drawn by 800AAA2C
  (creature.cpp draw_vehicle_model) for types 0x24 / 0x38 / 0x39, 0x79 / 0x1B / 0x5A. LSW_TRACE_VEHICLES.
- Stage 6 part 216, chris.c level start (2026-12-06): stage6.md "part 216". 80146018 (level.cpp ChrisLevelStart):
  +0x1980 = 1 for levels 0x1B..0x1D (race block +0x198C, 0xB020; 8014FD18 checks it: podrace_block_start) and 0x56
  (Dogfight_A block +0x1984: +0x636D4 0x100, +0x63728 = sock 0 +0x6C / 11 or 1); else 0. LSW_TRACE_CHRIS.
- Stage 6 part 217, vehicle models freed (2026-12-06): stage6.md "part 217". 800AC698 (level.cpp VehicleModelsFree,
  from WorldFree): 8002A3A8 on world +0x1FC .. +0x1CC, word 0 cleared (+8 left; the port drops the whole record).
- Stage 6 part 218, level scene freed (2026-12-06): stage6.md "part 218". 800A1F54 (WorldFree only): 8002A3A8 on
  world +0x1C0, cleared; the port resets w.scene there (before: only in WorldSetLevel's clear).
- Stage 6 part 219, frame timer (2026-12-06): stage6.md "part 219". 8009CFF8 (returns 0) / 8009D238 (empty): main
  loop t0 = 8009CFF8(1) at the frame start, 8009D238(max(0x14, 0xFF - (t1 - t0) wrapped)) at the end (main.cpp FrameTimer).
- Stage 6 part 220, level end flags (2026-12-06): stage6.md "part 220". 8009E620 (main.cpp LevelEndFlags): 0x4000
  level -> non-map next whose area lacks record +0x32 bit 4: F18 / ED4 (no closing frames, snap wipe); else same area
  (or 0x4000) -> F30 -> ED0: the two closing frames are the frozen frame 8009E6FC. LSW_TRACE_LEVEL_END.
- Stage 6 part 221, frozen frame (2026-12-06): stage6.md "part 221". 8009E6FC (screen_mtls.cpp FrozenFrameDraw): level < 1
  -> 80027690 (empty: nothing); else material A (the frame copy) on a 640 x 224 quad, colour 0x80808080. Checked by a
  forced copy; no copy is asked for yet (DAT_80408F2C's 19 writers unported) -> black. LSW_TRACE_FRAME_COPY.
- Stage 6 part 222, menu dim (2026-12-06): stage6.md "part 222". 8009E7DC is NOT the world draw (that is GameDraw
  800A0474): screen_mtls.cpp ScreenDim: black at alpha 32 x v (v before the step) over the screen, material C; v (DAT_8040A63C)
  steps 2 x dt toward 1 with a menu (DAT_8040912C) else 0. No menu ported -> never drawn. ScreenDimFlush after the world. LSW_TRACE_DIM.
- Stage 6 part 223, blank frame (2026-12-06): stage6.md "part 223". 800A0844 draws GameDraw 800A0474 unless frozen (F20)
  or level <= 0 -> 800A02A0 (main.cpp blank_frame: identity camera, clear + fade 800B4A88 stubs); frozen: neither. The port
  skips its world draw then; 800D8038's list part via SceneViewDrawLists. FIX: GameTextMode resets konst alpha (text was
  dimmed by the last list item). Hub door -> chapter menu: 86 blank frames. LSW_TRACE_GAME_DRAW.
- Stage 6 part 224, starfield (2026-12-06): stage6.md "part 224". 800B4A88(a) = the front-end starfield (stuff\starfield.gsc,
  800BA0EC load: specials ball1..4) drawn at alpha a (titles x DAT_8040B0BC); callers frame end, 800A02A0, GameDraw (titles /
  credits / 0x4000: 1.0), loading screen. main.cpp FadeDraw / starfield_load / StarfieldUpdate (800BA1AC; 80029050 stub).
  The chapter menu's blank frames show the stars. LSW_TRACE_STARFIELD.
- Stage 6 part 225, starfield update (2026-12-06): stage6.md "part 225". 800BA1AC = NuGScnUpdate (80029050, already ported)
  x 60, from GameUpdate on map / titles / 0x4000 / credits and the loading screen. starfield.gsc has no animation records
  (8002A5D8 empty): the balls are static in the original too.
- Stage 6 part 226, blowup beacons (2026-12-06): stage6.md "part 226". 801275D4 (force.cpp ForceMinikitBeacons): vehicle
  area + extra DAT_801D59D6 (0 on the disc) + clock blink: a "#" flyer (8013F050) 0.6 above each unbroken minikit blowup
  (world +0x5D4). Only PodRace_A / B have them; checked with the extra forced.
- Stage 6 part 227, loader thread (2026-12-06): stage6.md "part 227". 8009D23C (game/loader.cpp): the 16-slot job
  queue (records 802D5D94 x 0x418, posts 8009D000 / 8009D0AC / 8009D160, busy count 8009D414) without a thread: a post
  runs its job at once. Boot loads, charstxt and the loading screens' models go through it. LSW_TRACE_LOADER.
- Stage 6 part 228, dynamic light pool (2026-12-06): stage6.md "part 228". 80071E0C (rtl.cpp RtlDynInit, already ported)
  now called where GameMain calls it, after the loader (it ran in the boot loads). 800A0890's pad bytes (+0x6C bit,
  +0x71 / +0x72) have no reader in the game code: left out.
- Stage 6 part 229, game state reset (2026-12-06): stage6.md "part 229". 800B43F0 whole (apisave.cpp GameStateReset):
  episode 1's first chapter record byte 0 = 1, DAT_804093E0 = 0, the ten extras' on bytes (+2) cleared. FIXED:
  LevelMusicReset (800E6320) belongs to the area change 800C9238, not here.
- Stage 6 part 230, NuSoundSetReverb (2026-12-06): stage6.md "part 230". 80045004(0) at each level start is a stub
  in this build: a NuDebugMsg OSReport (80009748, debug console only), returns 1. nusound.cpp; LSW_OSREPORT prints it.
- Stage 6 part 231, render stream buffer (2026-12-06): stage6.md "part 231". nu2/nustream.cpp: 8002CFF8 (two 1 MB
  halves) and 8002CEF4 (used / peak, swap halves, overflow abort) from frame_boundary and the level start. The port's
  draws don't write into it (used 0). LSW_TRACE_NUSTREAM.
- Stage 6 part 232, texture animation switches (2026-12-06): stage6.md "part 232". nu2/nutexanm.cpp: 80015D40 (the
  minicuts' switch word DAT_80408EFC -> on / off edges for the processor 800151CC) and 80015EFC's frame globals, per
  frame (GameUpdate) and at a new mode. The 0SAT animations aren't read yet: the list is empty. LSW_TRACE_TEXANM.
- Stage 6 part 233, 0SAT texture animations (2026-12-06): stage6.md "part 233". 80028444 (nugscn.cpp read_tex_anims):
  0x20-byte records (frames remapped to texture ids, names, material, 80015C88 state), linked, registered (80015DD0 /
  80015E48, 64 nodes). Programs = ats\*.ats assembled at boot (80014EC0, not ported): none found, so 800151CC idles.
  things.gsc: 15 (coin x 12, coin_pause x 3).
- Stage 6 part 234, .ats assembler (2026-12-06): stage6.md "part 234". 80014EC0 (nutexanm.cpp NuTexAnimAssemble) over
  nufpar (lines 80006398, words 800068F4, numbers 80006E1C; 21 commands 801B14E8 -> opcodes 0-0x11), labels per file
  (pcs 80312D50 never reset), fix-up 80014274; 80015BD0 init + 800A1FF0's 23 scripts before things.gsc. All assemble,
  checked by hand; programs found, so 800151CC (the interpreter) is now a stub.
- Stage 6 part 235, texture-animation processor (2026-12-06): stage6.md "part 235". 800151CC (nutexanm.cpp process):
  switch edges -> off / on entries, wait by the step 0x44, opcodes 0-0x11 (frame ops set mtl +0xF4 + 80032AB0 =
  ngc_mtl.cpp NuMtlSetTexture, then wait += rate; repeat n = n + 1 passes, 0xFFFF for ever; xref jumps other
  animations). Coins animate (32 frames, every other step).
- Stage 6 part 236, 2D pass camera restore (2026-12-06): stage6.md "part 236". 800D8038's end = camera record
  803E0118 +0x40 -> DAT_8040AF5C + 80023D5C (camera.cpp GameCameraRestoreFrame). Far cut DAT_80407C5C is a global
  (0.1 at start; 800AD4C4 sets entry +0x7C first thing every frame): GameCameraApply(cam) reads it (was an argument).
- Stage 6 part 237, nurndr begin (2026-12-06): stage6.md "part 237". 800274BC / twin 80027510 (nu2/nurndr.cpp
  NuRndrBegin): clear flags DAT_8040A33C = 0, deformer pools reset (blocks 0xF00 B 80027378, words 0x800 80027D54:
  its check reads the block count, kept), 8021A7A4 x 0x400 cleared (no reader). Called at every frame kind + debris pass 2.
- Stage 6 part 238, nurndr clear (2026-12-06): stage6.md "part 238". 8002765C (NuRndrClear) stores flags
  DAT_8040A33C / colour DAT_8040A340 (f1 unread; 80027668 = same, never taken: DAT_8040A628/62C unwritten). 0xB00
  blank / logos / loading, 0xE00 main, 0xF00 800A02A0 + level draw 800A0474 (its own begin, now placed), 0x300 frame end.
- Stage 6 part 239, nurndr end (2026-12-06): stage6.md "part 239". 80027564 / twin 800275E0 (NuRndrEnd): flush 80010C30,
  frame record {clear flags, colour, layer, post DAT_80407DD8} at DAT_80407DE4 (16, no bound test); swap 80025A70 walks them
  (clear 800365E8, layer 80012980, post 8002E4D8). Port files records in the original's order (layer -1 where the scene view
  flushes; debris files its own); 800A0474's begin/clear moved into level_draw, main's 0xE00 after it. LSW_TRACE_NURNDR.
- Stage 6 part 240, 2D mode (2026-12-06): stage6.md "part 240". 8007BF24 = GameTextMode (QFont mode 3, current font
  DAT_80407EC8 via 8002CB8C (a store), space width 12 via 800203A4); the main frame's call placed after the level draw.
- Stage 6 part 241, empty scene hook (2026-12-06): stage6.md "part 241". 800BA740 is empty (LevelSceneLoaded); the
  level load stores its r3 (= the scene, +0x1C0) at world +0x1E14, which nothing reads (displacement scan: one store).
- Stage 6 part 242, controller removed (2026-12-06): stage6.md "part 242". 800A1B50 = GamePadRemoved (read byte +0x24,
  Nu pad +0x6C bit 0x20000000 clear, no attract demo, menu not 1 / 0x1A). The bit is set by 80038628 and never cleared:
  always false. NuPad::flags; the 2D pass and HUD prompt call it.
- Stage 6 part 243, AI reset (2026-12-06): stage6.md "part 243". 800A3650 whole = CreatureAIReset (was ai_link_flags):
  +0x44C, path sets +0x348 (CharScriptIndex; free play all), +0xF24 &E87FFFFC|60000000 (defensive bit), awareness, +0x20C
  0x40000000 (entry 0x8000, not a player), 800ABB94 route reset + 8008A04C. Players at mode start too. 9/66 runs change.
- Stage 6 part 244, players' spawn (2026-12-06): stage6.md "part 244". 800A489C whole: carried-pair list check, 8040AFBC hit
  points, awareness clear, tail: AI +0x81C = world +0x5CC / +0x5D0 (Force timer tables, 801271A0; were ASSUMED per creature;
  swapped by 800EC68C), 800AB428. Carried pair (DAT_80409014, 800A45BC) not ported: stub_hit, unreached.
- Stage 6 part 245, AddCreature whole (2026-12-06): stage6.md "part 245". 800A55D4 in the original order: 800A30A8 (ai_record_reset,
  its 800A2F94 draws a GameRand), +0x9C / +0xA8 / +0x90 / +0x1C4 = start, +0x1038 0.5, first anim falls back to 1, type 0x75's
  800A2D48 random looks (also at a switch to 0x75), type 0x43's bit. 8/66 runs shift (the random sequence).
- Stage 6 part 246, game update (2026-12-06): stage6.md "part 246". 8009FB78 in the original call order; numtl_80024BB8
  (material scroll) moved here from the scene view, 800B594C clear colours DAT_8040A628 (were thought unwritten), 8009FAD8,
  sparks countdown after the parts. Named stubs: 800434C8, 80043128, 80109720, 800CC0F8, wipe 8009DC18 / 8009DAE8.
- Stage 6 part 247, screen wipe (2026-12-06): stage6.md "part 247". DAT_80408F00.. real in frame_end.cpp: start 8009DAE8,
  clock 8009DC18, mode start, bars 8009DCE8, frozen-frame slide 8009E310; the level loop waits for value 1 + hold. Writers
  (minicut wipe_out / snap_out, chapter / free-play menus, 800C9238) and ~30 readers (all compare with -0.1) wired.
- Stage 6 part 248, pause menu (2026-12-06): stage6.md "part 248". DAT_8040912C real (gamemenu.cpp PauseActive, opener
  DAT_80408F98): Start opens 8009EC80 / closes 800A1C18 (+ OptionsApply), menu 2 (800B2588 / 800B2414), 8009FB78's paused
  branch (play_update skipped, clocks stopped), music 8006E11C / E184 / E00C / E094, 80078F68. LSW_TRACE_PAUSE.
- Stage 6 part 249, pause quit (2026-12-06): stage6.md "part 249". Menu 6 (800B3414 -> 800B26BC / 800B1318): Yes quits
  to the map (titles from area 0x15) with DAT_804090E0 real (main.cpp g_restart: both worlds emptied, 800C910C(area, 1)
  restores the area's progress from 800C9238's snapshot 803EA890); with both players in, the opener drops out.
- Stage 6 part 250, extras menu (2026-12-06): stage6.md "part 250". Menu 5 (800B0C70 / 800B0B64): the ten extras' on bytes
  (801D5994 + k x 16 +2; shop.cpp ExtraOn / ExtraOwned) toggled when owned (803E0498), one blaster at a time. Readers real:
  invincibility (800D407C / 800D4810 / 800D5378 / 800B87BC), silhouettes (8013FBB4 RtlLightsBlack), purple (type 0x23's
  saber light, 0xF2 Force specials), the rotated blaster 8000E318. LSW_EXTRAS_OWNED=<mask>.
- Stage 6 part 251, blade trails (2026-12-06): stage6.md "part 251". game/trails.cpp: pools 8010B140 (32 trails, 128
  points), add 8010A318 (Bezier between swing samples, n by dt), age 8010AB90, draw 8010ACC0 (strip, alpha by timer),
  clear 8010BB08. 800F13BC calls it per blade (colour = type info +0xC5, Purple / jedi rows, none with tea cups / brushes,
  mirror copy in material 1); Creature +0x658 slots. LSW_TRACE_TRAILS.
- Stage 6 part 252, hurting particles (2026-12-06): stage6.md "part 252". 80109720 (main.cpp PlayersDebrisHits): particles
  near the eye gathered (80063A58: trail spheres 80063834, rings 800634E8; debris.cpp DebrisHazards*), each player alive and
  hittable takes 800D407C(0, p, 1) per kind holding it. Only Maul_F's MAUL_STEAM (bent pipes) has trail points; no rings.
  LSW_TRACE_HAZARDS, LSW_HAZARD_TEST=<effect>[:calls].
- Stage 6 part 253, players' object tables (2026-12-06): stage6.md "part 253". 800434C8 / 80043128 (players' centres) and
  their draws 80043D8C / 80043328 work on two library tables (80348080 bending groups, 80347074 terrain-object groups)
  that nothing fills (only cleared by 80043F1C / 80043050; no other address formed): game/sway.cpp SwayReset / SwayUpdate /
  SwayDraw advance the counters and scan empty tables.
- Stage 6 part 254, next level loaded ahead (2026-12-06): stage6.md "part 254". 800CC0F8 (main.cpp preload_update): the
  picked level (DAT_804093B8) of the same area loaded into the other world by 8009CF30 (load_job, in the posting frame);
  NewLevel skips its load when DAT_804093BC; level end keeps it unless titles / status / restart / new area / thread off.
  Force's world switch now carries groups / areas / saved state / default sounds. LSW_TRACE_PRELOAD.
- Stage 6 part 255, a world's level set (2026-12-06): stage6.md "part 255". 800CAC5C (level.cpp WorldSetLevel) now keeps
  the area record fields (+0x1AC record, +0x1A0 / +0x1A4 its +0x3B / +0x3C, +0x1B0 801DC9C4 + x x 0x10) and the level state
  index (+0x1B4: entry +0x45, -1 or > 0x11 none), and on a restart frees the other world when it holds the same level.
- Stage 6 part 256, other_level= (2026-12-06): stage6.md "part 256". 8010CCA0 (level.cpp other_level): a quoted level name
  after the keyword (letters / digits / _) looked up among the 0x7F names (case folded) -> the entry's +0x46, the level
  loaded ahead. 19 levels now preload the level their config names. LSW_TRACE_LEVEL_KEYS.
- Stage 6 part 257, use_fog (2026-12-06): stage6.md "part 257". 8011AFCC sets entry +0x04 0x40000; 800A039C (main.cpp
  level_fog) -> 8002823C -> render state fog (8002DCF8 / 8002DD28) -> 0xA6 commands (NuFogRecord) -> 80033E9C stores it.
  NOTHING applies it to GX in this build (no reader of DAT_8040A3B0): the GameCube draws no fog. LSW_TRACE_FOG.
- Stage 6 part 258, .chg texture animations (2026-12-06): stage6.md "part 258". 8002A948 reads [0x22] / [0x23] (0SAT
  records with file offsets, 0-based frames) -> 80015C88 + 80015DD0. Pods' engines, QuiDie. LSW_TRACE_TEXANM.
- Stage 6 part 259, metal (2026-12-06): stage6.md "part 259". 8011ADCC sets entry +0x04 0x20000, read by the ported
  footsteps 800E36B4 / landings 800E6208 (FS_*M sounds). Negotiations_A walks on FS_JWalkM (LSW_STICK_TEST).
- Stage 6 part 260, cut locators (2026-12-06): stage6.md "part 260". 8003D378 gives the name records ids (kind 1 debris
  800633A4, kind 2 the 8003F018 table: blaster, kind 4 never set); 8003D230 the instance's 8-byte records (+0xA8).
  87 / 94 resolve. The locator updates / draws are still stubs. LSW_TRACE_CUT_LOCATORS.
- Stage 6 part 261, cut locator draw (2026-12-06): stage6.md "part 261". 8003F97C -> 8003F4DC -> debris locator 8003D654
  (on / rate from node 0's curves 7 / 6, matrix 8003CEE0, direction 8003D4F0, burst 80063E14 or 800641F8). Cut effects
  (PODDUST, GUNFLAK, EXPLODE, TREEFALL) now emit. Blaster 8011EDD8 / ANI4 still counted.
- Stage 6 part 262, cut locator reset / play / evaluation (2026-12-06): stage6.md "part 262". 8003F940 / 8003F904 zero
  each record's clock; 8003FA64 calls kind-2 types' reset (none for blaster: nothing).
- Stage 6 part 263, burnout keywords (2026-12-06): stage6.md "part 263". 8011ADF4 / AE5C / AEC4: entry +0x8C / 90 / 94
  = |value| and every camera sock record +0xF0 / F4 / F8 (SocksSetBurnout); no visible effect (setter 800282E4 = blr).
- Stage 6 part 264, BeenAlerted (2026-12-06): stage6.md "part 264". Script condition 80136678 = 1 while the record's
  creature has +0xEFC (the player who hit something near it, aiaware.cpp), else 0.
- Stage 6 part 265, PlayerRange / NearestPlayerRange (2026-12-06): stage6.md "part 265". 80083D30 = distance from player 1
  to the creature, 80083D90 = nearer of both players (FLT_MAX without). The 0 stand-in had made range tests hold at
  once (Maul fled on Maul_D's first frame). LSW_TRACE_COND=<word>.
- Stage 6 part 266, skinned s16 + 0x20000 (2026-12-06): stage6.md "part 266". 8002F744 = 8002F220's positions; its
  skinned normals are computed but the copy keeps the source normals (machine code), so the s16 path is all of it.
- Stage 6 part 267, bolts at a blocker (2026-12-06): stage6.md "part 267". 800BA480 = nearest active bolt within half a
  second whose line passes within the creature's box (800D02E4, also PartPick's velocity mode). LSW_BOLT_TEST=1.
- Stage 6 part 268, pad rumble record (2026-12-06): stage6.md "part 268". 800ABD50 (minicut, and 800D197C) ages the pad
  record's +0x40 rumble record (800ABF7C); only ever cleared (800A30A8 / 800ABF60), so always 0. GamePadRumbleAge.
- Stage 6 part 269, BeenToLevel (2026-12-06): stage6.md "part 269". Parse 80137270 = the named level's position in the
  area's list; 80137318 = that level state record's visited bit (+0x1D0 bit 31, LevelStateVisited).
- Stage 6 part 270, CategoryIs (2026-12-06): stage6.md "part 270". Parse 80135CBC = category index (801D63C4: Jedi ..
  Protocol); 80135D2C = 800CC284 (char flags hold 801D63A4[i], Jedi masks not for type 0x4A): CreatureCategory.
- Stage 6 part 271, IAm (2026-12-06): stage6.md "part 271". 80135C44 = the record's creature is the one named at link
  (8012D23C, p_creature) or its character entry's name (+0x0C) is the argument.
- Stage 6 part 272, block part (2026-12-06): stage6.md "part 272". 800F08B0's last block target: a player with block
  anims gets +0x644 = 800B99D0(max radius, 0.0 = velocity mode, centre +0x90, 0x800A) = PartPick (RayPointNear).
- Stage 6 part 273, SetFormationCommander (2026-12-06): stage6.md "part 273". 80139B98: a group's last member (one
  column, or count % cols == 1) gets +0x440 |= 0x40 (read by 8008BF14) and becomes 0x3F (from 2 / 0x40 / 0x41) or 0x67
  (from 0x65) via 800A41D8, hit points from the new info +0xC2.
- Stage 6 part 274, box size (2026-12-06): stage6.md "part 274". 800D4CD0 = +0x1EC / +0x1F0 (box_r / box_h): the
  cylinder, or info +0x6C both ways with a deka shield up (placed, posed, shield locator); 4 call sites + 800D197C.
  Every original reader of +0x1EC / +0x1F0 checked and switched (the port had read +0xBC / +0xC0).
- Stage 6 part 275, formation move (2026-12-06): stage6.md "part 275". FormationMove 80139B70 sets group 0x10000000;
  8008F45C then walks the rows (8008CDE8 with 8008C768 follow / 8008C13C wander: path cursors, corner turns about
  a pivot, turn-about at dead ends) and places each member (8008BF14). Leader goal ref (+0xCC) not ported.
- Stage 6 part 276, on-foot turn targets (2026-12-06): stage6.md "part 276". 800E8B1C's yaw switch whole: kept states,
  target / away (0x13) / +0x790 (9), block 0xD and dodge 0x1C threats (bolt, creature, part), default = pad target
  (+0x54) else the stick (not 0x17 unless type 0xF). The lunge now checks its target is alive.
- Stage 6 part 277, OverrideAnimation (2026-12-06): stage6.md "part 277". 80082C18 sets creature +0x342 / +0x344
  (from= anim by name via 800952FC, from=All = 0x60, to=; else ctx +0x40 = argument 0's value); 800A76AC swaps the
  wanted anim (+0x4E) after the anim callback.
- Stage 6 part 278, RigidAnimFrame (2026-12-06): stage6.md "part 278". Condition 801374D8 / parse 80137488: the
  world scene special's animation record (8001384C) time (+0x4C); 1.0 without one.
- Stage 6 part 279, cam_tilt= (2026-12-06): stage6.md "part 279". 8011AF2C sets entry +0x98; 800AD4C4 rolls the
  camera by -(players' AI +0x7AA leans) x tilt (/ count), eased at 1.0 x DAT_8040908C; no tilt = roll 0 at once.
- Stage 6 part 280, Yoda's saucer (2026-12-06): stage6.md "part 280". 800AA4A8's type 0xF part: the Saucer model
  (type 0x49) posed with Yoda's anim state in anims 0x11 / 0x4E / 0x5D / 0x4F / 0x29 at AI +0x150 (kept while 0x4F
  plays), mirrored at AI +0x190 (800A8DAC with no creature).
- Stage 6 part 281, cut morph weights (2026-12-06): stage6.md "part 281". 80019634 / 800197B8: per drawn layer a
  deformer block (80027378, weights at +0x18) of the .cbs anim's curves (layer x count + c; constant or 80016E28),
  blended b x blend + a x (1 - blend); passed to 80024F68 (draw and reflection). Next stub: 800303D8 skinned copy.
- Stage 6 part 282, morphed skin source (2026-12-06): stage6.md "part 282". 8002BB60 with weights and > 1 position
  arrays skins a one-array copy: 800303D8 floats (base + target x weight) / 80030210 s16 (w x 2047, >> 11).
- Stage 6 part 283, opponent ranges (2026-12-06): stage6.md "part 283". OpponentRange 80084600 = record +0x68
  (creature +0x308) while +0x64 is set, NearestOpponentRange 80084628 = +0x58 / +0x54, else 3.4e38.
- Stage 6 part 284, instance copy / water (2026-12-06): stage6.md "part 284". 8002B978: > 1 position arrays = blend
  by DAT_803403E4 (never written: array 0); water (0x8000) = y + 8003083C's 32 waves (reseeds 8000C038 with 0x11;
  material +0xDC speed / +0xE8 height) by the vertex byte at +0x3C; clock 80030A0C / A20 += 0.1 x dt x 60.
- Stage 6 part 285, SetTaggable (2026-12-06): stage6.md "part 285". 8013BA2C: +0xF24 bit 3 (untaggable) = an
  argument "FALSE" (character= / tag_to= names); a player made untaggable hands its role over first (800EC9B8 ->
  800EC68C; none = stays taggable), then 800ABCC8.
- Stage 6 part 286, NumBaddies (2026-12-06): stage6.md "part 286". 801370AC = creatures in use with +0x208 bit 1
  (dead too) + live parts with stop 800D5488 (crates, from 800D07B0: not ported) holding a baddy.
- Stage 6 part 287, door-trigger players (2026-12-06): stage6.md "part 287". 80136DA8 / 80136E04: the door-trigger
  record by door name (80109128); 1 when a trigger obstacle's +0xA0 opener is player 1 (either: or player 2).
- Stage 6 part 288, DoorOpen / ObstacleFinished (2026-12-06): stage6.md "part 288". 801358A8 = obstacle +0x18 0x80;
  801358F8 = gadget +0x23, else +0x1F or +0x18 0x1000.
- Stage 6 part 289, GotBlaster (2026-12-06): stage6.md "part 289". 80135754 = the creature's character entry +4
  flag 0x80 (blaster users now reach FaceOpponent 80080B50).
- Stage 6 part 290, CameraCut (2026-12-06): stage6.md "part 290". 80134EA8 + 800B01C4 = the scripted camera, mode 2
  in 800AD4C4 (window, blends, follow, cut flag), letterbox borders in 8011E134 (modes 5 and 2).
- Stage 6 part 291, SetDoomedEscapeLocator (2026-12-06): stage6.md "part 291". 8012EE28 = creature +0xF38 escape
  locator; 800A76AC's hazard test ported (escape = big jump; going down in it still a stub, 800A88E8).
- Stage 6 part 292, .gra / .obj (2026-12-06): stage6.md "part 292". Level keywords: entry +0x04 |= 0x10000 (no
  reader in this build) / 0x8000 (800A0474 loads <level>.obj; unused by the levels).
- Stage 6 part 293, reflect_range= (2026-12-06): stage6.md "part 293". Level keyword: entry +0x88 = max(value, 0),
  the reflection distance 800A53DC tests (default 10; 15 / 25 on four levels).
- Stage 6 part 294, joint shadows (2026-12-06): stage6.md "part 294". NuHGobjDraw's shadow records 803378CC (model +0x81
  off), volumes 8002303C, clip/draw 8002DE44 (dst-alpha count, AND 0x40, x (1 - a)) after the post record (80027C00).
  STAND-INS: no logic AND / RGB8 frame in aurora (RGBA6 pass, doublings, alpha back to 0xFF). LSW_NO_JOINT_SHADOWS.
- Stage 6 part 295, PrefersPlayers (2026-12-06): stage6.md "part 295". AI word 8013B734: +0xF28 0x40000000 (FALSE clears),
  read by 80127FF8's target choice (a player over a creature).
- Stage 6 part 296, OnObject words (2026-12-06): stage6.md "part 296". 801368F4 / 80136710 / 801367D8: a special's terrain
  platform (800135B0 -> 8005A5F8); creature grounded (+0x285 / +0x286), on it (+0x282), platform Y <= its Y. LSW_ON_OBJECT_TEST.
- Stage 6 part 297, UsingForce words (2026-12-06): stage6.md "part 297". 80135AB8 / 80136240 / 8012D420: Force target (AI
  +0x620) with flag 0x1000, and the named record or its group's member (force.cpp ForceRecordIn). LSW_USING_FORCE_TEST.
- Stage 6 part 298, GadgetActive (2026-12-06): stage6.md "part 298". 80135A08: the named obstacle (80108E6C) is a gadget
  (+0x22 2) started (+0x23, 80107A6C). LSW_GADGET_TEST=<n> starts it.
- Stage 6 part 299, CreateCreatures (2026-12-06): stage6.md "part 299". 801311F4: types / locators / group sizes, groups
  8008F180 + 8012C1C8's formation place (800868B4, now ported). Crate drop 800D07B0 not ported. LSW_TRACE_CREATE.
- Stage 6 part 300, fog=new (2026-12-06): stage6.md "part 300". 8011A9FC clears level entry +0x04 bit 0x10 (fog=old
  8011AA1C sets it); no code reads the bit (DOL scan). Pod races only. LSW_TRACE_LEVEL_KEYS.
- Stage 6 part 301, Kaminoan anim callback (2026-12-07): stage6.md "part 301". 801048FC (Kamino / LamaSu / TaunWe):
  state 0x19 +0x7A6, else idle 1, fall 6 by state flag 8, walk / run by 800F8414(c, 0, 0); 800A5C64. LSW_TRACE_KAMINOAN.
- Stage 6 part 302, Geonosian anim callback (2026-12-07): stage6.md "part 302". 80101D10 (0xA6): 0x19 / 0x20, 800FC4F4,
  0x17 0x4E, fall 6, 800FB26C, 0xB +0x79C, 0x14 0x2E, +0x7CB 0x29 / 0x11, walk 0; 800F8618, 800A5C64, fall timer. LSW_TRACE_GEONOSIAN.
- Stage 6 part 303, Geonosian control callback (2026-12-07): stage6.md "part 303". 80101B58: weapon out, hover 0.25 by +0x7CB,
  timers, push-back, tube, hover jump 800EF000, 800F99D4(.., 0, 1, 0), Force use, landing, GeonWingsLp. Factory AIs fire.
- Stage 6 part 304, Kaminoan control callback (2026-12-07): stage6.md "part 304". 801013FC: the shared steps only (gravity
  0 / 8, timers, push-back, tube) + a player's Force use 800F3A84; no buttons, landing or joint turns.
- Stage 6 part 305, pod anim callback + second anim set (2026-12-07): stage6.md "part 305". 80100910: idle 1; player pods'
  clock (80409770) wraps at DAT_8040975C (area 3: type 0x22's anim 1 length, after the model load), lean 0x5E / 0x2A by
  |stick| (80409768) via +0x52 / +0x54: 80093654's and 800944CC's second-set paths ported. LSW_TRACE_POD_ANIM.
- Stage 6 part 306, generic anim callback AI states (2026-12-07): stage6.md "part 306". 800FC98C whole: 0x17 0x4E, 0xB /
  0x18 +0x79C, 8 0x13, 7 0x12, 0x14 0x2E, else walk / run or 0x1C. LSW_TRACE_GENERIC_STATES.
- Stage 6 part 307, cut character locators (2026-12-07): stage6.md "part 307". 8003F4DC by name kind: 1 debris
  (8003D654), 2 blaster 8011EDD8 (stub); at joint x matrix (0xFF: matrix). Dogfight thrusters. LSW_TRACE_CUT_ACTORS.
- Stage 6 part 308, pod race render plane (2026-12-07): stage6.md "part 308". 80024D58 NuMtlSetCurrentRenderPlane:
  10 around area 3's model load; scenes' sort keys + plane x 0x20000 (80010EF8). LSW_TRACE_RENDER_PLANE.
- Stage 6 part 309, IgnoreShoveSystem (2026-12-07): stage6.md "part 309". 8013A3F8 = +0xF28 0x10000000 (FALSE
  clears), read only by the pushers 801031E0 (PushersApply skips the creature).
- Stage 6 part 310, SetDefaultMovementRange (2026-12-07): stage6.md "part 310". 8013A264 sets DAT_8040900C (was
  taken as 0; Bonus_A / Factory_F 4.0), CreatureAIReset's leash +0x448; 0 at NewMode. LSW_TRACE_MOVE_RANGE.
- Stage 6 part 311, SetMaxMovementRange (2026-12-07): stage6.md "part 311". 80132E78: +0x448 range, +0x440 mode
  bits 3-4 (Locator 2; All_Non_Party always 1). Bonus_A / Factory_F now reach the leash 8008794C (stub).
- Stage 6 part 312, AI leash (2026-12-07): stage6.md "part 312". 8008794C's end: past +0x448 the destination
  away is dropped (to +0.5), farther = back to the origin (bit 4). LSW_TRACE_LEASH, LSW_LEASH_TEST.
- Stage 6 part 313, SetDontMove (2026-12-07): stage6.md "part 313". 801389F0 = +0xF28 0x1000000 (character=;
  FALSE only as the first argument: the original tests *param_4). LSW_TRACE_DONT_MOVE.
- Stage 6 part 314, CutSceneStarted (2026-12-07): stage6.md "part 314". 80137518 / parse 801374F4: minicut by
  name (8011E9F8), 1.0 when 803EACC4[i] (played in this area). LSW_TRACE_CUTSCENE_STARTED.
- Stage 6 part 315, StuckTime (2026-12-07): stage6.md "part 315". 80136D58 = the record's creature's +0x1E8 (time
  pushing at a wall, 800A76AC), else 0. LSW_TRACE_STUCK_TIME.
- Stage 6 part 316, OnGround (2026-12-07): stage6.md "part 316". 80136634 = 1.0 when +0x285 or +0x286 (word
  +0x284 & 0xFFFF00). Retake_G then reaches PlayerCategoryIs 80135D88. LSW_TRACE_ON_GROUND.
- Stage 6 part 317, PlayerCategoryIs (2026-12-07): stage6.md "part 317". 80135D88 = CategoryIs (800CC284) on
  player 1 (DAT_80409004), same parse 80135CBC. Retake_E / G: Jedi = 1. LSW_TRACE_PLAYER_CATEGORY.
- Stage 6 part 318, IsAlive (2026-12-07): stage6.md "part 318". 8013642C: named creature placed and +0x28F 0 (a
  group: any member). Was 0: Retake_G's doors / Rescue_A's fight now differ. LSW_TRACE_IS_ALIVE.
- Stage 6 part 319, CanFightLikeAJedi (2026-12-07): stage6.md "part 319". 80135ED0 = 8012CCCC: Jedi (800CC284)
  or type 0x4A / 0x71. LSW_TRACE_FIGHT_LIKE_JEDI.
- Stage 6 part 320, IAmA (2026-12-07): stage6.md "part 320". 80135E8C / parse 80135E18: character file name ->
  type (table 801D2DD0 +0x0C); 1.0 when the creature's +0x1074 matches. LSW_TRACE_I_AM_A.
- Stage 6 part 321, DoorOpenedByPlayer (2026-12-07): stage6.md "part 321". 80135848 / parse 801357F8 (obstacle):
  1.0 when open (+0x18 0x1000) and opened this frame (+0xA0) by player 1. LSW_TRACE_DOOR_OPENED_BY_PLAYER.
- Stage 6 part 322, SetSide type= (2026-12-07): stage6.md "part 322". 8012DC18: up to 10 types (8012CD50 / 8012CE4C);
  every AI creature in use of those types gets the side, +0xF00 / +0xEFC / +0x304 = 0. LSW_TRACE_SET_SIDE.
- Stage 6 part 323, flat_terrain (2026-12-07): stage6.md "part 323". 8011ADE0: entry +0x04 |= 0x200; 800A76AC then
  skips the terrain sweep (also AI link walkers / +0x20C 0x18000000): move, floor query, ground bits. LSW_TRACE_FLAT_TERRAIN.
- Stage 6 part 324, JumboHomingDroid anims (2026-12-07): stage6.md "part 324". 80104D38: state 0x19 +0x7A6, else
  idle 1 / walk 0 by the pad, then 800F8618 (the walker's 80104DA4 without state 0xB). LSW_TRACE_JUMBO_ANIM.
- Stage 6 part 325, HailFireDroid anims (2026-12-07): stage6.md "part 325". 80104A58 = 80104D38's code (type 0x4F);
  its slot has no idle 1, so standing it plays nothing, as asked.
- Stage 6 part 326, RepublicGunship anims (2026-12-07): stage6.md "part 326". 801048A8: idle 1, state 0x29 -> 0x30,
  0x2A -> 0x31, then 800A5C64. LSW_TRACE_GUNSHIP_ANIM.
- Stage 6 part 327, RepublicGunship control (2026-12-07): stage6.md "part 327". 80100FCC: hover 2.0 / 1.25 (+-0.8 with
  two players), timers, fire button (kind-1 bolts every 0.3 s), engine loop pitch. Pod/gunship pitch starts at 1.0 (fixed).
- Stage 6 part 328, droid guns (2026-12-07): stage6.md "part 328". 80102400 (JumboHomingDroid) = 80102258 (HailFire):
  weapon out, gravity 0, fire button (kind-1 bolts every 0.2 s), state 0x19 timer, Force use. LSW_TRACE_DROID_GUN.
- Stage 6 part 329, Jango's rocket (2026-12-07): stage6.md "part 329". 800FA720: AI-only Y action (anim 3 / 0x5C, JgRocket at
  event 0); Y comes only from script PressTagButton (unbound, unused in the sweep). LSW_JANGO_ROCKET_TEST.
- Stage 6 part 330, camera mode 0 (2026-12-07): stage6.md "part 330". 800AD4C4's mode 0 = the switch's defaults: eye at start
  position 0, target the player's point or the origin. credits / status now use it (status's 2 instances out of view).
- Stage 6 part 331, PlayerToLocator (2026-12-07): stage6.md "part 331". 80084A08: player 1's distance to the named locator
  (else the record's), FLT_MAX without. LSW_TRACE_PLAYER_TO_LOCATOR.
- Stage 6 part 332, BaddyInTriggerArea (2026-12-07): stage6.md "part 332". 800843B0: the area's +0x2A bit 4 (a baddie inside,
  80129F6C). LSW_TRACE_BADDY_IN_AREA.
- Stage 6 part 333, CurrentLocatorIs (2026-12-07): stage6.md "part 333". 80083C38: the record's locator (+0xFC) is the
  named one. LSW_TRACE_CURRENT_LOCATOR.
- Stage 6 part 334, FaceOpponent (2026-12-07): stage6.md "part 334". 80080B50: face point = the opponent (or beside it by
  faceoffset=) for mintime / maxtime / a time (0.01 default). Opponent +4 test ASSUMED true. LSW_TRACE_FACE_OPPONENT.
- Stage 6 part 335, decal grow-in (2026-12-07): stage6.md "part 335". 80013454 = NuSpecialSetMatrix; ForceUpdate's types
  0x19 / 0x1A: a broken record's decal = base matrix x (1 - 10 timer), 0.1 s, translation kept. LSW_TRACE_DECAL_GROW.
- Stage 6 part 336, Dogfight_A 2D callback (2026-12-07): stage6.md "part 336". 80146F1C (entry 801DA150 +0x2C) is an
  empty function (a lone blr): answered as done in LevelCallbacksRun.
- Stage 6 part 337, Dogfight_A reset (2026-12-07): stage6.md "part 337". 80146EF4 -> 801451A4 (level.cpp ChrisReset; +
  80143468, 801433C0). The 0x63F40 block is kept as bytes (ChrisBlock f() / u() at original offsets). No reader yet.
- Stage 6 part 338, Dogfight_A start (2026-12-07): stage6.md "part 338". 80146D5C = reset + the .FSP splines (80142BA8,
  shared fsp_read) into block +0x34D0 (0x100 x 0x530): 170 splines. level_cbs.cpp dogfight_start. No reader yet.
- Stage 6 part 339, Dogfight_A music start (2026-12-07): stage6.md "part 339". 80146CA4 (by sock times: 133.1 / 59.45 / 0)
  and 80146C74 (block +0x6371C) = MusicSetStart; the stream ignores the value. LSW_TRACE_DOGFIGHT_MUSIC.
- Stage 6 part 340, CanAttack (2026-12-07): stage6.md "part 340". 8013BC84: creature (or character=) +0xF24 |= 0x800000,
  FALSE ignored; no reader of the bit in the DOL. LSW_TRACE_CAN_ATTACK.
- Stage 6 part 341, CannotDropIn (2026-12-07): stage6.md "part 341". 8013BB74: +0xF24 bit 4 = an argument FALSE (as
  SetTaggable); read by the drop-in / rejoin tests (f24 & 0xC). LSW_TRACE_CANNOT_DROP_IN.
- Stage 6 part 342, SetObstacleChainPhase (2026-12-07): stage6.md "part 342". 8013B0BC: the named obstacle's chain set to
  link phase - 1 (80105500). Kamino_F: landing2 -> walkway shown. LSW_TRACE_SET_CHAIN_PHASE.
- Stage 6 part 343, AnimTimeRandom (2026-12-07): stage6.md "part 343". 8013AD20 -> 800955A8 (anim time = 1 + rand x
  (length - 1)), now also at the spawns 800A3224 / 800A4E68 (one random draw each). LSW_TRACE_ANIM_TIME_RANDOM.
- Stage 6 part 344, PlayCutScene (2026-12-07): stage6.md "part 344". 8013A934: name=<cut> -> 8011E9F8 -> 8011E9C4 (minicut
  asked for). Dooku_C: minicut 61 plays. LSW_TRACE_PLAY_CUTSCENE.
- Stage 6 part 345, ApplyGravity (2026-12-07): stage6.md "part 345". 8013A35C: +0xF28 0x20000000 (no gravity) cleared,
  set by FALSE. Temple_B: creatures 2-4 off. LSW_TRACE_APPLY_GRAVITY.
- Stage 6 part 346, UseWeapon (2026-12-07): stage6.md "part 346". 801395E4: +0xF28 |= 0x80000000 (the AI pad draws the
  weapon, fires once, clears it). LSW_TRACE_USE_WEAPON.
- Stage 6 part 347, PressSpecialButton (2026-12-07): stage6.md "part 347". 8013950C: the AI pad's pressed |= 0x80
  (special / use). Kashyyyk_C: creatures 3, 4. LSW_TRACE_PRESS_SPECIAL.
- Stage 6 part 348, DontSetStoppedFlag (2026-12-07): stage6.md "part 348". 80138BB0: +0xF28 0x400000 (FALSE tested on
  argv[0]); reader 800A76AC's resting test (+0x20C 0x20000000) not ported. Cruiser_D. LSW_TRACE_DONT_SET_STOPPED.
- Stage 6 part 349, SetIgnoreAntinodes (2026-12-07): stage6.md "part 349". 80138910: +0x20C 0x4000 (char_flag, shared
  with 348); reader 80088AAC via the unported crowd passes 80088CD8 / 8008911C. Temple_B. LSW_TRACE_IGNORE_ANTINODES.
- Stage 6 part 350, SetAIOverrideControl (2026-12-07): stage6.md "part 350". 80138738: +0x20C 0x800000 (char_flag, each
  argument tested for FALSE); read by the AI pad in cuts and the character switch. Dooku_C. LSW_TRACE_AI_OVERRIDE.
- Stage 6 part 351, SetRespawnLocator (2026-12-07): stage6.md "part 351". 801382BC: creature +0x404 = +0x39C, or a random
  one of the locator= arguments (8000C124). Gungan_E: creatures 3-7 to ORIGIN_n. LSW_TRACE_RESPAWN_LOCATOR.
- Stage 6 part 352, SetShootOpponents (2026-12-07): stage6.md "part 352". 80138184: +0xF24 0x1000000 (the AI pad fires
  when close and facing its opponent). Gungan_E: creatures 3-7. LSW_TRACE_SHOOT_OPPONENTS.
- Stage 6 part 353, Respawnable (2026-12-07): stage6.md "part 353". 801380BC: +0xF24 0x100 (no placement limit at death),
  origin -> 0x80 (placed again from the spawn), false clears 0x100. Maul_A: creature 2. LSW_TRACE_RESPAWNABLE.
- Stage 6 part 354, CutSceneFinished (2026-12-07): stage6.md "part 354". 80137580 / parse 80137544: the minicut's instance
  +0x88 0x80000 (LSW_CUTSCENE_DONE retired). Dooku_C goes on to AttackOpponent. LSW_TRACE_CUTSCENE_FINISHED.
- Stage 6 part 355, AnimationFinished (2026-12-07): stage6.md "part 355". 80137428 (parse = RigidAnimFrame's): stopped and
  time >= the scene animation's end frame. Maul_A droid racks: 0. LSW_TRACE_ANIM_FINISHED.
- Stage 6 part 356, HitPoints (2026-12-07): stage6.md "part 356". 80136CEC: the creature's +0x1085. Maul_F: Maul stays in
  phase 1 at 10 (the stub's 0 jumped to phase 2 at once). LSW_TRACE_HIT_POINTS.
- Stage 6 part 357, AttackOpponent (2026-12-07): stage6.md "part 357". 8012FB7C: close in (mode 1), attack within 0.2 +
  both radii. Maul_F / Dooku_C bosses attack player 1. LSW_TRACE_ATTACK_OPPONENT.
- Stage 6 part 358, blades vs parts (2026-12-07): stage6.md "part 358". 80074A1C: a blade blocks a flag-8 part
  (thrown objects, turret shots, boulders, mines) via 800B8DD0 (PartBlockedBy). Not reached in tests. LSW_TRACE_ATTACKS.
- Stage 6 part 359, AIOverrideControl (2026-12-07): stage6.md "part 359". 80136514: condition on the creature's
  +0x20C 0x800000 (part 350's bit); FreePlay / Party scripts test it. Dooku_C: players read 0. LSW_TRACE_AI_OVERRIDE.
- Stage 6 part 360, ForceBeingUsed (2026-12-07): stage6.md "part 360". 8013636C: force record +0x20 0x1000; Maul_E's
  Maul retreats while a pot_shot is lifted (checked with LSW_USING_FORCE_TEST=-1 + X). LSW_DUMP_SCRIPTS names <dir>_<file>.
- Stage 6 part 361, MakeExplosion (2026-12-07): stage6.md "part 361". 801334CC: type= index from the GLOBAL table used
  in the level's, one burst at x/y/z or the creature. Kamino_E Jango's roof shot (EXPLO_05). LSW_TRACE_MAKE_EXPLOSION.
- Stage 6 part 362, SnapToOrigin (2026-12-07): stage6.md "part 362". 8012F3AC: an AI-spawned creature back to its
  spawn record (SnapToLocator's stores, no path). Temple_B training balls. LSW_TRACE_SNAP_TO_ORIGIN.
- Stage 6 part 363, space_based (2026-12-07): stage6.md "part 363". 8011ADB8: level keyword -> entry +0x04 |= 0x20
  (Dogfight_A; its readers were ported but the bit was never set). No change in 600 headless frames. LSW_TRACE_LEVEL_KEYS.
- Stage 6 part 364, credits start (2026-12-07): stage6.md "part 364". game/credits.cpp: 8010C8C8 + CreditBufferAlloc
  (english_credits.txt: 238 lines, length 39.08) + 800B9B6C fade reset (also titles / hub door). LSW_TRACE_CREDITS=1|2.
- Stage 6 part 365, credits menu (2026-12-07): stage6.md "part 365". Menu 26: draw 8010C570 + update 800B2BB4 (120 s
  scroll, Y skips, Episode complete texts, StatusAward, then the map). Window-checked. 8006E1EC (sounds stop) counted.
- Stage 6 part 366, diner callbacks (2026-12-07): stage6.md "part 366". WA-7 (0x7F) 80104F98 / 80104F50 and Dexter (0x6A)
  80104EFC / 80104EB4: idle 1 / walk 0 by the pad (WA-7 loops Dex_WaitBotMoveLp), control = 800E6BF8 + gravity only. LSW_TRACE_DINER.
- Stage 6 part 367, training remote (2026-12-07): stage6.md "part 367". Temple_B's remotes: control 801026C4 (hover 0.15,
  0 in state 0x1B; 0x26 / 0x1B timers; 800F99D4 / 800F3A84), anim 80104E24 (0x47 / 6 / 1, TrainDroidMove). LSW_TRACE_REMOTE.
- Stage 6 part 368, Kaminoan droid (2026-12-07): stage6.md "part 368". Control 80101520 = the remote's with hover 0.1, the
  weapon out and 800F77A4; anim 801049D0 (+0x7A6 / 0x2F / 6 / 1). It now shoots on Kamino_E (aim 800B9BE0 counted). LSW_TRACE_KAMINO_DROID.
- Stage 6 part 369, STAP (2026-12-07): stage6.md "part 369". Control 80100218 (hover 0.1, weapon out, 0x19 / 0x26 timers,
  800F77A4, 800F99D4 fire + put away), anim 801046DC (0xB +0x79C / idle, 800A5C64, StapEngLp). Shoots on Gungan_E. LSW_TRACE_STAP.
- Stage 6 part 370, aim at parts (2026-12-07): stage6.md "part 370". 800B9BE0: a shot with no creature target aims at the
  nearest boulder / thrown Force object in a cone (80 / 50 / 20 degrees by distance) within range. LSW_TRACE_AIM_RECORD.
- Stage 6 part 371, super battle droid (2026-12-07): stage6.md "part 371". Control 801016E8 (shared timers / push-back / tube,
  0x1B timer, weapon draw, 800F99D4, landing), anim 801018F4 (800FC4F4, shot / draw, walk 0x46 / 0, run 0x1A / 4). LSW_TRACE_SUPER_DROID.
- Stage 6 part 372, mover type speeds (2026-12-07): stage6.md "part 372". 800E8B1C's speed rules for types 1 (fall anim x 0.5),
  0xF (hover / weapon by the stick, accel x 0.3), 0x43 (hover by the stick, else walk), 0x4D (anim 6: run x 6). LSW_TRACE_TYPE_SPEED.
- Stage 6 part 373, hub minikits (2026-12-07): stage6.md "part 373". game/hub_kits.cpp: 800E12F8 (per-area piece groups at the
  hub's load), 800E1564 (trophies, angles), 800E1850 (pieces found shown, trophies turn / hide). Draw 800E1D0C next. LSW_TRACE_HUB_KITS.
- Stage 6 part 374, hub minikit draw (2026-12-07): stage6.md "part 374". 800E1D0C: found pieces drawn swaying 0.5 over their
  trophy (x / z / y turns by the wobble angles). Window-checked (docs/part374_minikit.png).
- Stage 6 part 375, hub door locks (2026-12-07): stage6.md "part 375". 800E1F88: hub doors held locked / unlocked by
  progress (801088F4 + 80108710 / 801087C4), lock_*_off / _on specials shown to match; 800C7DB4's lock specials found.
- Stage 6 part 376, hub studs total (2026-12-07): stage6.md "part 376". 800D8038's 800D6F58 call + 800D64B0's fade A6C4 /
  timer B0D0 / scale B1D8 (never decayed before). FIXED: 8000CD08 is a SQUARED distance (shop keeper test). LSW_TRACE_HUB_STUDS.
- Stage 6 part 377, sabers out after a cut (2026-12-07): stage6.md "part 377". 800D50B8(type, on) from minicut 5 / 0x2D ends:
  AI +0x7B4 / +0x6BC, AI-controlled +0xF08 = 4. Negotiations_A's Jedi draw sabers after the intro.
- Stage 6 part 378, crate drops (2026-12-07): stage6.md "part 378". 800D07B0 (CreateCreatures crate_height / type 0x2B):
  special 0xFF crate part, delay 800D5530 / 800D5560, landing 800D5488 (CRATE_POP, creature out). LSW_TRACE_CRATES.
- Stage 6 part 379, hub jukebox reset (2026-12-07): stage6.md "part 379". 800CF1BC: jukebox1's chain back to link 0
  (80105500 = ObstacleChainSet) at Map_E's mode start.
- Stage 6 part 380, Bonus_A's end (2026-12-07): stage6.md "part 380". 800CF0C0 (message BonusLevelComplete) and
  800CF0F4 (from the disassembly: at 1.0 the level ends into Bonus_Status 0x7A).
- Stage 6 part 381, Vader_B's end (2026-12-07): stage6.md "part 381". 800CEFAC (VaderBComplete = 0) and 800CEFE8
  (at 1.0 the level ends into Vader_C 0x72).
- Stage 6 part 382, Vader_A's falling roof (2026-12-07): stage6.md "part 382". 800CEE40 / 800CEEF0 / 800C6430 /
  800CEF44 + 800C62A0 (30 s countdown, props +20 s, three collapses, then the lead player dies); NuSpecialFindMulti.
- Stage 6 part 383, Kashyyyk_C's raft (2026-12-07): stage6.md "part 383". 800CEA9C (Force record raft1) and
  800C535C (raft used -> completed, pick-up flag 2 set, its minikits shown 8013F0AC).
- Stage 6 part 384, Kashyyyk_B's mines (2026-12-07): stage6.md "part 384". 800CE9DC / 800C525C (mine_01..06 antinodes
  kept with their visibility; carrot_poop -> minikits); antinode pool 801BC3F8 (8008EFD0 / 8008F090; reader 80088AAC not ported).
- Stage 6 part 385, Kashyyyk_A's Wookiees (2026-12-07): stage6.md "part 385". 800CE948 / 800CE980 / 800C4FDC /
  800C5174 (machine -> minikits, minicut 0x50 end, Wookiee icons) and 800D963C (hud.cpp HudIconRow).
- Stage 6 part 386, Cruiser_C's Dooku fight (2026-12-07): stage6.md "part 386". 800CE408 / 800C4758 / 800CE43C
  (Palpatine held at his locator until FreePalpatine 2; Dooku's boss hearts while DookuFight is 1).
- Stage 6 part 387, Cruiser_A's starfighters (2026-12-07): stage6.md "part 387". 800CE38C (end state 1 -> 2,
  starfighter1 / 2 shown; state 1 from minicut 0x45's end).
- Stage 6 part 388, Gunship_A's lasers and checkpoint (2026-12-07): stage6.md "part 388". 800CE080 / 800CE11C /
  800C3EEC (14 lasers; past 12.1 on sock 0 -> checkpoint gunshipa_mid) and 800CC3FC (level_doors.cpp LevelCheckpoint).
- Stage 6 part 389, Kamino_F's rain (2026-12-07): stage6.md "part 389". 800CD960 = a call to the rain splash 800BE9B0
  (ported for Kamino_E, part 138).
- Stage 6 part 390, Kamino_A's brush studs (2026-12-07): stage6.md "part 390". 800CD898 (brush4 record + anim) and 800BEC64
  (rain, then studs at brush anim frames 25..225 from table 801D648C; DAT_8040A684 reset at an area change).
- Stage 6 part 391, Maul_D's floating platform (2026-12-07): stage6.md "part 391". 800CD794 (specials path_1a / path_1b)
  and the rest of 800BE6E4 (Ep1_7_FloatPlatRise once at path_1a when path_1b's animation plays).
- Stage 6 part 392, Retake_F's platform parts (2026-12-07): stage6.md "part 392". 800CD484 = 80127518 on platform1..3's
  blowups (force.cpp BlowupPartsByRecord: ,on / ,off parts shown by the record's released bit 0x100).
- Stage 6 part 393, Retake_D's gates and lift (2026-12-07): stage6.md "part 393". 800CD2B4 (gate / gate1 / gate2 / r2_lift)
  and the rest of 800BD1F4 (ResX_PortCulLp / PortCulEnd per gate, Ep1_5_OutdoorPlatform once per lift run).
- Stage 6 part 394, Retake_G (2026-12-07): stage6.md "part 394". 800CD280 (door r2_door_01), 800CD234 (TotalGuards /
  GuardsToRescue), 800BCFAC (3 s after the door opens: level end, story 0x2A), 800BD100 (guard icons, type 0x12, max 6).
- Stage 6 part 395, Retake_B (2026-12-07): stage6.md "part 395". 800BCA74 (statue, shutter2, 15 window blowups), 800CD1F0
  (80127518 on them), 800BCD9C (statue -> minikits 10: no such record on the disc, dead), 800BCED8's ResX_MarbColLp.
- Stage 6 part 396, Rescue_E's start (2026-12-07): stage6.md "part 396". 800CD0DC = the obstacles left / middle /
  right_nipple (80108E6C); nothing reads them on this level.
- Stage 6 part 397, Rescue_C's ring and lifts (2026-12-07): stage6.md "part 397". 800CD04C (ring_plat3c, gate_lift1a / 2a)
  and the rest of 800BC678 (ResX_MarbColLp in frames 6..27 / 38..59; PoleLift_Rise / _Lower once per window).
- Stage 6 part 398, Gungan_E's statues (2026-12-07): stage6.md "part 398". 800CCD4C (statue_a..c), 800CCDC0 = 8012676C(0x1B):
  minikits 0x1B when the slide area is full and stacked a, b, c (force.cpp ForceAreaStackedInOrder).
- Stage 6 part 399, Negotiations_C's force field (2026-12-07): stage6.md "part 399". 800CCC24 (pad_gate1c, sample FField)
  and the end of 800BBED0 (FField at the gate every frame while the special is hidden).
- Stage 6 part 400, Negotiations_B's force field (2026-12-07): stage6.md "part 400". 800CCB4C (force_field_move_a, FField)
  and 800CCBC0 (plays only when 800131B8 == 1, which a display-scene special never gives: dead, as the original).
- Stage 6 part 401, Bonus_B's LEGO letters (2026-12-07): stage6.md "part 401". 800C6AEC (L_1..O_5, LEGO_pop) and 800C6D24
  (slide areas 4..7 full and stacked in each letter's order -> bits 8/4/2/1; at 0xF LEGO_pop plays once).
- Stage 6 part 402, Jedi_B's arena (2026-12-07): stage6.md "part 402". 800C1F54 (121 droid spawn records on a jittered grid,
  8008B4D8 = AILocatorTrack), 800C239C, 800C3054 (phases 1-7, droids in and out of view, level end 0x4A), 800C38E8, 800C267C.
- Stage 6 part 403, Factory_F's maze gates (2026-12-08): stage6.md "part 403". 800C11AC (maze_a1..e1) and 800C12D0's sound part
  (Fac_LaserGateLoop low / high by the hidden count; chain 4 shows one link, so six hidden from the first frame: -1).
- Stage 6 part 404, Kamino_D's levers and pods (2026-12-08): stage6.md "part 404". 800BFDFC, 800BFF08 (six levers -> minikits 0xF,
  close_vents open while a creature is in InPods or a player is in AI state 0x12, emitter 0xA = switch_lever_01b).
- Stage 6 part 405, Kamino_C's disco floor (2026-12-08): stage6.md "part 405". 800BEE34, 800BF160, 800BF2CC (16 tiles in DISCO:
  random pairs flash, both stood on -> lit; all lit -> disco_on, minikits 10; turret01 / 02 -> force field and spark sounds).
- Stage 6 part 406, Gungan_A (2026-12-08): stage6.md "part 406". 800BC048, 800BC1A8 (records -> minikits 0 / 1; a creature every 0.5 s
  on 14 origin / target pairs: wildlife below 4 neutrals (DAT_804099B4 = aiaware AINeutralCount), else STAP / Battledroid; the tree).
- Stage 6 part 407, Kaadu / Falumpaset (2026-12-08): stage6.md "part 407". Controls 80100A30 / 80100C38 = the Kaminoans' (+ the Kaadu's
  calls, +0x77C), anims 80104738 (800F8414) / 801047C0 (walk 0 / run 4 by half the info speeds); creature.cpp.
- Stage 6 part 408, Maul_B (2026-12-08): stage6.md "part 408". 800BDF60 (doors a2..a17), 800BE054 (all open -> reopened kept,
  minikits 10). 800BDF60 is not level 0x14's door finder: that is Map_E's 800C7DB4 (renamed; obstacles.cpp comment fixed).
- Stage 6 part 409, Map_E (2026-12-08): stage6.md "part 409". Kit camera splines (800C7DB4, record +0x28 -> +0x64) and camera
  mode 12 (menu 0x17); the New Game intro DAT_80409118: mode 13 along map_cam / map_look 10 s (800CF3D8), its title
  (800C88E0), pads / HUD / drop-out off. LSW_MAP_E_INTRO, LSW_MAP_E_KITCAM.
- Stage 6 part 410, type 0x75 (2026-12-08): stage6.md "part 410". 800AC534 = saber kind / Force special by type (0x75:
  +0xF28 0x40000 -> 1 / 0xEC, else 2 / 0xF0); creature.cpp CreatureAttackValues for p7, Force special, sparks, part blocks.
- Stage 6 part 411, death debris (2026-12-08): stage6.md "part 411". 800D3C18: the dead layers' (info +0xAC) rigid pieces
  as parts at joint x world (pose 80092F94 without turns), Grievous' piece 60 (DAT_80409444); part lights ([0x25],
  the creature's light sample) ported. 800D532C exported. LSW_TRACE_DEATH_DEBRIS(_LAYERS).
- Stage 6 part 412, ActivateGadget (2026-12-08): stage6.md "part 412". Script action 8013B048 (first run, with
  arguments): last argument's obstacle (80108E6C) started as a gadget (80107A6C(o, 0)). LSW_TRACE_ACTIVATE_GADGET.
- Stage 6 part 413, RetreatFromOpponent (2026-12-08): stage6.md "part 413". System action 80080800: range (+0x3D4)
  1, then the arguments (movement words, else values); each frame 8008F45C(.., mode 2) round the opponent. LSW_TRACE_RETREAT.
- Stage 6 part 414, PathConnectionMaxLength (2026-12-08): stage6.md "part 414". System action 80083190: link from -> to
  +0x24 = length; flag words 0x08000000 when +0x1C > length + 2 x node 0 radius. LSW_TRACE_PATH_MAX_LENGTH.
- Stage 6 part 415, LocatorRange (2026-12-08): stage6.md "part 415". Conditions 80083AC8 / 80083B2C (XZ): floor centre
  (+0x3A0) to the named locator, else the record's (+0x39C); FLT_MAX without. LSW_TRACE_LOCATOR_RANGE.
- Stage 6 part 416, Player2InTriggerArea (2026-12-08): stage6.md "part 416". Condition 80084200: aisys +0x1384 in the
  area. LSW_TRACE_PLAYER2_IN_AREA; LSW_PAD_TEST items take <buttons>@2 for the second pad (join test).
- Stage 6 part 417, OpponentInTriggerArea (2026-12-08): stage6.md "part 417". Conditions 800844B0 (the opponent, +0x304,
  in the area) and 80084430 GoodyInTriggerArea (area +0x2A bit 2). LSW_TRACE_OPPONENT_IN_AREA.
- Stage 6 part 418, OpponentOnSamePath (2026-12-08): stage6.md "part 418". Condition 800845B0: the record's path
  (+0x3AC) set and the opponent's the same. Cruiser_B now reaches FollowOpponent 8007FC1C. LSW_TRACE_SAME_PATH.
- Stage 6 part 419, FollowOpponent (2026-12-08): stage6.md "part 419". System action 8007FC1C = RetreatFromOpponent
  closing in (8008F45C mode 1), no range reset. LSW_TRACE_FOLLOW_OPPONENT.
- Stage 6 part 420, origin conditions (2026-12-08): stage6.md "part 420". 8008474C OriginRange / 800847B8 OpponentToOrigin /
  80084824 PlayerToOrigin: distance to the spawn record's position (+0x346). LSW_TRACE_ORIGIN_RANGE.
- Stage 6 part 421, OpponentToLocator (2026-12-08): stage6.md "part 421". 800848C4 / 80084928 XZ / 8008498C Y (signed):
  the opponent to the named or own locator; FLT_MAX without. LSW_TRACE_OPPONENT_TO_LOCATOR.
- Stage 6 part 422, terrain words (2026-12-08): stage6.md "part 422". NoTerrain 80084FB0 (+0x20C 0x4000000; 800A76AC's
  no-sweep branch ported), NoLosCheck 80085044 (0x200000), ShadowTerrain 8008516C (0x10000000). LSW_TRACE_NO_TERRAIN.
- Stage 6 part 423, type= for SetInvulnerable / DontPush (2026-12-08): stage6.md "part 423". 801305D0 / 80130820 apply
  to every listed-type AI creature in use (8012CD50 / 8012CE4C). LSW_TRACE_SET_INVULNERABLE.
- Stage 6 part 424, Gunship_A's rail camera (2026-12-08): stage6.md "part 424". Camera mode 6 (800AD4C4: sock 0's
  spline, eye + (12, 22.5, -12), 803E8388) and 800A616C's view keeping in it. DAT_80409328 = 2 (DOL), not 0.
- Stage 6 part 425, minicut 0x45's start (2026-12-08): stage6.md "part 425". 8011E308 hides the shared slot
  803EAD24 = Cruiser_A's starfighter1 (its intro cut); level_cbs.cpp LevelSlotSpecialHide.
- Stage 6 part 426, 80044FD4 (2026-12-08): stage6.md "part 426". Both pads' rumble stopped (80035050 x 2;
  NuPadRumbleStopAll) at the pause, a drop-in, the mode start, NewLevel and the status screen's exit.
- Stage 6 part 427, cut rigid entries' attached locators (2026-12-08): stage6.md "part 427". 8003E0B4 runs +0x5A..
  (+0x59 of them) through 8003F4DC's dispatch at the entry's placed matrix (Cruiser_F's ENGINEGLOW). LSW_TRACE_CUT_ATTACHED.
- Stage 6 part 428, ANI4 relocation (2026-12-08): stage6.md "part 428". 8002163C(a, a): six header pointers by the
  animation's own address; 507 in 3 cuts, 0 bad. ANI4 evaluation (8001BE94 / 8003DC14 / 8001BFC4 / 8003E6EC) not yet.
- Stage 6 part 429, ANI4 playback (2026-12-08): stage6.md "part 429". 80020788 (+ 80020478 code 7) = NuAnimCutAni4;
  cut camera / rigid / locator / debris / character entries play ANI4; cut character bodies' ANI4 anims posed. LSW_TRACE_ANI4_EVAL.
- Stage 6 part 430, attached locators at draw (2026-12-08): stage6.md "part 430". 8003E328 runs a drawn rigid entry's
  locators (8003F4DC kinds); ANI4 decoder math fused (fmadds -> fmaf). ORBGLOW's on = 0.99977 -> 0, off as in the original.
- Stage 6 part 431, fused character decoders (2026-12-08): stage6.md "part 431". 80020BC8 / 80021010 fmadds -> fmaf
  (~72% of values change by one ulp, at most 1e-6). LSW_TRACE_ANIM_FMA.
- Stage 6 part 432, deep sweep (2026-12-08): stage6.md "part 432". LSW_MONKEY / LSW_MONKEY_P2 random play; port/tools
  sweep_deep.sh + deep_report.py (66 levels x 4 seeds x 15000 frames, ~10 min). Fixed: headless GX fifo overflow, shared card.
  Found: 33 stubs reached, one crash (sock tracking fn_80097948 on Negotiations_A / C).
- Stage 6 part 433, stack frames (2026-12-08): stage6.md "part 433". GcFrame::top is the frame's END (decompiled code: top - k);
  SocksTrack / SocksAt / SocksAhead wrote at top + k, over the socks arena's first spline records (Negotiations_A crash,
  Cruiser_E's view). GcFrame::base() now. Deep sweep: 264 / 264 runs end normally.
- Stage 6 part 434, slam debris (2026-12-08): stage6.md "part 434". 800ED648 state 0xF: 800957E0(25 / 20, dt), 800ED36C
  (ground points from blade locators info +0xD2 / +0xD3), 800959D4 trail + random singles between. LSW_TRACE_SLAM_DEBRIS.
- Stage 6 part 435, follow point (2026-12-08): stage6.md "part 435". 800ACAF8 whole: dead / AI +0x7D5 -> +0x6C / +0x1D0;
  states 0x1F / 9 / 0x21 pull toward the held thing by distances from the camera (+0xDC; mode 5 the eye). LSW_TRACE_FOLLOW_POINT.
- Stage 6 part 436, Force camera (2026-12-08): stage6.md "part 436". 800F3A84's start and stop of a Force use call
  800B00B8(DAT_804097C0 = 0.5, never written; 0): GameCameraBlend(0.5, 0), for AI users too.
- Stage 6 part 437, dogfight bolts (2026-12-08): stage6.md "part 437". 80146F20 (end of 800B8D88): a player's bolt
  against the Dogfight_A fighters on chris_block, swept sphere 8014626C, kill studs 80146194 (500 / 1000), DogBits,
  sounds. Fighters are spawned by the unported level update (80143828): LSW_FIGHTER_TEST places one.
- Stage 6 part 438, Force aim (2026-12-08): stage6.md "part 438". 80126584 (from 800F87C4, a player's shot with no
  creature): the nearest drawn Force record with entry +0x34 bit 0x20000000 (blaster) inside a cone by distance
  (d2 < 0.25: 80 deg, < 1: 50, else 20) within (speed x range)^2; aimed at its +0x78. force.cpp ForceAimTarget.
- Stage 6 part 439, going down (2026-12-08): stage6.md "part 439". LAB_800A88E8: AI +0x7D5 = 3 (flag 0x40) / 2 (type 6,
  vel y -0.5) / 1, death sound, players lose 1000 studs (thrown, kill y = the flagged level); AI +0x784 timer; the end
  (in the air and drawn: wait 5 s; then 800D532C, 800D4F70(c, 4)); 800E8B1C fades the aim over 1 s. LSW_TRACE_DOOMED.
- Stage 6 part 440, GoToLevelPath (2026-12-08): stage6.md "part 440". 8013417C: on a path and link, onto the level's
  current path (8008F57C + 8008A04C) and done; without them never done (its walk branch reads record +0xB4, null).
- Stage 6 part 441, FaceCharacter (2026-12-08): stage6.md "part 441". 8013C414: record +0xB4 = the "character="
  creature (8012D23C; port: its index in x354), face point +0x19C = its +0x6C each frame; never done (+0x40 stays 0).
- Stage 6 part 442, deka shield hits (2026-12-08): stage6.md "part 442". 800D4810's entry: a player attacker ->
  8012CD28 (AIPlayerAttacked, ported before; the stub was this call) and the impact sound Grv_GuardImpact / SaberSmack01.
- Stage 6 part 443, GoToDoorTrigger (2026-12-08): stage6.md "part 443". 8012D8F8: the nearest free trigger of a
  named door (+0xA4 = 0.25 marks it taken), walked to via 8008B4D8 (now with its linked-ref part) / 8008F45C; done when
  the door opens (after waittime). Negotiations_C's droidekas open the gate.
- Stage 6 part 444, ship shots (2026-12-08): stage6.md "part 444". 800F87C4 kind 1: speed / range by area 10 / level
  0x4D, world matrix turned 0x8000 (801039DC), Dogfight_A screen lean, types 0x39 / 0x79 tilt, + scroll speed; no aim.
- Stage 6 part 445, special cancel on a group (2026-12-08): stage6.md "part 445". 801261FC state 9 with a type 8
  record: every record of its group (+0x6C, count +0x200) loses +0x20 bit 2 (ForceGroupMembers).
- Stage 6 part 446, ResetGameCamera (2026-12-08): stage6.md "part 446". 8013A900: first run 800AFF58 (GameCameraReset); done.
- Stage 6 part 447, Save Game menus (2026-12-08): stage6.md "part 447". cardmenus.cpp menus 1000 (80076CF0 / 80079198 /
  800798EC: card checks, slots), 1008 confirm (8007907C / 80077D54 / 80079FA0), 1009 saving (80077E9C / 8007A044), 1019 no
  file (80077C34 / 80079D48: create request), 1020 creating (800778F0 / 80079EBC). A fresh card now gets its file. LSW_TRACE_SAVE_MENU.
- Stage 6 part 448, starfighter control (2026-12-08): stage6.md "part 448". 800FF784 (Dogfight_A ships): state 0x19 timer,
  shots as the gunship's (+0x6E0 0.3), speed factor +0x708 eased to 1, catch-up 800E7238(0.01, 2), engine loop by level.
  The bolts spawn (800F9374). LSW_TRACE_FIGHTER.
- Stage 6 part 449, Dogfight_A draw (2026-12-08): stage6.md "part 449". 80146E94: 80145BCC's engine trails (801E1830..3C =
  debris instances, effect 0x30, two a player) live; its fighter / table draws (80144A88, 800BA014) counted (records only
  set by the unported update 80146DF8); 80146588 computes nothing. LSW_TRACE_DOGFIGHT_DRAW.
- Stage 6 part 450, Dogfight_A update (2026-12-08): stage6.md "part 450". 80146DF8: speed table 80145F18, clock 80145914,
  shots 80142168 (hit within 1), spline spawns 80143828, fighters 80143ED8 (spline, firing 80143A54 / 80142380, missiles,
  death spin), doors at 196 / 435 s, shake 8014564C, hint 0x26A. The fighter draw 80144A88 / specials 800BA014 now reached.
  LSW_TRACE_DOGFIGHT(_SHOTS).
- Stage 6 part 451, Dogfight_A fighter draw (2026-12-08): stage6.md "part 451". 80144A88: the world special -model
  (0x114 vd, 0x115 bvd, 0x116 dtf, 0x117 ca, 0x11E missile) at the record's matrix (x1.15 for 114/115/116/11E), missiles
  emit effect 0x32; character models (model >= 0, 800A8DAC) counted (none spawned). Fighters now visible.
- Stage 6 part 452, Dogfight_A shot draw (2026-12-08): stage6.md "part 452". 800BA014 = world special idx at a matrix
  (when loaded); shots draw 801E1810 / 1820 [+0x58] = blasterbolt_red / _blue / plain + glows (+0x58 = 1 for ARC-170 shots).
- Stage 6 part 453, starfighter anim (2026-12-08): stage6.md "part 453". 80104628 (Jedi starfighters 801D4570 / 801D45B8):
  idle 1, 800A5C64, effect 5 at 1/s from slot locators 2 / 3 when posed (the models have none). Dogfight_A: no stubs left.
  LSW_TRACE_FIGHTER_ANIM.
- Stage 6 part 454, CycleCharacter (2026-12-08): stage6.md "part 454". Script action 801336A0: a player in free play,
  not of the wanted categories (Catagory=, record +0xB2 / +0xB3) or slower than min_speed= -> after time= the pad's
  pressed 0x100 (switch), returning 0. Story mode: gate returns 1. LSW_CYCLE_TEST (test only).
- Stage 6 part 455, PressJumpButton (2026-12-08): stage6.md "part 455". Script action 80139620: the creature's pad
  pressed |= 0x20 (jump) every run, 1. Vader_B now reaches no unported function.
- Stage 6 part 456, sounds stopped (2026-12-08): stage6.md "part 456". 8006E1EC = music.cpp MusicStopAll (credits phase 1,
  the loading screen's end): with sound on both music voices stop + the music state 801BB44C..64 cleared; then the effect
  voices stop (80046090), stream 0 stops, 800460C4, 80044D4C.
- Stage 6 part 457, group freed (2026-12-08): stage6.md "part 457". 8008F1F0 = aisys.cpp AIGroupFree: the spawn group slot
  zeroed (0x134 bytes) when a removed dead creature's group has no row placed (800D0964); slots now get reused.
- Stage 6 part 458, EndLoopingAnimation (2026-12-08): stage6.md "part 458". Script action 8013B18C: the last argument's
  obstacle -> 80108930 (obstacles.cpp ObstacleEndLooping): non-trigger parts' animations play once to their end (looping /
  waiting cleared). Maul_A: DarthMaul Exit ends the bridge's loop.
- Stage 6 part 459, MaulShouldRunAway (2026-12-08): stage6.md "part 459". Script condition 8012D7E0: 1 when a live player
  within 5 of (5.5, 3.65) has a bearing from it at most 0xE37 past Maul's centre's (8000B024 signed). Maul_B: RunAway1..4.
- Stage 6 part 460, CanCollectCoins (2026-12-08): stage6.md "part 460". Script action 8013B384: +0x105C mask 2 by TRUE /
  FALSE (as CanShootOffScreen); no load in main.dol reads it (a stored flag). Negotiations_B: the PK droids set it.
- Stage 6 part 461, CollectedCount (2026-12-08): stage6.md "part 461". Script condition 801369E0: the creature's studs
  (AI +0x140) as an unsigned number; none 0. Negotiations_B: the PK droids' Update / Collect states.
- Stage 6 part 462, LocatedCollectable (2026-12-08): stage6.md "part 462". Script condition 8012D56C: the nearest active
  silver stud not given up (+0x660); its path link searched a node a call (8008B4D8) -> 1.0, a full cycle gives it up
  (stud +0x3B 1; found +0x3B 2, +0x3D node). Negotiations_B: droids reach Collect -> GoToCollectable 80139154 (unported).
- Stage 6 part 463, GoToCollectable (2026-12-08): stage6.md "part 463". Script action 80139154: movement words / radius,
  then 8008F45C to the chosen stud each frame; never done. Only players (+0x20C 0x1000000) take pick-ups, so the PK droids
  walk to a stud and stand on it (shipped behaviour).
- Stage 6 part 464, pod race Tusken hit (2026-12-08): stage6.md "part 464". DAT_80409448 (g_pod_tusk_hit): set with
  Pod_TuskHit by a kind-6 blast hit on level 0x1C; 800D407C reads + clears it at entry and then skips the hurt sound.
- Stage 6 part 465, PlayerOnGround (2026-12-08): stage6.md "part 465". Script condition 80136604: OnGround's test
  (+0x285 / +0x286) on player 1 (DAT_80409004). Retake / Maul_A big-jump helpers.
- Stage 6 part 466, big jump slam ring (2026-12-08): stage6.md "part 466". The slam landing adds an explosion (800BA2E8(2.0,
  0.4)) at 800ED36C's point with 800B836C (blasts.cpp ExplosionSlam): a ring of 5 effect points, then the first creature of the
  other side in r = 2 x t / 0.4 hit (deka shield / 800D407C) per frame; none: Force objects and parts. Dooku_C.
- Stage 6 part 467, obstacle camera spline (2026-12-08): stage6.md "part 467". 80106128 -> 800B0120 (camera.cpp
  GameCameraSpline: DAT_8040B06C = the spline record, mode 2 eye / target = its points 0 / 1) or, with a cam_follow part,
  800B01C4 watching the part (GameCameraScriptedSpecial). Kamino_A doorcam1. CORRECTION: deep_report.py
  missed stubs logged without a text: the level change's 800CCAFC / 800A45BC are reached in 103 / 264 deep runs (fixed).
- Stage 6 part 468, players carried between levels (2026-12-08): stage6.md "part 468". 800A45BC (creature.cpp
  CreatureCarryPlayers: types 8040B024 (now 8 bytes), pad bits, weapon, studs, hover, hit points) + the carry mode
  DAT_80409014 in the level change (main.cpp; status record copy) + 800A489C's carried branch. LSW_TRACE_CARRY.
- Stage 6 part 469, level end 800CCAFC (2026-12-08): stage6.md "part 469". Its 5 stores into the level state record
  (pickups.hpp LevelState): creatures gone 800AB8C8 (read by 800A53DC), obstacles done + chain steps 80105C74 (read by
  80105A04), Force records done + area stacks 801205AC (reader 8011FCCC tail / 8011F8E4 / 8012073C NOT ported yet).
- Stage 6 part 470, Force records put back (2026-12-08): stage6.md "part 470". 8011FCCC's tail (force.cpp ForceReset):
  saved records broken again / hidden / done (8012073C complete), area stacks rebuilt (8011F8E4 pose_end, offsets,
  80126A84; not reached in random play). +0x110 broken bits moved into LevelState (g_saved_broken gone).
- Stage 6 part 471, Kamino disco music test (2026-12-08): stage6.md "part 471". 800CC610 (level_music.cpp kamino_dancing)
  = DAT_802DA6BD == 2, read from level_cbs.cpp KaminoCDiscoStage (800BF2CC's floor stage). Last deep-sweep stub gone.
- Stage 6 part 472, script words (2026-12-09): stage6.md "part 472". CutScenePlaying 801375D0 (minicut current / asked
  vs the argument) and MoveAwayFromOpponent 8007FDBC (FollowOpponent backing off, mode 2; "face" -> +0x352 / +0x43C) in
  aiscript.cpp. Wider sweep (792 runs) left 4 stubs; now 8000EFE0 (Dogfight_A) and 800B00B8 (Retake_E).
- Stage 6 part 473, last two stubs (2026-12-09): stage6.md "part 473". Heart part in area 0xD x the camera record's
  matrix (8000EFE0, 803E0158: camera.cpp GameCameraRecordMatrix); the vent's camera blends 800B00B8(0.5, 0).
- Stage 6 part 474, creature.cpp stubs sorted (2026-12-09): stage6.md "part 474". LSW_CHAR_SURVEY: 13 of the 24
  sites dead with the disc's data (anim flag 0x20, old / mixed formats, other-scene specials). Gonk droid (0x4D, the
  only one of the unported-callback types a player can be) ported: 80101F04 = C-3PO's control without the panel,
  801020C8 anim. LSW_PICK1=<type> (hub pick). 9 creature.cpp sites left (stage6.md list).
- Stage 6 part 475, vehicle drop-out / join (2026-12-09): stage6.md "part 475". 801040CC / 80104054: state 0x2A / 0x29
  for anim 0x31 / 0x30's length (gunships only). FIXED: in a vehicle area the joining pad's own creature joins at once
  (8009F224 LAB_8009F680); the port let nobody join Gunship / Dogfight / pod races. 7 creature.cpp sites left.
- Stage 6 part 476, anim-callback AI states (2026-12-09): stage6.md "part 476". The jedi's other states (800FD538) as
  the plain state (LSW_TRACE_JEDI_STATES); the other two sites unreachable by structure (kept as guards). 4 left.
- Stage 6 part 477, pivot mover (2026-12-09): stage6.md "part 477". 800EA4B4 (play type 2): pitch / +0x7AE by the
  stick, x / z eased back to start position (index & 7) or the push. Dead on the disc (types: 1 sock-set, 4 Dogfight_A).
  LSW_PLAYTYPE=<n>, LSW_TRACE_PIVOT. Open: LSW_LEVEL_SURVEY crashes in DebrisBuildTable. 3 creature.cpp sites left.
- Stage 6 part 478, survey fix (2026-12-09): stage6.md "part 478". LSW_LEVEL_SURVEY ran before the boot loads
  (DebrisBuildTable read the unmapped name table): LevelSurvey now runs BootLoadsNow() (800CA018's list) first.
- Stage 6 part 479, sock pull mode 4 (2026-12-09): stage6.md "part 479". 800E6E28's +0x107E 4 branch (AI +0x594
  frame: 8000C7E0 in, 8000C700 out) ported; dead (only caller 800EA994 sets mode 3 first). 2 creature.cpp sites left.
- Stage 6 part 480, height offset (2026-12-09): stage6.md "part 480". 800D3814 sets +0x208 0x100 (the port never did);
  800A8FF4 then draws at pos y + +0x101C x scale (the cylinder's bottom). 14 types lower (Yoda, STAP, gunships, pods).
  LSW_NO_HEIGHT_OFFSET, LSW_HEIGHT_CENSUS. 1 creature.cpp site left.
- Stage 6 part 481, second-set pose (2026-12-09): stage6.md "part 481". pose_other's +0x52 blend (800944CC) ported
  (unreachable: only pods set +0x52, only Yoda draws another slot). creature.cpp: no open sites, only proven guards.
- Stage 6 part 482, stub survey (2026-12-09): decomp/docs/stub_survey.md. 64 open sites: 25 dead (AI path sets:
  +0x40A only 0xFF), 18 story (28 unported script words: pod-race AI, Jango / Dooku / Grievous / Vader fights; 16
  gameplay), 21 flow (loading, front end, menus). LSW_STUB_SURVEY=1 (+ LSW_LEVEL_SURVEY=1).
- Stage 6 part 483 (2026-12-09): the 10 pod-race script words are dead: only the scripts pod / podstart / crashpod
  use them, and no creature gets those (CreatePod 8014F3EC spawns pods with no script; no spawn record names them).
- Stage 6 part 484 (2026-12-09): Jango's script words (PressActionButton, PressTagButton, SetGravityHeight -> +0x1058
  hover height, SetHoverPhase / HoverPhase, SetLastSafePathPos) and SetScriptState ported. FIXED: freeing the other
  world (a split level's preload) cleared the current terrain (DAT_8040AE4C): creatures fell through floors.
- Stage 6 part 485 (2026-12-09): Dooku's words: UsingForceLightning (AI state 0x27) and TagCharacter (800EC9B8 role
  swap; Dooku_C hands the players to Yoda and Obi-Wan). 10 live script words left (Grievous, Vader_C, 8 singles).
- Stage 6 part 486 (2026-12-09): Grievous's TakeDamage (8013BD64 -> 800D407C(hitter, creature, damage=)); Grievous_A's
  TakeHit states take a hit point each. 9 live script words left (Vader_C's SetLevelPath, 8 singles).
- Stage 6 part 487 (2026-12-09): Vader_C's SetLevelPath (8013A9BC: 8008F294 by name, then every player in use onto the
  new path, 8008F57C + 8008A04C). 8 live script words left, one each in 8 levels.
- Stage 6 part 488 (2026-12-09): the last 8 script words (BoulderSection, SetCircleDirection, Side, OnSameObjectAsPlayer,
  CanShootObstructions, DumpCollectables, ResetDoorTrigger -> 801091AC, ImmuneToKillTerrain): no live word left.
  Open: Negotiations_C's droidekas don't route past the gate. LSW_FREEPLAY=1 (free play flag at boot).
- Stage 6 part 489 (2026-12-09): AI path sets (the .ai2's per-character route tables; part 482 had them dead by
  mistake: the original writes +0x408 / +0x40A as record +0x168 / +0x16A). 80085A50 masks, 8008F57C, 8008B204,
  8008A370, 8008B79C, 80089440 / 8008ACD8 gates, 8008CF0C retries, 8008F660 + 80128D58's closed-link block.
  Negotiations_C's droidekas now pass the gate (DROIDS set) and run ResetDoorTrigger.
- Stage 6 part 490 (2026-12-09): path sets spot-checked on the 10 levels that have them (LSW_TRACE_PATH_SETS=1).
  Retake_E / Factory_F party members stop where their set can't follow: faithful (exit legs cross set links;
  set tables verified, one-way pairs in the data as in the main table).
- Stage 6 part 491 (2026-12-09): Dogfight_A's 6 stub sites are dead: group script null on level 0x56 (80143468),
  groups made only by it (80144D64), ship slot +0x42 never written, all 170 splines map to world-special models.
  Survey: Dead 21, Story 12. LSW_TRACE_DOGFIGHT lists the splines.
- Stage 6 part 492 (2026-12-09): Negotiations_C's magnet pull (80107DA4) + its readers of +0xEF8: AI stick speed 0,
  mover faces the point, link no-sweep test, 8 droid anim pickers. LSW_GADGET_START=<name> (test: start + hold).
  12 droids pulled in, 8 hits. Survey: Story 11.
- Stage 6 part 493 (2026-12-09): gadget force_complete (80107A6C -> 801268CC ForceComplete). Only Temple_B's
  two-handle door uses it; LSW_GADGET_START=#0 there completes both handles. Hook takes #<index>. Survey: Story 10.
- Stage 6 part 494 (2026-12-09): the "blade sparks" stub was Jango Fett's rocket (800F9374 +0x7B0 0x8000000): a homing
  part (move 800F8FA0, remove 80104534; Force-held tumble in 800F4E8C). Part +0xBC / +0x120 / +0x19C. Kamino_E/F with
  LSW_JANGO_ROCKET_TEST=1: rockets fly, lock on, explode. Survey: Story 9.
- Stage 6 part 495 (2026-12-09): part flag 0x800 (8007373C: matrix along -velocity, 8000E8A4 -> 8000D95C, rows 0-2
  copied). Dead on the disc (no code descriptor, none of the 36 .par emitter templates). Checked by forcing it.
- Stage 6 part 496 (2026-12-09): the parts' platform list (flag 0x80000 -> DAT_8040AF04, 4 shorts). Never read in
  the DOL and no part sets the flag. LSW_TRACE_PART_PLATFORMS. Survey: Story 7 (part 495 took it to 8).
- Stage 6 part 497 (2026-12-09): the HUD fly-to item ends (800D59F0 +0x91: -2 -> 800CC450 exit level, else
  8011E9C4 minicut). Dead: DAT_80409484 only ever holds -1. Checked by forcing it. Survey: Story 5 (two sites).
- Stage 6 part 498 (2026-12-09): PodRace_B's collapsing mush (8014F058 state 3: 800137D0 = the special's box in
  the camera view, 80023628; out of view -> 4). Reached with LSW_PODRACE_LAP=2 + autosteer + warp. Survey: Story 4.
- Stage 6 part 499 (2026-12-09): the sock frame's other modes (8009C2A4: 1 row lerp, 2 quat lerp 8000BCB0, 3 slerp
  8000BAFC, 4 cubic 8000B5F4, else frame 1). Dead: the mode is always 5 (data, no store). Survey: Story 3.
- Stage 6 part 500 (2026-12-09): the heart's particles along the sock (8013E8F8: half velocity onto the sock's
  +0x624 / +0x626 direction, forward = +0x730 x +0x708). LSW_HEART_TEST=<frame> (PodRace_A). Survey: Story 2, no
  gameplay site left (counts of parts 496-499 corrected).
- Stage 6 part 501 (2026-12-09): the loading screen's opening crawl (game/crawl.cpp: 800E2BA4 texts, 800E3278
  matrix, 800E2D08 draw through the font copy DAT_80408C88), QFont kind 2 (3D strips) and the wrapped / justified
  draw 8001FD98, the screen's render pass and the START prompt. LSW_TRACE_CRAWL. Survey: Flow 16.
- Stage 6 part 502 (2026-12-09): front-end flow sites. nu2/ngc_reset.cpp = ngcapi's reset machine (800385A4 from
  Manage Memory Card, 80038210 tick, 80035A24 black quad, master volume DAT_804082AC, pads idle; state 6 ends the
  run); the status screen's exit fade (800B4A88, step 13); 800CC8BC after a loaded game; the attract demo's flow
  and the titles' music volume (8010CA18; only the HVQM4 player 8004901C stubbed). LSW_TRACE_RESET. Survey: Flow 13.
- Stage 6 part 503 (2026-12-09): the HVQM4 movie player. nu2/hvqm4.cpp = Hudson's HVQM4 1.5 decoder (I 80188C74,
  P/B 801891A8; P via 80189184 passes the output frame as ref2) + audio 801897DC (ADPCM / PCM / DPCM); nu2/nufmv.cpp
  = nufmvmtl / HVQM4PlayerEx (8004901C, 80048998 states, thread 8004A2AC run in the step, clock 8004ABE0, YUV
  8004BE2C, bind 80049B04 for texture id -100). tools/hvqm4tab.py. The attract demo plays demointro.h4m with sound;
  skip = pad bit 0x10. LSW_TRACE_FMV. Survey: Flow 12.
- Stage 6 part 504 (2026-12-09): the hub's arrival camera. 800B4DF0 on the map level with DAT_80409094 = 2 (first
  hub entry after episodes II/III open, door door_open_e2_e3) calls the scripted camera 800B01C4(0, 3, 0, 1, eye
  803E83FC, target 803E8408: the door's cam_spline points); end 3.0 (part 502's note said 0.5). Survey: Flow 11.
- Stage 6 part 505 (2026-12-10): the hub's control-room menu 0x17 (draw 800B2ADC: icons + Y Exit prompt 0x2C5;
  update 800E2894: Y (pad bit 0x10) leaves, MenuBack, 80078E40, control room cleared). Re-entered every frame past
  2 s, as the original. Other unported menus (7-11 LEGO Options, 1010, 1011, 0, 3, 1001-1003) unreachable / unreached.
- Stage 6 part 506 (2026-12-10): the menu item's shadow (800769B4 +0xC8 -> 8007BE44, second font DAT_80408C80):
  dead twice (no writer of +0xC8; the second font needs DAT_80408C90, 0 with no writer). Ported as the original
  (ShadowTextDraw draws nothing without the font). Survey: Flow 10.
- Stage 6 part 507 (2026-12-10): level callbacks audited: every word of the level table (801D68E0, 0x7F x slots
  +0x10..+0x2C) is dispatched (titles.cpp, level_cbs.cpp, 31 split preloads with no extras left); the start /
  slot / preload-extra fallbacks cannot fire. Survey: Flow 7.
- Stage 6 part 508 (2026-12-10): the last 16 level keywords (current_speed=, start_x/y/z=, campos_seek=,
  camang_seek=, farclip_hack=, waterripple_*): setters of the entry (+0x64..+0xA4) and the socks (SocksSetField).
  None occurs outside a block on the disc (74 texts scanned). Survey: Flow 6.
- Stage 6 part 509 (2026-12-10): an empty obj="" in an equivalentobject block: the original never leaves the loop
  (80110C94 searches again from the same match). None in the disc's 34 blocks; the port ends the group (DIVERGENCE,
  logged once) instead of freezing. Survey: Flow 5.
- Stage 6 part 510 (2026-12-10): minicut 0x3B's start (8011E73C): Gunship_B's globe3 and the poop obstacle's plain
  parts hidden (level_cbs.cpp GunshipBMinicut3BStart). Checked live (cubes forced done). Survey: Flow 4.
- Stage 6 part 511 (2026-12-10): streamed cut blocks: 8011EB18 posts 8011F124 / 8011F118 through LoaderPost; the
  block load 8003B5F8 is a gcutscn guard (no streamed cut on the disc: 119 cut files, word 14 >= 0). Survey: Flow 3.
- Stage 6 part 512 (2026-12-10): a soundtrack's flag word (800E5454: *(entry +0xC) = 1): written through the pointer
  (gc::store), DAT_8040B204 kept as g_midtro; the DOL table has no other flag. Survey: Flow 2 (the two menu sites).
- Stage 6 part 513 (2026-12-10): menus 0 / 3 / 1001 unreachable (attract flag never set, menu 7 only, no caller);
  1002 (no card) and 1003 (no room) from Save Game ported in cardmenus.cpp, checked with a forced card state.
  Survey: Flow 2 (the menu table's draw / update, now only for menus that cannot open).
- Stage 6 part 514 (2026-12-10): the Nu library's 37 stub sites surveyed (docs/stub_survey.md): all dead (cut / anim /
  scene data on the disc, read-only NuFile opens, guards). No code change.
- Stage 6 part 515 (2026-12-10): the port's 53 STAND-IN lines surveyed (docs/standin_survey.md): 5 stale (the rejoin
  timer g_rejoin_t read as 0 in 3 places + aiaware's screen test; MSL rand has one caller), ~14 waiting on unported code
  (equivalent-object callback 8012A3F4 via DAT_80408D4C, 800E6638 height, 800D3814 centre, ...), the rest undefined
  reads or platform. No code change.
- Stage 6 part 516 (2026-12-10): stale stand-ins fixed: the rejoin timer g_rejoin_t (DAT_804099B0) read at 8012BCA4 /
  8012A76C / 8013C5B0; the AI's player list (80128EA4) drops players off the inner screen while it runs and clears
  their picks. CORRECTION: AI node specials (8008A914) are not dead: 224 nodes name specials (24 per-frame, platforms /
  lifts); the port never looks them up. 8012A3F4 = their hidden-special fallback.
- Stage 6 part 517 (2026-12-10): AI node specials: lookup at load (80085A50), 8008A914 (AINodeSpecial: off -> links
  0x10000000, node follows its special's matrix, link length / angle / 0x8000000, +0x2B 2 moving) from 80129CCC and
  the route code; 8012A3F4 (equivalentobject groups, else a drawn instance at the same place); 8012AD98 / 8012A8C8
  moving tests. Not: 800875F8's +0x4B followers (none).
- Stage 6 part 518 (2026-12-10): platform run (test only). Retake_E lift_r2_lift1 (door obstacle): the partner
  walks on, rides up with LIFT2_A, jumps to LIFT2_B on the JUMP_NOW link, follows on. Partner at the top waits (lift 2
  blocked by R2's chain); player riding lift 1: partner retries at the bottom (stuck recovery). Stale comment fixed.
- Stage 6 part 519 (2026-12-10): 800D3814's +0x3A0 less AI +0x738 (hover height; 800E6BF8's per-frame clear before
  the gravity now ported), floor reach +0xC4 = entry top - bottom (800D4D64, +0x1024 = 1 at its callers).
- Stage 6 part 520 (2026-12-10): SetLocator nearest (8012E2F4) measures from +0x3A0. 800A696C's +0x84 blend branch is
  dead (+0x270 only from flag-0x20 pose callbacks; no such anim on the disc): +0x84 = +0x78, +0x20C |= 0x8000 ported.
- Stage 6 part 521 (2026-12-10): the port's own 800D3814 calls at the AI spawn (800A4E68) and script spawn (8012C1C8)
  removed (script spawns keep AddCreature's box until 800A696C, read by bolts / blasts as on the GC).
- Stage 6 part 522 (2026-12-10): sock frame 8009C2A4 was already ported (SockFrame). The sock obj= list (80012D00 stub) is
  dead: no sock block on the disc has obj=, and nothing reads sock +0xFC / +0x100.
- Stage 6 part 523 (2026-12-10): AI record defaults = AddCreature's zeroed record + 800A30A8 (+0x594 1000, +0x734 1 at
  CreaturePlace). 800D197C order: spawned creatures, then the player list. +0x820 = 0 for non-light slots turns light 0
  (player 1's) off after its saber light: player 1's saber light is mostly off on Negotiations_A (decoded, unverified).
- Stage 6 part 524 (2026-12-10): 800D197C's loops split: 800A696C for all (spawned, then players), 80103D18, then 800A76AC
  and the rest for all in the same order (+0xF24 / +0xF08 between the halves, age and fade at each step's end).
- Stage 6 part 525 (2026-12-10): the dead in 800D197C: the dead step runs in 800D0964's loop (before), 800A696C's preamble
  and 800A76AC's tail run for them; dying creatures shrink (+0x1024 = 1 - +0x1034 / +0x1038 into the scale); player-list-only
  steps no longer run for spawned creatures; AI +0x7C4 cleared each frame.
- Stage 6 part 526 (2026-12-10): the pods' random start frame (800E82B8) was already ported (pod_anim1, L = 147); stale
  stand-in note removed.
- Stage 6 part 527 (2026-12-10): ConfigureLevel's float word local_12c is one word across all its sections (keywords,
  settings, obstacles, teleports, turrets, doors); 0 at the start (ASSUMED: stack data). No change on the disc.
- Stage 6 part 528 (2026-12-10): the letterbox bars are their own layer (8011EC88's flush) after the world's layers and
  before the main frame's (pause dim, HUD, text, wipe draw over them); were drawn last.
- Stage 6 part 529 (2026-12-10): text draws with the font's own compiled material (8002C460's record, 80024CD4)
  instead of a hand-written TEV setup; the output is pixel-identical.
- Stage 6 part 530 (2026-12-10): the memory-card icon loads at the end of NuInitHardware (800410B8), after the boot
  arguments, not in the save set-up.
- Stage 6 part 531 (2026-12-10): game runs always draw from the game's camera; the PC orbit is only the --scene
  viewer's (every camera mode is ported; the update never failed on 66 levels).
- Stage 6 part 532 (2026-12-10): stand-in survey CLOSED: groups 1-2 ported or proven unreachable (unported menus and
  script words: no opener / no creature gets them); groups 3 (undefined reads) and 4 (platform) stay.
- Stage 6 part 533 (2026-12-10): NuInitHardware's five cleared frames drawn (black: 800365E8 doubles each colour
  byte's low 7 bits). Found: the port never applies render records' clear colours (aurora's navy instead).
- Stage 6 part 534 (2026-12-10): render records' clears drawn (800365E8's far-z quad, the walk's rule, then
  80031524's state reset); the level draw clears with the entry's colour (Factory levels red, the rest black).
- Stage 6 part 535 (2026-12-10): 800D8038's display-list items run after the main frame's depth clear (lists
  built, clear held for the record's layer, then run); 80031524 whole. Aurora's pipeline cache keeps refused pipelines.
- Stage 6 part 536 (2026-12-10): the Nintendo logo while the sounds load (80037E1C fade in / 80037FEC hold /
  80038058 fade out after 3 s of sample loading), src/nu2/ngc_logo.cpp; the port's instant loads give fade in then black.
- Stage 6 part 537 (2026-12-10): the movie loop's own clear (800365E8(0x100, 0) each frame, no 80031524 after it:
  NuRndrClearQuad); the picture's draw now resets the state (80031524) before its bind, as the original.
- Stage 6 part 538 (2026-12-10): non-dynamic materials' quads (800374C8 -> immediate stream 801B143C) run after every
  layer (80012A1C in 80025A70): the dim covers the HUD's 3D items on the console too; the port's order was right (comments).
- Stage 6 part 539 (2026-12-10): survey of immediate quads vs layers: FrameEnd's frozen frame / wipe slide were drawn
  before the world (slide never showed); now queued and drawn after the layers (FrameEndDraw), before the dim.
- Stage 6 part 540 (2026-12-10): transitions checked in a window (entry slide, status / credits frozen frame, hub bars);
  the copy clear colour is NuInitHardware's black (was the port's navy placeholder: undrawn frames after a load).
- Stage 6 part 541 (2026-12-10): LSW_LEVEL_CHANGE does switch levels in a window (part 540 misread the captures);
  the minicut wipe (Cruiser_A's intro cut, flag 0x1007) slides the cut's frozen frame off to the right. No code changed.
- Stage 6 part 542 (2026-12-10): status screen and credits checked in a window (the minikit panel over the first hint
  is faithful: 800DD1C8); LSW_WINDOW_PNG saves opaque pictures (the cleared alpha 0 made them transparent).
- Stage 6 part 543 (2026-12-10): hub checked in a window: episode doors, shop menus (blank discs = backs of turning
  models), bonus control sign "5/17" + brick bar, control-room menu. No code changed.
- Stage 6 part 544 (2026-12-10): shop sections checked in a window (characters, extras, code entry: 987UYR -> Battle
  Droid on offer, bought for 200). No code changed.
- Stage 6 part 545 (2026-12-10): pause menu (extras toggle, quit confirm) and the shop's save prompt after a purchase
  checked in a window. No code changed.
- Stage 6 part 546 (2026-12-10): save (create file, slot, confirm) and load (titles -> Game 1 -> hub with the saved
  studs) checked in a window on a scratch card. No code changed.
- Stage 6 part 547 (2026-12-10): options menu (pause and titles: rumble, volume, music, Back / Accept) checked in a
  window. No code changed.
- Stage 6 part 548 (2026-12-10): New Game -> diner intro -> Episode I door -> Story -> crawl -> intro cut checked in a
  window. FIXED: near / far planes set every frame at the end of the update (800B594C), not only in some camera
  modes (cuts reached from the hub kept far 218: no stars / Naboo).
- Stage 6 part 549 (2026-12-11): Negotiations played through in a window (A -> C -> outro -> hub) by
  LSW_ROUTE routes. FIXED: HUD snapshot scene (800CA308 / 80010C30: things.gsc's commands copied at the flush);
  the swap lock AI +0x754 counted down (800D1B50: Y swapped once only). Route steps ?, c, k, a, '!', '^'.
- Stage 6 part 550 (2026-12-11): FIXED the hub's Episode doors (never passable after New Game): AreaAssignLevels now
  writes 800B3D88's area record bytes (+0x3A count, +0x3B / +0x3C episode / index, -1 for the hub; episode +0xC).
  Play log: window runs write decomp\playlogs\play-*.txt (stderr stamped with level / player; F9 marker +
  screenshot; unported functions with counts at the end). Story-mode Negotiations_A route not finished.
- Launcher (2026-12-13): lsw.exe by hand opens an ImGui launcher (platform/launcher.cpp, via aurora's imGuiInitCallback)
  before the disc opens: disc image picker + GL5 check, lsw.ini, the disc's DexInside.gcm (Dexter's Diner) played
  from the image. Scripted runs (--frames, --level, LSW_ROUTE, --headless) skip it.
- Stage 6 part 551 (2026-12-13): stage6.md "part 551". Launcher Track list (all Audio\_Music tracks, lsw.ini track=).
  HUD flyer projection 800D5EC8 moved to the 2D pass's phase 0 (its start in the original): the player marker's
  icon was drawn away from its ring on the first frame of each blink (user's first play-log report).
  Slam attack damage: 800F9374 runs 8010BA24 for +0x7E1 != -1 (the slam's landing): explosion 0.6 / 0.4 with 800B836C
  (creature.cpp CreatureSlamBlast; R2's water splash). Was left out: slams hit nothing (user's second report).
- Part 552 (2026-12-13): creatures bump each other: 800D2AF0 (unported: nothing collided) -> 80090FB0 pair test ->
  8009098C (x / z exchange of moves by mass +0xB4, separation while touching, 8009083C random split) / 800902C0 (level
  flag 0x20, 3D) / 800D28A0 (pods). creature.cpp creatures_bump; fields +0x84, +0xB4, +0x1F8, +0x200. LSW_TRACE_BUMP.
- Part 553 (2026-12-14): droids on TC-14's panel (Negotiations_C): 80128D58's crowd 80088CD8 / 8008911C + antinodes
  80088AAC (callbacks 80087F98 circle, 800881D4 ellipse, 800885CC box; 800875F8 follow) were unported. aiaware.cpp /
  aisys.cpp. Flag array r1+0x20 never written (stale stack): STAND-IN 0, distance-0 pairs skipped. Method: Dolphin
  live MEM1 reads (stage6.md part 553).
- Part 554 (2026-12-14): the crawl's Start skip read no pad: 800CA4AC sets DAT_80408FA0 around 800A1BD4 (8009ED84 reads
  every pad in full), unported (GamePadReadAllSet). PC addition (not in the original): A skips the active minicut (time to
  its end, its own end path; soundtrack stopped), lsw.ini skipcuts= / launcher checkbox, off headless unless LSW_SKIP_CUTS=1.
- Part 555 (2026-12-14), PC additions: F1 overlay (platform/overlay.cpp: game held, pads zeroed, Quit to launcher =
  clean exit + lsw.exe --launcher) with pc_gfx.cpp settings: display mode, widescreen (Hor+ via PcAspectScale in
  GameCameraApply / GameCameraProject; text / logos / movies PcOrtho43), render scale, MSAA (start-up), aniso (kAniso),
  graphics API, vsync (off only frees the rate on Vulkan), fps 60..240 / unlimited (variable step = 800A0844's,
  per-retrace ticks x PcRetraces). LSW_OVERLAY_TEST, LSW_FPS, LSW_TRACE_FPS, LSW_BACKEND.
- Part 556 (2026-12-14): FIXED characters standing on invisible drop planes (Gungan_B): the creature sweep's group mask
  is 0x20 (800A7EE0 rlwinm of cr0 EQ; Ghidra's "<< 1" gave 2), so flagged groups (3 = drop) are passed through and the
  drop rule kills. Also ported 800A76AC's contact-record deadly / hurting surfaces (801DCA3A flags 1 / 0x100, 80103ED8).
- Part 557 (2026-12-14): 800D4C00(0) + 800A1EE8(1), the status screens' world start (level flag 0x4000): the unkept
  character models freed and dropped, the load buffer emptied (CharDropLevelModels; the last stub in the user's log).
- Part 558 (2026-12-14): a player's death in a vehicle area (800D3054): the death cut (pod race 0x1E / 0x1F out of
  time, 0x3A, 0x43), then the mode restarts with DAT_8040915C 0x67. Also 800AB85C (script-made creatures out) and
  800A39A8's end (hearts, respawn point, alive). Pod race deaths restart the section from its start.
- Part 559 (2026-12-14): the pod races' camera (800AD4C4 mode 1, area 3: eye 3..2 behind the pods by speed, 1 up,
  eased DAT_8040A644) and 800A8FF4's draw tests (a dropped vehicle-area player is hidden: no green pod over Anakin's).
  F9 with MSAA on can't screenshot (aurora); it now says so.
- Part 560 (2026-12-14): 800D3054's other restart: a player dying in area 0x12 (Darth Vader chapter) or on Cruiser_D
  while its lift chases (DAT_80409330) restarts the mode at once as a world start (0x77, DAT_80409158), pick-ups kept.
- Part 561 (2026-12-14, PC): the window opens centred and is shrunk to fit the screen's usable area (pc_gfx.cpp fit_window).
- Part 562 (2026-12-14): 80126C6C ported (force.cpp ForceDrawBParts): a used type 0xB record (diner lamps) draws its "b" part
  while hidden (they went black before).
- Part 563 (2026-12-14): CreaturePlacePlayers now runs 800A3224 (spawn_resets) as 800A39A8 does: a saber carried out
  into the next level gets its blade (+0x6BC = 1 via 800A2F94).
- Part 564 (2026-12-14): 800A76AC's slope push (+0x107D, before the sweep) and 800E8B1C's acceleration factor (AI +0x734,
  bit +0x7B0 0x10000000) ported: AI partners now jump onto Retake_D's Force-built stairs (wall time +0x1E8 builds up).
- Part 565 (2026-12-14): the port is renamed Stud Wars (user's choice): StudWars.exe (CMake OUTPUT_NAME; target
  stays lsw), studwars.ini (lsw.ini read when it is missing), window / launcher / F1 / error titles. LSW_* switches,
  code names and %APPDATA%\LSW (memory card) unchanged. Earlier lines that say lsw.exe now mean StudWars.exe.
- Part 566 (2026-12-14): the character table's draw callback (char +0x1C, run by 800AA92C after each creature's draw)
  ported: R2-D2 / R4-P17 800FEA64 (R2D2THRUSTER effect 10 at locators 2 / 3 in state 0, "R2Thrust", "R2Move") and
  Jango Fett 800FCC00 (JANGOTHRUSTER 0x19 at locators 7 / 8 while flying, "JgThrust"). CreatureDraw split (draw_one).
- Part 567 (2026-12-15): turret bolts were invisible (Kamino_C's forcefield turrets). blasts.cpp's 8000EFE0 was a
  4 x 4 product; the original multiplies the 3 x 3 parts and sets row 3 to (0, 0, 0, 1), so a bolt spawned with a
  positioned matrix (turrets 8013FCA0) was drawn at twice its position. Kamino_C's dark start (camera rail
  sock_cam_05 from x 22.4, outside the hall's window) is as on the GameCube (user: Dolphin does it too).
- Part 568 (2026-12-15, PC only): a full-screen window (display=2) that lost the focus was minimized by SDL's
  SDL_HINT_VIDEO_MINIMIZE_ON_FOCUS_LOSS "auto" and minimized again when restored from the taskbar. pc_gfx.cpp sets the
  hint to "0" and raises the window after going full screen. Not in the original.
- Part 569 (2026-12-15): GoToLocator (800820DC) with a missing locator (+0xB4 0) is done at once (first and later
  runs); the port never finished it. Kamino_A's Kaminoan (Kamino.scp GoToLocator "broken_pole"; the level has BROKENPOLE)
  stalled there and never walked to the bridge after walkway1 finished.
- Part 570 (2026-12-15): 800E8B1C's velocity chain (LAB_800E940C) completed: state 0xC (droid at a panel) is pulled to
  the lock spline's point 0 at 3 x the distance (the stick moved R2 off panels), 0x19 / 0x13 / 0x10 / vent 0x12 stage 1 /
  swing 5 / knock-back 0x26, still in 0x1B / 0x1E / 0x24 / 0x20 without a gripper and the listed states (0xA, 0xB, 0x1A,
  0x11, 0x17, 0x18, ...), blocking 0xD / 0x1C by the stick with a bolt coming. These fell to the stick speed before.
- Part 571 (2026-12-15): LOD distances are SQUARED. 8002406C -> 8000CD08 -> 8000EE58 is x^2 + y^2 + z^2 in paired
  singles (no fsqrt); the item cull 80011214 and the instance path 800119C8 compare it with the LOD tables as is. The
  port took the square root, so LOD records switched too far out (Negotiations_A: 108 records at 7..17 now switch at
  2.6..4.1 units). Found while porting TOT's 801222A8, which does the same. nudlist.cpp dist_sq_to_eye.
