@echo off
rem Non-interactive build through the short junction path. Usage: build_bg.cmd [release|debug|relwithdebinfo]
set "PRESET=%~1"
if not defined PRESET set "PRESET=release"
cd /d "%~dp0"
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\Tools\VsDevCmd.bat" -arch=amd64 -host_arch=amd64 >nul 2>nul
set "PATH=C:\Program Files\LLVM\bin;%PATH%"
cmake --preset %PRESET% > build_%PRESET%.log 2>&1
cmake --build out\build\%PRESET% >> build_%PRESET%.log 2>&1
echo BUILD_EXIT %errorlevel% >> build_%PRESET%.log
