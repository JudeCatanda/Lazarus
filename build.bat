@echo off
setlocal

rem usage: build.bat [Debug|Release]   (default: Release)
set CONFIG=%1
if "%CONFIG%"=="" set CONFIG=Release

echo [1/3] Generating ninja files...
premake5 ninja || exit /b 1

echo [2/3] Writing compile_commands.json...
ninja -C build -t compdb > build\compile_commands.json

echo [3/3] Building Game_%CONFIG%...
ninja -C build Game_%CONFIG% || exit /b 1

echo Done: build\bin\%CONFIG%\Game.exe