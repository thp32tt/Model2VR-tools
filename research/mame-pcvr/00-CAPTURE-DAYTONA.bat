@echo off
setlocal DisableDelayedExpansion
set "ERRORLEVEL="
pushd "%~dp0" || goto :badfolder
echo Daytona - desktop capture only. No headset, camera profile or force output needed.
echo Enter cockpit early. Recording starts at 30s and ends at 120s game time.
echo Use your existing ROM folder, not individual ZIPs. Enter for the local roms folder.
set "DAYTONA_CAPTURE_ROMS="
set /p "DAYTONA_CAPTURE_ROMS=ROM folder: "
set "DAYTONA_CAPTURE_USE_WHEEL="
if exist ".\selected-wheel.txt" set /p "DAYTONA_CAPTURE_USE_WHEEL=Use your selected-wheel.txt and record wheel inputs? Y to opt in, Enter to skip: "
"%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe" -NoLogo -NoProfile -ExecutionPolicy Bypass -File ".\Start-DaytonaCapture.ps1"
set "rc=%ERRORLEVEL%"
popd
if not "%rc%"=="0" echo Capture not confirmed. Keep the error and any capture folder.
pause
exit /b %rc%
:badfolder
echo Could not open the package folder. Extract the complete ZIP first.
pause
exit /b 1
