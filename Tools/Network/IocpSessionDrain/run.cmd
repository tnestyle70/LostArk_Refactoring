@echo off
setlocal
set "driverDir=%~dp0"
for %%I in ("%driverDir%..\..\..") do set "repoDir=%%~fI"
set "objDir=%repoDir%\Server\Intermediate\x64\Debug"
set "sharedLib=%repoDir%\Shared\Bin\Debug\Shared.lib"

if /I "%VSCMD_ARG_TGT_ARCH%"=="x64" goto check_inputs
set "vswhere=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%vswhere%" goto no_compiler
set "vsInstall="
for /f "usebackq delims=" %%I in (`"%vswhere%" -latest -prerelease -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "vsInstall=%%I"
if not defined vsInstall goto no_compiler
call "%vsInstall%\Common7\Tools\VsDevCmd.bat" -no_logo -arch=x64
if errorlevel 1 exit /b 1

:check_inputs
for %%I in (IocpService ClientSession ClientSession_Socket ClientSession_Iocp Server_Pch) do (
    if not exist "%objDir%\%%I.obj" (
        echo Missing "%objDir%\%%I.obj". Build Server Debug x64 first.
        exit /b 1
    )
)
if not exist "%sharedLib%" (
    echo Missing "%sharedLib%". Build Shared Debug x64 first.
    exit /b 1
)
set "buildDir=%TEMP%\LostArk-IocpSessionDrain-%RANDOM%-%RANDOM%"
mkdir "%buildDir%"
if errorlevel 1 exit /b 1
pushd "%buildDir%" || exit /b 1
echo Driver output: "%buildDir%"
cl /nologo /utf-8 /std:c++20 /EHsc /MDd /D_DEBUG /DNOMINMAX ^
    /I"%repoDir%\Server\Public" /I"%repoDir%\Shared\Public" "%driverDir%check.cpp" ^
    "%objDir%\IocpService.obj" "%objDir%\ClientSession.obj" "%objDir%\ClientSession_Socket.obj" ^
    "%objDir%\ClientSession_Iocp.obj" "%sharedLib%" "%objDir%\Server_Pch.obj" ws2_32.lib ^
    /link /debug /out:check.exe
if errorlevel 1 goto failed
check.exe
if errorlevel 1 goto failed
check.exe --backpressure
if errorlevel 1 goto failed
popd
exit /b 0

:failed
popd
exit /b 1

:no_compiler
echo Run this script in an x64 Native Tools Command Prompt for Visual Studio.
exit /b 1
