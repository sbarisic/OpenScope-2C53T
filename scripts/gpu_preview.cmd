@echo off
setlocal
pushd "%~dp0.."
if defined VSCMD_VER goto build
set "FINDER=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%FINDER%" goto missing
for /f "usebackq tokens=*" %%i in (`"%FINDER%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSROOT=%%i"
if not defined VSROOT goto missing
call "%VSROOT%\Common7\Tools\VsDevCmd.bat" -arch=x64 -no_logo
if errorlevel 1 exit /b 1
:build
if not exist firmware\build\gpu-preview mkdir firmware\build\gpu-preview
pushd firmware\build\gpu-preview
set "G=..\..\src\gpu"
python ..\..\..\scripts\gpu_art.py --out gpu_road_art.inc
if errorlevel 1 exit /b 1
cl /nologo /std:c11 /experimental:c11atomics /O2 /W3 /wd4244 /DGPU_RALLY /D_CRT_SECURE_NO_WARNINGS /I"%G%" /I. ..\..\tests\gpu_preview.c "%G%\raster.c" "%G%\race.c" "%G%\voxel.c" "%G%\engine.c" user32.lib gdi32.lib winmm.lib /Fe:arcade.exe
if errorlevel 1 exit /b 1
arcade.exe %*
set "STATUS=%ERRORLEVEL%"
popd
popd
exit /b %STATUS%
:missing
echo Run with a Visual Studio C++ developer prompt or install the MSVC C++ tools.
exit /b 1
