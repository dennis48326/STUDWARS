@echo off
rem TOT stage 2: names (SDK signatures, messages, carried from LSW1), source files, Ghidra project.
rem Run run_stage1.bat first. Needs Python 3 (+ capstone) and Ghidra with the GekkoPPC extension (see ..\decomp\run_stage2.bat).
cd /d "%~dp0"
set GHIDRA=C:\Ghidra
set HERE=%~dp0
set T=..\decomp\tools
set NU_R2=80418900
set NU_R13=80408900
if not exist analysis\manual_names.tsv echo # hand-kept names: address	name	evidence> analysis\manual_names.tsv
python %T%\sigmatch.py extracted\sys\main.dol analysis\functions.tsv "Q:\Claude\SIMMY\u2_ngc_release_dvd.elf=Q:\Claude\SIMMY\u2_ngc_release_dvd.map" > analysis\sdk_matches.tsv || exit /b 1
python %T%\names.py analysis\functions.tsv analysis\sdk_matches.tsv analysis\string_refs.tsv analysis || exit /b 1
python tools\port_names.py ..\decomp\port\src analysis\lsw1_port_names.tsv || exit /b 1
python tools\carry_names.py analysis\lsw1_match.tsv ..\decomp\analysis\names.tsv ..\decomp\analysis\files.tsv analysis analysis\lsw1_port_names.tsv || exit /b 1
python %T%\export_ghidra.py analysis\functions.tsv analysis\names.tsv analysis\files.tsv analysis\ghidra_symbols.txt || exit /b 1
if not exist ghidra\build mkdir ghidra\build
if not exist ghidra\project mkdir ghidra\project
python %T%\dol2elf.py extracted\sys\main.dol analysis\ghidra_symbols.txt ghidra\build\main.elf || exit /b 1
call "%GHIDRA%\support\analyzeHeadless.bat" "%HERE%ghidra\project" TOT -import "%HERE%ghidra\build\main.elf" -overwrite ^
  -processor PowerPC:BE:32:Gekko_Broadway -cspec default -scriptPath "%HERE%..\decomp\tools\ghidra_scripts" ^
  -preScript SetupGekko.java ^
  -postScript ApplyNamesC.java "%HERE%analysis\ghidra_symbols.txt" "%HERE%analysis\files.tsv" ^
  -postScript Stage2Report.java "%HERE%analysis\ghidra_report.txt" -max-cpu 8 < NUL > ghidra\build\headless.log 2>&1
findstr /b "functions instructions paired error decompile" analysis\ghidra_report.txt
