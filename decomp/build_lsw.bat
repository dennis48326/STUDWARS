@echo off
rem Build the LSW port (decomp\port) and run its headless boot test.
rem Needs Visual Studio 2022+ with C++, CMake 3.25+, Python 3. Writes build_lsw_log.txt and
rem port_boot_log.txt next to this script.
setlocal
cd /d "%~dp0"
set LOG=%~dp0build_lsw_log.txt
echo [build_lsw] configure > "%LOG%"
cmake -S port -B port\build -A x64 >> "%LOG%" 2>&1 || (echo configure failed, see %LOG% & exit /b 1)
echo [build_lsw] build >> "%LOG%"
cmake --build port\build --config RelWithDebInfo --target lsw -- /m /v:minimal >> "%LOG%" 2>&1 || (echo build failed, see %LOG% & exit /b 1)
echo [build_lsw] headless boot >> "%LOG%"
port\build\RelWithDebInfo\StudWars.exe --headless --frames 60 > "%~dp0port_boot_log.txt" 2>&1
type "%~dp0port_boot_log.txt"
echo.
echo Window: port\build\RelWithDebInfo\StudWars.exe
