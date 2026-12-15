@echo off
rem Decompile functions from the Ghidra project to a text file (read-only).
rem   decompile.bat <out file> <hex address> [<hex address> ...]
cd /d "%~dp0"
set GHIDRA=C:\Ghidra
set HERE=%~dp0
set OUT=%~f1
shift
set ADDRS=
:loop
if "%~1"=="" goto run
set ADDRS=%ADDRS% %1
shift
goto loop
:run
call "%GHIDRA%\support\analyzeHeadless.bat" "%HERE%ghidra\project" TOT -process main.elf -noanalysis -readOnly ^
  -scriptPath "%HERE%..\decomp\tools\ghidra_scripts" -postScript DecompileTo.java "%OUT%" %ADDRS% < NUL > ghidra\build\decompile.log 2>&1
