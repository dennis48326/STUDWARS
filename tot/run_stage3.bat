@echo off
rem Stage 3: call graph and full decompile dump (after run_stage2.bat). Needs Ghidra.
cd /d "%~dp0"
call "%~dp0ghidra_run.bat" FunctionCalls.java "%~dp0analysis\calls.tsv"
if not exist analysis\dec mkdir analysis\dec
call "%~dp0ghidra_run.bat" DecompileAll.java "%~dp0analysis\dec\all.c"
python tools\tables.py extracted\sys\main.dol analysis\levels.tsv analysis\areas.tsv
