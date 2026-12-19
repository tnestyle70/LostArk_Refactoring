@echo off
setlocal
cd /d "%~dp0..\.." || exit /b 1
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" exit /b 2
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -prerelease -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%i"
if not defined VS exit /b 3
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" -vcvars_ver=14.44 >nul
if errorlevel 1 exit /b 4
set "CFG=%~1"
if /I "%CFG%"=="Debug" (set "CRT=/MDd /D_DEBUG") else if /I "%CFG%"=="Release" (set "CRT=/MD /DNDEBUG") else exit /b 5
set "TK=DirectXTK.lib"
if /I "%CFG%"=="Debug" set "TK=DirectXTKd.lib"
set "OUT=%~2"
if not exist "%OUT%" exit /b 6
cl /nologo /std:c++20 /EHsc /O2 %CRT% /D_WINDOWS /D_UNICODE /DUNICODE /permissive- /bigobj /W3 /wd4819 /wd4828 /IClient\Public /IClient\Private /IEngineSDK\Inc /IShared\Public /Fo"%OUT%\\" /Fe"%OUT%\EffectCompiler.exe" Tools\RuntimeData\EffectCompiler.cpp Client\Private\Effect_RuntimeBinary.cpp /link /NOLOGO /INCREMENTAL:NO /SUBSYSTEM:CONSOLE /LIBPATH:EngineSDK\Lib\%CFG% /LIBPATH:EngineSDK\Lib Client\Default\x64\%CFG%\ClientGame.lib Shared\Bin\%CFG%\Shared.lib Engine.lib %TK% ws2_32.lib user32.lib gdi32.lib advapi32.lib shell32.lib ole32.lib oleaut32.lib uuid.lib comdlg32.lib winspool.lib
exit /b %errorlevel%
