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
