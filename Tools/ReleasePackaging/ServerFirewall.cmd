@echo off
setlocal
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0PcCafeNetwork.ps1" -Mode Firewall
set "result=%errorlevel%"
pause
exit /b %result%
