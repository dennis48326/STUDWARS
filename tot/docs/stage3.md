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
- **Levels: 802290A8, 180 entries x 0x78** (LSW1: 127 x 0xA8). +0x00 flags (0x40 tested by main), +0x04 directory,
  +0x08 name (LSW1 had them at +0x08 / +0x0C). Episode IV 64, V 59, VI 51, Bonus 2, Map, titles, credits, status.
  Byte +0x2C (the area) is 255 in the DOL for every level: set at run time (not traced yet).
- **Areas: 8022E508 (right after the levels), 29 entries x 0x6C** (LSW1 0x68). +0x00 directory, +0x04 name, +0x08 the
  chapter code ("e4_01"), +0x0C control, +0x10 mini camera, +0x18 lock, flags bytes +0x2E / +0x3B / +0x3C (as main
  reads them). 6 chapters per episode + ending, character bonus, vehicle bonus (x3), then bonus and map.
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
