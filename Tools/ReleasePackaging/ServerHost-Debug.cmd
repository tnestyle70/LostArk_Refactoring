@echo off
setlocal
title LostArk Debug Server
echo Debug Server: "%~dp0Server\Bin\Debug\Server.exe"
if not exist "%~dp0LostArk-Debug.exe" (
  echo LostArk-Debug.exe is missing. Extract the complete Runtime ZIP into a new empty folder.
  pause
  exit /b 1
)
"%~dp0LostArk-Debug.exe" --server
set "result=%errorlevel%"
pause
exit /b %result%
