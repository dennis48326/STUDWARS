# Project: LEGO Star Wars II: The Original Trilogy (GameCube, GL7E64) -> native Windows port

Second game in this folder. Same engine (Traveller's Tales Nu2), same toolchain (SN ProDG, Dolphin SDK) as LEGO Star Wars
(`..\decomp`, the first port). The code bases stay SEPARATE: TOT gets its own analysis, Ghidra project and port under
`tot\`; it shares only the Python tools in `..\decomp\tools` and the start-up launcher (later). Faithfulness rules,
per-part cycle and memory-card safety are the same as LSW1's (`..\CLAUDE.md`).

## Status
- Stage 1 done (2026-12-15): see `docs/stage1.md`. Rebuild with `run_stage1.bat`. 4,873 functions; matched against LSW1
  (`tools/gamematch.py` -> `analysis/lsw1_match.tsv`): 1,586 same, 694 changed, 2,593 new; 16% of the code bytes unchanged.
  SDK the same (661 / 702). r2 = 80418900, r13 = 80408900, entry 80003100.
- Stage 2 done (2026-12-15): see `docs/stage2.md`. `run_stage2.bat` + `run_stage3.bat`. Ghidra project
  `ghidra/project/TOT.gpr` (5,048 functions, sample 400 / 400 decompile). 1,088 names: 564 SDK, 38 messages, main
  80004218 (manual), 346 carried from LSW1's names and 139 from the LSW1 port's C++ names (`tools/carry_names.py`,
  `tools/port_names.py`; `analysis/carried.tsv`). `analysis/dec/all.c` = every function decompiled; `analysis/calls.tsv`.
  Helpers `decompile.bat`, `ghidra_run.bat` (project TOT).
- Stage 3 done (2026-12-15): see `docs/stage3.md`. Levels 802290A4 (180 x 0x78: +8 dir, +0xC name, +0x30 area set at
  run time), areas 8022E504 (29 x 0x6C: level list, dir, name, code e4_01 ...) -> `analysis/levels.tsv` / `areas.tsv` (`tools/tables.py`).
  main 80004218: NewLevel / NewMode loops as LSW1. File API at 8011xxxx, same names. Chapter .txt files with
  streaming lists (new). Scenes: same `02UN` v2 container + new blocks 3ALA / 2OND. 183 .fpk packs (one per character).
- Port scaffold (2026-12-15; `docs/stage3.md` "Stage 4 start"): `port/` -> `tot.exe` (`build_tot.bat`), its own code
  (namespace tot; aurora + SIMMY deps shared with Stud Wars). Tables generated from main.dol (`tools/gen_tables.py`;
  episodes are at 8022F1A0, list +4, count +0x11). main 80004218 -> GameInit 8010A434 -> GameDataInit 8001C890 (episode,
  area and level passes) -> 80035C74 -> ChapterInfoLoad 800AD48C; start level 0xB1 titles or `--level`. Boot checks
  5 / 5. NuGScnRead = 80140B20. `decomp/tools/find_refs.py` takes NU_DOL=<main.dol> for TOT.
- Level load 1 (2026-12-15; `docs/stage3.md`): music list (MusicListLoad 800667E4, nufpar), character table 8022250C,
  world records 8031FBC8 / 80321680, LevelStart 8010A8B4 -> WorldInit 80036D58 -> WorldLoad 80037388 (config text,
  its settings, the scene via 8013FF10 -> NuGScnRead 80140B20 walking every block; block contents are stubs).
  Boot checks 8 / 8.
- Scene blocks (2026-12-15; `docs/stage3.md`): every NuGScnRead block read (LSW1's readers with moved fields;
  materials 0x124 bytes, texture index +0xFC; new 3ALA = ANI4 animations, DINI, PSBA / ONYD / TDKN relocatable blobs;
  2OND unread by the game; 0x602 texture slots). All 480 scenes consistent. Boot checks 9 / 9.
- Renderer 1 (2026-12-15; `docs/stage3.md` "Renderer 1"): Stud Wars' GX path copied and renamed (ngc_mtl, ngc_geom,
  ngc_light, ngc_shadow, ngc_tex, nudlist, nurndr, nuportal, numath), then adapted to TOT. Material compile 8014A22C /
  bind 80148AFC: state 0xA0 bytes, fields from +0xC8 on +8, specials 0x85 / 0xA0 / 0xA3, dst-alpha mode +0xCE, second
  alpha test +0x4C (two-pass draw for flag 0x10), cull from the bind, geometry colour (flag 0x80000), TEV tables 802ABAB0
  (`port/tools/gen_tev_init.py`), indirect kinds 3 / 4 / 6, fog 80149C78. Item cull 801222A8 (flag-8 portal rule,
  SQUARED LOD distance) and instances 801230AC (wind sway 8012C424 / 8012CD30 with a clock nobody writes, one material
  per index). `tools/callpair.py` + `analysis/manual_pairs.tsv` -> `analysis/callpair.tsv` = TOT <-> LSW1 pairs. PC
  aids: scene viewer `src/platform/scene_view.cpp` (orbit over the items' median, stand-in lights, portal culling off
  while the eye is in no room; TOT_VIEW_ZOOM), TOT_WINDOW_PNG(_AT). Levels draw textured, nothing refused.
- Level lights (2026-12-15; `docs/stage3.md` "Level lights"): `port/src/game/rtl.*` = TOT's rtl.c from Stud Wars'
  copy: loader 8018B238 (v3 / v4 defaults for +0x79..+0x7B), light grid 8018AE38 (16 cells on the longer side),
  composite chains 8018C6C4, summed direction + wobble in the gather 8018BC3C, main-light blend rule 8018C4B8.
  800E0778 loads `<path>.rtl` in WorldLoad; 800DFF88 samples it at the camera before the level scene (viewer: orbit
  camera stands in for 803362C8; TOT_STANDIN_LIGHTS). `.bur` (8018DEEC) not ported.
- Next: the level camera = the player camera (needs the player), rest of WorldLoad / WorldLoadAnm, the remaining nudlist pairs (8013B024 view
  test, 80143F1C render records, 80122B98), then gameplay; later the shared start-up launcher with a game choice.
