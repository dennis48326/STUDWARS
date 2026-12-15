# LEGO Star Wars II: The Original Trilogy (GameCube, GL7E64): stage 1

## The disc
- `LEGO Star Wars II - The Original Trilogy (USA).iso`, game id GL7E64, 11,682 files (LSW1: GL5E4F).
- Top level: Chars (7,977 files), Levels (2,029: Episode_IV 766, Episode_V 608, Episode_VI 529, Map, Bonus, test levels
  GlynTest / JezTest / Jim_Test / JohnTest / LukeTest), Audio 921, Stuff 489, Cut 205, Scripts 32, Ats 15, Movies 3.
- No symbol files (.map / .elf / .rel) on the disc.
- `extracted/sys/main.dol` 2,502,880 bytes (LSW1 2,085,664); entry 80003100; r2 = 80418900, r13 = 80408900.
- Same toolchain as LSW1: SN ProDG (libsn), Dolphin SDK (the same "<< Dolphin SDK - ... >>" banners), the Nu2 engine.
  The memory card code has two more states (REMOUNT / WAITREMOUNT, SAVECOMPLETE).

## Functions
`decomp/tools/funcs.py` finds 4,873 functions (LSW1 4,126): `analysis/functions.tsv`. String references (strrefs.py,
now taking NU_R2 / NU_R13): `analysis/string_refs.tsv` (4,010).

## Matching against LSW1 (`tools/gamematch.py` -> `analysis/lsw1_match.tsv`)
Link-dependent fields (branch targets, lis / addi halves, r2 / r13 offsets) are masked (sigmatch.mask_code). Passes:
1. same masked code, unique on both sides ("hash");
2. same shape with every immediate / displacement masked ("shape": struct offsets or constants moved);
3. the same set of referenced strings ("strings");
4. call-graph propagation (callees in order, sizes within 2x; "calls") and link order between matched neighbours
   ("order"), repeated until nothing new.

Result: 1,586 same (1,353 by hash), 694 changed, 2,593 new in TOT; 1,846 LSW1 functions without a partner.
- The SDK is all there: 661 of LSW1's 702 SDK functions are the same, 2 changed, 39 not in TOT.
- 16% of TOT's code bytes are unchanged from LSW1. Changed pairs by similarity: 78 above 0.95, 259 at 0.8-0.95,
  201 at 0.5-0.8, 156 below 0.5 (those, mostly paired by order / calls, are guesses until checked).
- 1,153 TOT functions pair with an LSW1 function the port already has (585 of them unchanged).
- The largest new functions are 11-13 KB each (800A2AC8, 80052EEC, 800574E8, 80014D84, 8009E4F4).

Columns: tot, size, kind (same / changed / new / gone), lsw1, lsw1_size, similarity, matched_by, lsw1_name, lsw1_ported.

So TOT is not LSW1 with patches: the engine was reworked and most of the game code is new or recompiled with other
structures. The LSW1 port is a reference to read, not a base to copy: an unchanged function can be ported by
reading the LSW1 port's version; a changed one needs its own decompile.

Rebuild: `tot\run_stage1.bat`.
