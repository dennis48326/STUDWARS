# Stage 4: port scaffold (2026-12-03)

`decomp\build_lsw.bat` builds `decomp/port` (CMake + aurora + SDL3, x64) into `port\build\RelWithDebInfo\lsw.exe` and
runs a headless boot. See `port/README.md` for layout and conventions.

## What runs
1. The disc image is opened directly (`gcm_disc`, from the CT port): GL5E4F, 6,214 files.
2. Boot checks (`src/game/boot_checks.cpp`), all against the real disc:
   - disc ID; main.dol entry 80003100, .text 800034A0, bss 801FD080 (read via the disc header);
   - `NuFileLoadBuffer("Audio\Audio.cfg")`: 71,918 bytes;
   - `negotiations_a.csc` loaded into a memory file and walked with `NuFileBeginBlkRead` / `NuFileendBlockRead` exactly
     as `NuGScnRead` does: `02UN` v2, 11 blocks, ends at the last byte;
   - `AmiBlast.dsp` header through `NuFileOpen` / `NuFileReadInt`: 27,055 samples, 22,050 Hz.
3. aurora's window (D3D12 via Dawn), `GXInit`, then `GameMain` = main (800A0844): start-up calls as named stubs, the
   two-blank-frame steps, then a stand-in frame loop with the original's per-frame calls as stubs. Each frame ends in
   `PcFrameBoundary` (= the original's swap 80025A70): aurora end / events / begin, cleared to dark blue.
   Window run: 184 frames, clean exit (the picture itself was not captured). Headless: 64 frames, 31 unported
   functions reached.

## Ported: nucore/nufile.c (`src/nu2/nufile.cpp`)
`NuFileOpen` (read mode), `NuFileRead`, `NuFileReadInt`, `NuFileSeek` (memory + disc), `NuFilePos`, `NuFileClose`,
`NuFileSize` (80003C34, renamed from `nufile_80003C34`), `NuFileLoadBuffer`, `NuMemFileOpen`, `NuMemFileAddr`,
`NuFileBeginBlkRead` (no parent check at depth 0 / 1: an exhausted list reads a zero header, as the original),
`NuFileendBlockRead`. Not ported: device prefixes, the .dat pack (handles 0x800+), the 0x1000+ device, RNC-packed
loads, write modes, the read cache (802005A8, 4 x 0x408).

## Open questions
- 32-bit data on a 64-bit PC: `.chg` / `.can` / `.cbs` and the scene's display data are loaded in place with pointer
  fix-ups (offset tables). On x64 a pointer is 8 bytes, so those structures need a native layout and a reader
  (as the CT port does), or a 32-bit address space for game data. Decide at the first such loader (the scene).
  Decided for scenes (stage 5): keep the disc layout and resolve offsets when read.

## Next
- Done in stage 5 part 1 (`stage5.md`): port `NuGScnRead` (80029EC8) and its block readers (textures `0TST`, materials `00SM`, display scene `PSID`) and draw a
  scene with GX through aurora: the first picture.
- Then main's level loop: the level table (801D68E0) is filled at run time from config text (config.c).
