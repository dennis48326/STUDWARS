@echo off
rem Build the TOT port (tot\port, tot.exe) and run its headless boot test.
rem Needs Visual Studio 2022+ with C++, CMake 3.25+, Python 3. Writes build_tot_log.txt and port_boot_log.txt here.
setlocal
cd /d "%~dp0"
set LOG=%~dp0build_tot_log.txt
echo [build_tot] configure > "%LOG%"
cmake -S port -B port\build -A x64 >> "%LOG%" 2>&1 || (echo configure failed, see %LOG% & exit /b 1)
echo [build_tot] build >> "%LOG%"
cmake --build port\build --config RelWithDebInfo --target tot -- /m /v:minimal >> "%LOG%" 2>&1 || (echo build failed, see %LOG% & exit /b 1)
echo [build_tot] headless boot >> "%LOG%"
port\build\RelWithDebInfo\tot.exe --headless --frames 60 > "%~dp0port_boot_log.txt" 2>&1
type "%~dp0port_boot_log.txt"
echo.
echo Window: port\build\RelWithDebInfo\tot.exe
