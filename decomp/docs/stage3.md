# Stage 3: main loop, file API, data formats (2026-12-03)

`run_stage3.bat` (after `run_stage2.bat`) writes `analysis/calls.tsv` (every function's direct calls, Ghidra) and
`analysis/dec/all.c` (all 4,311 functions decompiled, 0 failures; 7.9 MB, for grep). `ghidra_run.bat <Script.java> args`
runs any script read-only. Tools: `tools/peek.py <iso> <path> [bytes] [offset]` (hex dump of a disc file),
`tools/nublk.py <iso> <path> [depth]` (Nu2 block tree). No public decomp or symbols for Nu2 were found (web search).

## main (800A0844, main.c)
1. Hardware / heap init (8015A9C8, 8009CC00, 8009D23C), memory arena carve-up (globals 80408F68..80408F90), audio config
   `Audio\Audio.cfg` + title music, `APICharacterSysInit`, AI system buffer (8008EE48), two blank frames.
2. **Level loop** ("NewLevel", main.c line 0x18DE): level table at **801D68E0, 0xA8 bytes per level** (current index
   804093AC, default 0x7C; byte +0x44 = area index, word +4 flags with 0x4000), area table at **801DC074, 0x68 bytes
   per area** (flags byte +0x32, +0x3B). Per level: memory reset, load (800CA4AC -> 800CAEC0 loads the scene, terrain,
   AI, `ConfigureLevel`), sound.
3. **Mode loop** ("NewMode", line 0x196E) inside each level: setup, then the frame loop: timer (8009CFF8), cutscenes
   (gcutscn 8003F12C), frame time `DAT_80408e9c` (capped at 2 frames), game update (800649FC, 8010BC08, 8009FB78,
   800A02A0 / 800A0474), render between `nurndr_800274BC` (begin) and `nurndr_80027564` (end) with a clear at
   8002765C, `fn_80025A70` = swap / retrace wait. Exits on a level or mode change (8040913C / 804093B0).

## File API (nufile.c), names in `analysis/manual_names.tsv`
- `NuFileOpen` 800035F0: device prefix (`name:` up to 8 chars, 0x224-byte device table at 8030FE80), else the .dat pack
  (`NuDatFileOpen`), else the GameCube layer; open-file records 0x28 bytes at 80200080.
- `NuFileRead` 800040E0, `NuFileReadInt` 800058DC, `NuFileLoadBuffer` 80003DBC, `NuFileSeekDevice` 80003AEC.
- Memory files: `NuMemFileOpen(buf, size, mode)` 80005CC4 -> handles 0x400 + slot (20 slots x 5 words at 803120C0),
  `NuMemFileAddr` 80005D7C, `NuFileSeek` 80005D98 (whence 0/1/2), `NuFileClose` 80005D34.
- Blocks: `NuFileBeginBlkRead(h, tag)` 80004390 reads `{tag, size}` (big-endian, size includes the 8-byte header,
  negative = absolute value), nested up to a stack at 801FD080; `NuFileendBlockRead` 80005B1C seeks to the block end.

## Data formats on the disc
The code asks for PC-style names and swaps extensions (`NuStrChangeExt` 80007900): `.gsc` -> `.csc`, `.ter` -> `.ctr`.
The GameCube files are the `c`-prefixed ones; the others are PC leftovers in little-endian (never opened):
24 `.nus` (235 MB, `GSC0` LE chunks), 115 `.ter` (= `.ctr` byte-swapped), `.bak`, `AI Backups` folders.

| ext | count / size | content | loader |
|---|---|---|---|
| .csc | 171 / 178 MB | scene: block `02UN` v2 -> `LBTN` name table, `0TST` textures, `00SM` materials, `0TSS` texture anim scripts, `DINI`, `SDNB` bounds, `PSID` display scene, `LBAI` instances, `0SAT`, `TROP` portals, `BILA` anim library. All 171 parse to the last byte. | `NuGScnLoad` 8002A4B0 -> `NuGScnRead` 80029EC8 (nugscn.c) |
| .gcm | 124 / 336 MB | cutscene audio: GC DSP ADPCM, 44100 Hz, standard DSP header first (channel layout not checked yet) | NGCStreaming |
| .dsp | 554 / 7 MB | sound effects: standard Nintendo DSP ADPCM header (samples, nibbles, rate e.g. 22050) | NGCSound / nusound |
| .h4m | 1 / 33 MB | `Movies/PAL/demointro.h4m`: HVQM4 1.5, 640 x 448 | HVQM4PlayerEx.c |
| .ctr | 112 / 25 MB | terrain (big-endian `.ter`) | 8004C118 (terrain.c) |
| .chg | 151 / 16 MB | character model (size, version 2, offset table: in-place pointer fixups) | 80092230 (also .fpk, .ghg) |
| .ca3 / .can / .cbs | 652 / 855 / 601 | animations: `ANI4` (ca3); .can / .cbs offset-table blobs | 80092230, nuanim |
| .cct | 114 / 62 MB | character data (version 2 + offsets) | not traced |
| .rcu | 4 / 16 MB | cutscenes | gcutscn |
| .fpk | Audio/audio.fpk, Chars/charstxt.fpk | packs, magic 0x1234567A ("unsupported fpk file type version") | nufilepak.c |
| .scp / .AI2 / .txt / .RTL / .PTL / .FOR / .CNS / .ANM | text | level scripts, AI, config | gameapi |

## Next
- Port scaffold (`decomp/port`): CMake + aurora + SDL3, the disc read directly (as in CT), boot into a C `main` that
  follows 800A0844 with named stubs, then the file layer and `NuGScnRead` as the first real code (render a scene).
