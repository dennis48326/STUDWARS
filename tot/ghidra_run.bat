@echo off
rem Run a Ghidra script on the project, read-only:  ghidra_run.bat <Script.java> [args...]
cd /d "%~dp0"
set GHIDRA=C:\Ghidra
set HERE=%~dp0
set SCRIPT=%1
shift
set ARGS=
:loop
if "%~1"=="" goto run
set ARGS=%ARGS% %1
shift
goto loop
:run
call "%GHIDRA%\support\analyzeHeadless.bat" "%HERE%ghidra\project" TOT -process main.elf -noanalysis -readOnly ^
  -scriptPath "%HERE%..\decomp\tools\ghidra_scripts" -postScript %SCRIPT% %ARGS% < NUL > ghidra\build\run.log 2>&1
findstr /c:"> " ghidra\build\run.log | findstr /v "INFO  HEADLESS"
