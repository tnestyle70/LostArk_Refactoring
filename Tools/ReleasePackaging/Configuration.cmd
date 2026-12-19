@echo off
setlocal
if not exist "%~dp0LostArk.exe" (
  echo LostArk.exe is missing. Extract the complete Runtime ZIP into a new empty folder.
  pause
  exit /b 1
)
start "" /wait "%~dp0LostArk.exe" --configuration
exit /b %errorlevel%
