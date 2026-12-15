@echo off
rem TOT stage 1: extract the disc's system files, list the functions, and match them against LEGO Star Wars (decomp\).
rem Needs Python 3 + capstone. Uses decomp\tools (shared tools) and LSW1's analysis (decomp\analysis).
cd /d "%~dp0"
set ISO=..\LEGO Star Wars II - The Original Trilogy (USA).iso
set T=..\decomp\tools
python %T%\gcdisc.py "%ISO%" extract extracted --max-size 0 || exit /b 1
python %T%\gcdisc.py "%ISO%" list > files.txt
if not exist analysis mkdir analysis
python %T%\funcs.py extracted\sys\main.dol analysis\functions.tsv || exit /b 1
set NU_R2=80418900
set NU_R13=80408900
python %T%\strrefs.py extracted\sys\main.dol analysis\functions.tsv analysis\string_refs.tsv || exit /b 1
set TOT_STRREFS=analysis\string_refs.tsv
set LSW1_STRREFS=..\decomp\analysis\string_refs.tsv
python tools\gamematch.py extracted\sys\main.dol analysis\functions.tsv ..\decomp\extracted\sys\main.dol ..\decomp\analysis\functions.tsv ..\decomp\analysis\names.tsv,..\decomp\analysis\manual_names.tsv,..\decomp\analysis\sdk_matches.tsv ..\decomp\port\src analysis\lsw1_match.tsv || exit /b 1
