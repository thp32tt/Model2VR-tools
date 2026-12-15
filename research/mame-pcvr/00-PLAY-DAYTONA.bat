@echo off
setlocal DisableDelayedExpansion
set "ERRORLEVEL="
pushd "%~dp0" || goto :folder
if not exist ".\DaytonaPlay.exe" goto :missing
".\DaytonaPlay.exe"
set "rc=%ERRORLEVEL%"
popd
if not "%rc%"=="0" pause
exit /b %rc%
:missing
popd
:folder
echo Extract the entire Daytona package before playing.
pause
exit /b 1
