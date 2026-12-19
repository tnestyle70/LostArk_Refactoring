@echo off
setlocal
title LostArk Release Server
echo Release Server: "%~dp0Server\Bin\Release\Server.exe"
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0PcCafeNetwork.ps1" -Mode Server
set "result=%errorlevel%"
pause
exit /b %result%
