# TOT stage 2: names and the Ghidra project

Rebuild: `run_stage2.bat` (after `run_stage1.bat`), then `run_stage3.bat` for the call list and the full decompile.

## Names (`analysis/names.tsv`, 1,088 of 4,873 functions)
| source | count | how |
|---|---|---|
| sdk | 564 | `decomp/tools/sigmatch.py` against the Sims 2 ELF / map (as LSW1); 821 signature hits, 564 kept by names.py's rules |
| message | 38 | the function's own debug messages (names.py) |
| manual | 1 | `analysis/manual_names.tsv` (hand-kept): main = 80004218 (called by __start at 8000324C; LSW1's 800A0844) |
| lsw1 | 346 | `tools/carry_names.py`: the LSW1 partner's name from `decomp/analysis/names.tsv` |
| lsw1port | 139 | the same, from the C++ names the LSW1 port gave original functions (`tools/port_names.py`: a function whose comment block starts with the address; 980 in the port) |

A name is carried only for trustworthy pairs: same code, or changed but matched by shape / strings, or by calls /
order with similarity >= 0.8. Names TOT finds itself win. `analysis/carried.tsv` lists every carried name with its
LSW1 address, kind, how it was matched and the similarity.

Source files (`analysis/files.tsv`, 254 functions): 46 from TOT's own assert paths (14 files: far fewer paths than LSW1's
100), 208 from the LSW1 partner's file.

## Ghidra project
`ghidra/project/TOT.gpr` (program main.elf from `decomp/tools/dol2elf.py`), language PowerPC:BE:32:Gekko_Broadway (the
GekkoPPC extension). `decomp/tools/ghidra_scripts/SetupGekko.java` now reads NU_R2 / NU_R13 from the environment (TOT
80418900 / 80408900; LSW1's values by default).
- 5,048 functions (175 more than stage 1's scan), 513,479 instructions, 1,556 paired-single instructions, 4 error
  bookmarks; the decompile sample (first 400 functions): 400 ok.
- Sections: .init 80003100, .text 800034A0 (2,054,720 bytes), data 801F8EE0 / 80222380 / 80400900 / 80404940,
  .bss 802628C0 (1,695,808), .sbss 80403720.

## Stage 3 outputs (`run_stage3.bat`)
`analysis/calls.tsv` (call graph) and `analysis/dec/all.c` (all 5,048 functions decompiled, 9.9 MB, 0 failures; grep
`// ==== <name> @ <addr>`). Helpers: `decompile.bat <out> <addr>...`, `ghidra_run.bat <Script.java> args` (project TOT).
