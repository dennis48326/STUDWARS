# Project: LEGO Star Wars II: The Original Trilogy (GameCube, GL7E64) -> native Windows port

Second game in this folder. Same engine (Traveller's Tales Nu2), same toolchain (SN ProDG, Dolphin SDK) as LEGO Star Wars
(`..\decomp`, the first port). The code bases stay SEPARATE: TOT gets its own analysis, Ghidra project and port under
`tot\`; it shares only the Python tools in `..\decomp\tools` and the start-up launcher (later). Faithfulness rules,
per-part cycle and memory-card safety are the same as LSW1's (`..\CLAUDE.md`).

## Status
- Stage 1 done (2026-12-15): see `docs/stage1.md`. Rebuild with `run_stage1.bat`. 4,873 functions; matched against LSW1
  (`tools/gamematch.py` -> `analysis/lsw1_match.tsv`): 1,586 same, 694 changed, 2,593 new; 16% of the code bytes unchanged.
  SDK the same (661 / 702). r2 = 80418900, r13 = 80408900, entry 80003100.
- Next: stage 2 (Ghidra project with the Gekko language, names carried over from LSW1's matches, assert strings).
