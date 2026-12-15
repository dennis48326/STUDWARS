# Stage 2: Ghidra project, names, source files (2026-12-03)

`run_stage2.bat` rebuilds everything below (after `run_stage1.bat`). `decompile.bat <out> <addr>...` decompiles
functions to a text file (read-only, from the project).

## Ghidra project
- `ghidra/project/LSW.gpr`, program `main.elf`, language `PowerPC:BE:32:Gekko_Broadway` (the GekkoPPC user extension
  built by the CT project; paired singles decode: 1,157 here).
- `tools/dol2elf.py` sections: .init 80003100, .text 800034A0, .rodata 8018CB00, .data 801B0640, .bss 801FD080,
  .sdata 80407A40, .sbss 8040A2C0, .sdata2 8040B300.
- Small-data bases from `__start` (80003100): **r13 = 8040FA40** (= .sdata + 0x8000), **r2 = 8041FA40**, stack r1 = 8041BD40.
  `SetupGekko.java` sets them over all code.
- Result: 4,311 functions (Ghidra found 185 more than stage 1), 402,705 instructions, 4 error bookmarks, first 400
  functions decompile with 0 failures.

## Names (`analysis/names.tsv`, 594)
| source | count | how |
|---|---|---|
| sdk | 553 | stage-1 signature match, unique, >= 40 bytes, SDK / runtime libraries only |
| message | 39 | the function's own messages start with its name (`NuFileOpen - size seek failed`) |
| manual | 2 | `analysis/manual_names.tsv` (hand-kept, with evidence): main 800A0844, NuDebugMsgProlog 80009970 |

`tools/strrefs.py` finds string references (lis/addi and r2/r13-relative): 3,260 in `analysis/string_refs.tsv`.

## Source files (`analysis/files.tsv`, 610 functions, 380 KB of 1.6 MB code)
A function that forms a `.c` path string belongs to that file (193); functions between two of the same file's
functions are filled (417). Ghidra shows it as a plate comment `source: <file> (ref|range)`; unnamed functions with a
file are called `<file stem>_<addr>` (e.g. `nufile_80003AEC`), others `fn_<addr>`.

By area (functions / bytes): nu3d 167 / 65 KB, gameapi gamelib 41 / 59 KB, config.c 12 / 56 KB, gameapi ai 41 / 48 KB,
nu2api gamelib 79 / 27 KB, creature.c 24 / 25 KB, nucore 65 / 20 KB, nusound3 57 / 14 KB, chris.c 18 / 14 KB, rtl,
camera, main.c, nufmv (HVQM4), podrace.c, nungc, plus SDK dvd.c / dvdfs.c / vi.c.

## Debug messages
`NuDebugMsgProlog(file, line)` (80009970) returns a printf-style function: `NuDebugMsgProlog("nufile.c", 0x5c3)(fmt, ...)`.
Messages therefore carry source line numbers, useful for ordering functions inside a file.

## Spot check
`NuFileOpen` (800035F0) decompiles cleanly: device prefix up to ':' (8 chars max) looked up in a 0x224-byte device
table, else the .dat pack (`NuDatFileOpen`), else the GameCube file layer (`nufile_ngc_80009A28`), 0x28-byte open-file
records at 80200080, size by seeking to the end.

## Next
- Name more of Nu2 by structure (file tables, call graph from main, fpk/dat loaders, render loop), and type the main
  structures (file device 0x224, open file 0x28, ...).
- Data formats: .dat / .fpk packs, RNC, scenes (.nus/.gsc), textures, .dsp, HVQM4.
- Port scaffold with aurora.
