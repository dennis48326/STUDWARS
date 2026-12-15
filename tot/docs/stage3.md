# TOT stage 3: main, level / area tables, file API, data formats (2026-12-15)

`run_stage3.bat` writes `analysis/calls.tsv`, `analysis/dec/all.c` (all 5,048 functions, 0 failures) and the tables
below (`tools/tables.py`).

## main (80004218)
Same shape as LSW1's main (800A0844):
1. Init, then the audio: `audio\music.txt` (new: the music list, 800667E4) and `Audio\Audio.cfg`; music ids for titles
   and the three end-credits themes (Ep4 / Ep5 / Ep6_EndCredits).
2. **Level loop** ("NewLevel", 800052F4 / 800052A8 = the message pair). Current level 80400D34, its area 80400D58 =
   the level's byte +0x2C.
3. **Mode loop** ("NewMode"; DebrisNewMode, then the frame loop: timer "frmtmr" 8012871C, frame time x 804009E4,
   menus, Game2DPass, GameTextMode, FreeCameraSet, LevelEndFlags ...). Level 0xB3 (179, "status") and the level flag
   0x40 are tested where LSW1 tested its own exits.

## Tables (`analysis/levels.tsv`, `analysis/areas.tsv`)
- **Levels: 802290A4, 180 entries x 0x78** (LSW1: 127 x 0xA8). +0x04 flags (0x40 tested by main), +0x08 directory,
  +0x0C name, +0x2C / +0x4E music id (run time), +0x30 area (byte; 255 in the DOL). Episode IV 64, V 59, VI 51,
  Bonus 2, Map, titles, credits, status.
- **Areas: 8022E504 (right after the levels), 29 entries x 0x6C** (LSW1 0x68). +0x00 the area's level list
  (halfwords ending at -1), +0x04 directory, +0x08 name, +0x0C chapter code ("e4_01"), +0x10 control, +0x14 mini
  camera, +0x1C lock, +0x2A flags, +0x37 level count (run time), +0x64 characters, +0x68 music (run time).
  6 chapters per episode + ending, character bonus, vehicle bonus (x3), then bonus and map.
- **Run time** (found after the first write-up, which had both bases 4 bytes late): GameDataInit 8001C890 sets every
  level's area from the areas' lists (177 levels; titles / credits / status in none); ChapterInfoLoad 800AD48C reads
  each area's `Levels\<dir>\<name>.txt` (characters, coins, timetrial_time=, music= -> the area and its levels whose
  flags & 0x462 == 2); ChapterCharactersLoad 800ADBE4 the character= lines; NuGScnRead = 80140B20.
- New per chapter: `Levels/<episode>/<chapter>/<chapter>.txt` (e.g. BlockadeRunner.txt): music, the chapter's
  characters (player / resident / cutscene), a **streaming** list (which levels are kept loaded next to which: TOT
  streams between a chapter's levels), story / free-play coin targets, time trial time.

## File API
The nufile.c layer moved to 8011xxxx (LSW1 8000xxxx) but kept its names: NuFileOpen 801107F4, NuFilePos 80110AF0,
NuFileSeekDevice 80110BF0, NuFileLoadBuffer 80110E90, NuFileRead 80111140, NuFileBeginBlkRead 801113F0, NuDatFileOpen
80111C30, NuFileReadInt 80114694, NuFileReadShort 801146C0, NuFileendBlockRead 801148D4, NuMemFileOpen 80114A4C,
NuFileClose 80114ABC, NuMemFileAddr 80114B04, NuFileSeek 80114B20.

## Data formats on the disc (11,682 files)
No PC leftovers this time (no .nus / .ter / .gsc duplicates, no backups but some "(old)" level folders).
| ext | count / size | vs LSW1 |
|---|---|---|
| .csc | 477 / 290 MB | same container (`02UN` v2: LBTN, 0TST, 00SM, 0TSS, DINI, SDNB, PSID, LBAI, 0SAT ...) with NEW blocks `3ALA` (an anim library v3, LSW1 had `BILA`) and `2OND`; levels and vehicles |
| .gcm | 168 / 641 MB | cutscene audio streams |
| .h4m | 3 / 93 MB | HVQM4 movies: NTSC DemoIntro / DemoOutro, PAL DemoIntro |
| .fpk | 183 / 44 MB | packs: now one per character (Chars/<name>/<name>.fpk) and Audio/sfx.fpk (LSW1: 2) |
| .ctr | 157 / 39 MB | terrain |
| .can / .ca3 / .cbs / .an3 | 2,489 / 2,487 / 2,019 / 2 | animations (.an3 new) |
| .cc2 | 80 / 33 MB | cutscenes (LSW1: 3 .cc2 + 4 .rcu) |
| .chg / .cct | 258 / 36 | character models / data |
| .dsp / .sfx | 750 / 71 | sound effects (.sfx new) |
| .txt / .scp / .ai2 / .rtl / .ptl / .for / .cns / .anm / .par / .ctx | text and level data as LSW1 (.ctx, .par more) |

## Next
- Where levels get their area (+0x2C) and how the chapter .txt / streaming lists are read.
- The scene reader (LSW1 NuGScnRead 80029EC8 is not matched: changed) and the new blocks 3ALA / 2OND.
- Then the port scaffold (`tot/port`, its own exe) booting into this main with named stubs.

# Stage 4 start: the port scaffold (2026-12-15)
`tot/port` builds `tot.exe` (`build_tot.bat`, or `cmake -S port -B port/build -A x64` then
`cmake --build port/build --config RelWithDebInfo --target tot --parallel`). It is its own code base: aurora and the
SIMMY dependency sources are shared with Stud Wars, the disc reader / stub log / crash reporter were copied and
renamed (namespace `tot`), nothing compiles from `decomp/port`.

- `tools/gen_tables.py` writes `port/src/game/{level,area,episode}_table.inc` from main.dol (checked in, as Stud Wars'
  level_table.inc): the entries' bytes as in the DOL, with their strings and level lists resolved.
- `src/game/main.cpp` = main 80004218 as far as ported: GameInit 8010A434 -> GameDataInit 8001C890 (the area pass:
  counts, status level +0x3A, episode +0x38 / +0x39 / +0x36 from the episodes 8022F1A0 (whose counts and bonus areas it sets first), coin defaults 10000 / 20000, time trial
  300; the level pass: area +0x30 / slot +0x31, flag 0x200, +0x46 / +0x47) -> 80035C74 -> ChapterInfoLoad 800AD48C
  (comment stripping, characters_start / end, story_coins=, freeplay_coins=, timetrial_time=, music=). Then the start
  level (0xB1 titles, or `--level <index | name>`) and its area; "NewLevel" is the first unported step, so a window
  run shows empty frames.
- Logged as unported: the save / card / sound parts of GameDataInit, the level loop past the world load.
- Music list (`src/game/music.cpp` = MusicListLoad 800667E4 over nufpar 80115EC0 / 801150CC / 801156F4): "music" /
  "cutscene" names give two streams each (`audio\_music\<n>_L` / `_R`, or `_cutscenes`), quiactpair / quiambpair
  lists; MusicIndex 80068A70 = first path containing the name (case-folded). Chapter music= and the status screen
  music (levels flagged 0x40 and 0xB3) use it.
- Character table 8022250C (0xF0 x 0x48; +8 dir, +0xC name: `char_table.inc`): chapter resident names matched by
  NuStrICmp (APICharacterSysInit 801B326C only records the table).
- Level load (2026-12-15): `src/game/world.cpp`. Two world records 8031FBC8 / 80321680 (0x1AB8 bytes; the next level
  loads into the other one unless the area has flag 8). LevelStart 8010A8B4 -> WorldInit 80036D58 (level / area /
  episode / save slot, "levels\<dir>\<name>") -> WorldLoad 80037388: LevelLoadConfigText 8009DFF8 (<path>.txt, or
  levels\status\status.txt; comments removed into the shared text buffer 8033E9D4), 8009E150 (mipmapmode=,
  fix_strobing_anims, max_ter_groups=, max_ter_platforms= into the level entry), the scene (flag 4): <path>.gsc, or
  titles / status scenes by language, through 8013FF10 (extension -> "csc", 80116CA8) -> NuGScnRead 80140B20
  (`src/nu2/nugscn.cpp`, memory file + block reader 801113F0 / 801148D4 in `numemfile.cpp`).
  WorldLoad past the scene (80036FA4 onward: effects, AI, terrain, creatures, ...) is not ported.
- Scene blocks (2026-12-15): TOT's block readers set against LSW1's (normalised decompile diffs; lsw1_match had them
  "new" because the record fields moved). Same code, scene record fields moved: textures 0TST 80140108 (= 800294C8),
  splines 0TSS 8013F9AC, texture animations 0SAT 8013F0A4, instance animations LBAI 8013F2E4 (count now a short at
  +0x48), BILA 8013F478 (= NuGScnReadAnims), portals TROP 8013F7A0 (= 80028B88, same layout). Changed: materials 00SM
  8013EF60 are 0x124 bytes (LSW1 0x11C; texture index +0xFC, was +0xF4; next +0xB4 unchanged); the display scene
  80140254 no longer resolves header +4, and its +0x4C item records gain offsets at +0x28 / +0x2C / +0x30 (the field
  they set moves +0xCC -> +0xD4); instances stay 0xD0. New: 3ALA = {short count, unused, offsets} of "ANI4" / "ANI3"
  animations relocated by NuAnimAni4Relocate 80135248 (= LSW1 8002163C, the cutscene animation format) at +0x54 (BILA's
  slot: BILA keeps LSW1's format, first word a float); DINI 80135768 {count, unused, data} at +0x58 / +0x5C; PSBA /
  ONYD / TDKN = relocatable blobs 80119804 ({offset to {count, field offsets}}, self-relative fields) at +0x108 / +0x150
  / +0x14C; SDNB with a negative first count = only the 32-byte records (+0x74 bit 0x20000 of the display scene).
  2OND: no code in main.dol names it (dead on the GameCube). Texture table 0x602 slots (NuInitHardware tag 0x18;
  LSW1 0x400); flag-8 textures carry no image data. Ported as data readers; not yet: the display scene's set-up
  (80140254: material compile, display lists), texture-animation programs, the renderer.
  Check: all 480 .csc on the disc read to their last byte with consistent cross-references (9074 textures, 20742
  materials, 13972 animations, 37 portal sets); BlockadeRunner_A 65 textures, 145 materials, 49 splines, 455 instances,
  100 3ALA animations, 8 portal rooms.
- `src/nu2`: NuFileLoadBuffer 80110E90 over the disc, nustring (80117208 / 8011710C / 801174E8: identical to LSW1's).
- Boot checks (`[check] N passed`): disc GL7E64; 177 levels in an area with slots pointing back; 27 areas in an
  episode, list counts sum 177; every chapter file present read (+ BlockadeRunner's coins / time); a scene file's
  02UN v2 container; chapter residents (225; BlockadeRunner 12, first RebelScum); the music list (336 streams, 28 / 45
  pairs, BlockadeRunner = Qui_BR_Tantive); BlockadeRunner_A's scene walked block by block to its last byte (12 blocks,
  2058080 bytes, 100 library animations); every scene on the disc. 9 / 9.

## Renderer 1 (2026-12-15)

Stud Wars' GameCube graphics layer (`decomp/port/src/nu2`) was copied into `port/src/nu2` and renamed (namespace tot,
TOT_ env names, LSW1 addresses mapped to TOT through `analysis/callpair.tsv`, unmatched ones kept as "LSW1 xxxxxxxx").
Then each part was diffed against TOT's decompile (scratchpad `cmpfn.py`) and changed where TOT differs.

Material record (0x124 bytes): the compiled GX state is its first 0xA0 bytes (LSW1 0x9C). The description bytes
+0xB8..+0xC4 did not move (alpha mode +0xB8, wrap +0xBB / +0xBC, cull +0xBD, z mode +0xBE, light kind +0xBF, vertex
colour +0xC0, new +0xC1, alpha test +0xC2..C4). Everything after is LSW1 + 8: colour +0xD8.., alpha +0xF8, texture
+0xFC, scroll modes +0x102 / +0x103 with offsets +0x104 / +0x108 and speeds +0x10C / +0x110, special kind +0x119,
indirect strength +0xE4, wave amplitude +0xF0.

Compile 8014A22C (LSW1 80032CB4):
- +0xCE destination-alpha mode (1 when +0xC1 is set): the bind's alpha update on with dst alpha 0x3F / 0, or off.
- Blend mode 11 = 0. A second alpha test +0x4C (the complement) for TOT's two-pass draw (flag 0x10: draw; second test
  with no z write; draw again).
- Cull value 3 = none, and the bind sets the cull mode (LSW1 left it to the caller).
- New special kinds: 0x85 (as 0x81, skipped by the draw), 0xA0 (no culling), 0xA3 (screen texture + flag 0x2000; grey
  through swap tables 1-3 with TEV reg0 0x555555). 0x83 counts as textured.
- Constants: k 127 textured / 255 not, alpha 63 for 0x81 / 0x85; 0x84 scales r, g x 0.5 and b x 0.7.
- TEV defaults from 80148170 (160 stores at 802ABAB0; `port/tools/gen_tev_init.py` writes `ngc_tev_init.inc`),
  channel records from 802ABD80.
- Indirect textures: kind 3 802AC028 (64 x 64, ITM 1, strength +0xE4); kinds 4 / 6 802B0060 (128 x 128, sin / cos
  bytes; matrix 0.02 / 0.01 at 80238E40).

Bind 80148AFC: the material colour only when a channel record takes it from the register; geometry flag 0x80000 gives
the geometry's own colour (8014B8E0, else 8014B954). Fog 80149C78 from the record in use (8014B7A8): additive
materials
get black fog, type 0 = off. Mode globals 80401EE0 / EB0 / EB4 / EB8 are 0 with no writers: kept as false.

Item cull 801222A8 (LSW1 80011214): an item without flag 8 is seen only when the portal walk marked it (LSW1: flags
& 0xC == 4). LOD by SQUARED distance to the box centre (8012F324 -> NuVecDistSq 8011D258); packed boxes (+0x74 &
0x20000) use the min corner and 8013B4A8 (not reached; a one-time note). No empty-LOD skip. If the eye is in no portal
room the walk marks nothing (faithful). NOTE: LSW1's cull also compares squared distances (80011214 -> 8002406C ->
8000CD08); Stud Wars uses the plain distance there (a bug in Stud Wars, not fixed here: separate code base).

Instances 801230AC: the LOD distance squared too; one material per index (LSW1 followed the material's +0xB4 chain);
wind sway when +0xCA is non-zero: 8012C424 gives x / z from three sines of a phase (seed +0xC8 through NuRandFloat_2
8011C4D4, wind clock DAT_80401BF4 read by 8012CD20 and written by no code: 0) and 8012CD30 leans the matrix's Y row.

PC aids (not in the original): `src/platform/scene_view.cpp` draws the loaded scene from an orbit camera (centre = the
median of the item boxes' centres, radius = their 80th-percentile distance; TOT_VIEW_ZOOM; three coloured
directional lights + white ambient) and turns portal culling off while the eye is in no room (NuPortalsSetOff).
TOT_WINDOW_PNG=<path> (+ TOT_WINDOW_PNG_AT=<frame>, default 60) saves the window frame. TOT_NO_PORTALS,
TOT_DL_ITEMS_ALL, TOT_DL_INSTANCES_ALL, TOT_DL_CHECK as in Stud Wars.

Checked: boot checks 9 / 9; BlockadeRunner_A 215 / 689 items, 440 instances, 1338 geometries, 0 refused; ten levels
over the four episodes draw with nothing refused (SpeederChase_A 6334 geometries); BlockadeRunner_A and MosEisley_A
captured textured in the window.

Not yet: the level's lights and camera, the view test 8013B024 (0.2 similar to LSW1's), render records 80143F1C, the
display scene's new material-record fields +0x28 / +0x2C / +0x30, ngc_shadow / nurndr against TOT.

## Level lights (2026-12-15)

`port/src/game/rtl.{hpp,cpp}` = TOT's rtl.c (8018A000..8018DFFF), copied from Stud Wars' and changed where the code
differs (pairs in `analysis/callpair.tsv`).

- File: still 0x4F84 bytes, LSW1's light layout (all 755 lights in the 172 disc .RTL files decode plausibly). Disc
  versions: 5 x125, 4 x46, 3 x1. Loader 8018B238: v3 widens 64 -> 128 lights; v3 / v4 set +0x79 / +0x7A = 0xFF,
  +0x7B = 0 (v5 keeps the file's bytes); uid from DAT_804029C8; intensity at least 1; +0x7C = the set's light array;
  head = 5. Then the grid 8018AE38: the lights' X / Z radius extent, 16 cells on the longer side, each cell a list of the
  lights touching it plus every global (type 5) light.
- Gather 8018BC3C: a sample with a position walks only its grid cell (outside the grid: every light); lights with
  +0x7A != 0xFF are skipped; types 2/3/4/6/8 need a colour A to be inserted; the summed direction (bit 0x20) moved here
  from the build, with a wobble for intensity > 16 (int(intensity): speed x 16 + amplitude, clock DAT_804029EC +=
  2500 x dt in 8018DE80); a main light out of reach gets weight 1e-7; sum_w restarts at 0 per call.
- Main light 8018C4B8: the blend toward the new direction runs only when the previous direction has x == y and z == 1,
  or x != y and z == 0 (read from the machine code); otherwise the new one is taken at once.
- Update 8018C848: composites (+0x79 != 0xFF, +0x7A == 0xFF) first rebuild colours A / B and the direction from their
  +0x79 chain (8018C6C4; weights table 804029D0 = {1, 0}). No disc light is in a chain.
- Reset 8018B4B0 zeroes the sum; dynamic add 8018A62C sets the new bytes (0xFF, 0xFF, 0, no set).
- Level: 800E0778 (WorldLoad, flag 4) loads `<path>.rtl` into world +0x113C and the id-1 light into +0x1140 / +0x1144;
  `<path>.bur` (8018DEEC -> world +0x8A0, read by 8009D260 at the camera) is a stub. The frame draw 80003E70 calls
  800DFF88(1.0) before the level scene 80102084: the set sampled AT THE CAMERA (803362F8, mask 0x10), the summed weight
  kept when the new sample has none, applied (8018D688), the summed direction as the environment light (8018D64C ->
  8013C980), the ambient again through 801441FC (its 4th value 128 goes to 80362730, which nothing reads).
- Port: the scene viewer runs 8018DE80 / 8018D808 at 1/60 s and 800DFF88 with its orbit camera standing in for
  803362C8 (TOT_STANDIN_LIGHTS=1 = the old three coloured lights). Checked: 12 levels across both episodes load their
  sets and draw, 0 refused; Mos Eisley in its own warm light.
- The level camera is the player camera (Stud Wars: socksys, stage 6 part 10, built on the player), so it waits for
  TOT's player.
