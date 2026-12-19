@echo off
setlocal
title LostArk Debug Runtime Diagnostics
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0Collect-RuntimeDiagnostics-Debug.ps1" -RuntimeRoot "%~dp0."
set "diagnosticExit=%ERRORLEVEL%"
echo.
if not "%diagnosticExit%"=="0" (
    echo Diagnostic collection failed. Exit code: %diagnosticExit%
    echo Keep the error text above when reporting the problem.
) else (
    echo Send the ZIP shown above from out\DiagnosticBundles.
)
pause
exit /b %diagnosticExit%
