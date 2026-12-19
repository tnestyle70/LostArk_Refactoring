@echo off
rem 발탄의 분리된 Product를 생성하고 각 도메인의 정본을 검증·게시한 뒤
rem 빌드와 회귀 검사를 실행한다. 아래 인자는 그대로 전달한다.
rem   RunFullPipeline.bat                      Debug / FullDiagnostic
rem   RunFullPipeline.bat -Profile Product     Debug / Product only
rem   RunFullPipeline.bat -DataOnly            publish only, no compile
rem   RunFullPipeline.bat -Configuration Release
setlocal
pushd "%~dp0"
powershell -NoProfile -ExecutionPolicy Bypass -File "Tools\Build\Run-FullPipeline.ps1" %*
set "EXIT_CODE=%ERRORLEVEL%"
popd
exit /b %EXIT_CODE%
