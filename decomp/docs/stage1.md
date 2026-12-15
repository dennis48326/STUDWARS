# Stage 1: disc survey (2026-12-03)

Rebuild with `run_stage1.bat`. Tools in `tools/` are copies of the CT project's (`Q:\Claude\CT\decomp\tools`).

## Disc
- `LEGO Star Wars - The Video Game (USA).iso`, game ID **GL5E4F** (Traveller's Tales / Eidos, 2005), internal title "Lego GameCube".
- 6,215 files. By size: Levels 474 MB (2,754 files), Audio 351 MB, Cut (cutscenes) 85 MB, Movies 33 MB (one file),
  Chars 32 MB (2,399), Stuff 19 MB, Scripts, Ats, fonts. Root: `audio_fpk.cfg`, `chars_fpk.cfg`, `lego_disk0_us.ddf`,
  `opening.bnr`, `result.ca3`, `optlegoanims.bat`.
- Common extensions: .scp 1174, .can 855, .ca3 652, .txt 650, .cbs 601, .dsp 554 (DSP ADPCM audio), .AI2 330, .csc,
  .chg, .gcm, .RTL, .ter (terrain), .cct, .ctr, .PTL, .FOR, .CNS, .ANM, .nus (scenes).
- No .map / .elf / .rel / debug symbols on the disc. `files.txt` lists everything.

## main.dol
| section | range | size |
|---|---|---|
| text0 | 80003100-800034A0 | 928 |
| text1 | 800034A0-8018CB00 | 1,611,360 |
| data0 | 8018CB00-801B0640 | 146,240 |
| data1 | 801B0640-801FD060 | 313,888 |
| data2 | 80407A40-8040A2C0 | 10,368 (small data) |
| data3 | 8040B300-8040BD40 | 2,624 (small data 2) |
| bss | 801FD080 + 2,155,108 | |

Entry 80003100. **4,126 functions** (`analysis/functions.tsv`), covering all but 76 code bytes. Median size 164 bytes.
For scale: CT's main.dol had 31,073 functions; this game is about 8x smaller.

## Toolchain and SDK
- **Compiler: SN Systems ProDG (GCC)**, not CodeWarrior: `libgcc.a` (`__udivdi3`, `__umoddi3`), `libsn.a`, newlib
  `libm.a` (`cosf`, `floorf`, ...) all match the Sims 2 ELF, which was built with the same toolchain.
- Dolphin SDK **0x2301** (OS built May 21 2004; EXI, SI, DVD, VI, PAD, AI, AR, ARQ, AX April 2004).
- `analysis/sdk_matches.tsv`: 702 functions named by signature against the Sims 2 ELF+map: OS 131, GX 127, DVD 84,
  CARD 77, AX 51, EXI 27, SI 24, AI 21, VI 19, PAD 19, DSP 10, MTX 9, AR 8, plus libm / libc / libgcc. Some short
  matches outside the SDK (`EConfig::...`, `apt...`) are coincidences from tiny functions and must be ignored.

## Engine: Traveller's Tales Nu2 (C)
Assert strings keep 100 source paths, so most of the code can be assigned to files:
- `nu2api.legogc/nucore`: nufile, nufpar, numem, numemblk, numemhi, nustring, nuqt, nurdpf, nurdpi, rnc (RNC
  decompression), nuheap, nufilepak (".fpk" packs), nuerror, ngc/nufile_ngc, nuthread.
- `nu2api.legogc/numath`: VuMath.h, nutrig, nuplane, nugraph, ngc/nu_asm.
- `nu2api.legogc/nu3d`: nudlist, nuspecial, nuspline, nutexanm, nutimebar, nuanim, nuanimv3, NuHGobjEval,
  Nuanimbuffer, nuportal_gen, nuqfnt, ngc/ (nucamera, nudlistngc, nufont_ngc, nugobj, nugscn, nuhgobj, numtl, nurndr,
  nuscene, nustream, nutex, ngc_mtl, ngc_video, ...).
- Platform: ngcapi.c, nungcvideo.cpp, ps2dma.c (!), NGCSound.c, NGCStreaming(2).c, nusound.c, GXMisc.c,
  HVQM4PlayerEx.c + nufmvmtl.c (Movies = **HVQM4** video), OSThread.c, dvdfs.c, gHvi.c.
- `gameapi.legogc`: ai/aisys (aiscript, aisys, edaipath), camera/socksys, apiobject, part (particles), audio, debris,
  edbits, edgra, terrain, apimenu, apisave, rtl, saveload, ...
- Game (`lego`): main.c, ngclego.c, levels.c, creature.c, pickups.c, podrace.c, turret.c, force.c, gameai.c,
  gameaiscript.c, cut.c, credits.c, config.c, chris.c, obstacle.c, rtlif.c.
- Card state names (NGCCARD_STATE_*) are kept as strings.

## Consequences for the port
- Plain C, small: a full non-matching decompilation of the game + Nu2 layers is realistic (no Unreal-scale VM).
- Platform boundary = Nu2's `ngc` directories + NGCSound/NGCStreaming + HVQM4 player + card code.
- Aurora (GX / VI / PAD / CARD) as in `Q:\Claude\SIMMY\decomp\port` and CT's `decomp\port`; audio on SDL3; HVQM4
  needs a decoder (none in FFmpeg; port the game's own player, `HVQM4PlayerEx.c`).
