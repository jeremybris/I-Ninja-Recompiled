@echo off
rem Builds dist\I-Ninja Installer.exe from out\build\release (build that first: build_bg.cmd release).
cd /d "%~dp0..\.."
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\Tools\VsDevCmd.bat" -arch=amd64 -host_arch=amd64 >nul 2>nul
python tools\installer\make_installer.py
