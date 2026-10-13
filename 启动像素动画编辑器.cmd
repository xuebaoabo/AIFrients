@echo off
setlocal
set "pixelEditor=%LOCALAPPDATA%\Programs\AIFriendsTools\Aseprite-1.3.18.6\aseprite.exe"
set "pixelMaster=%~dp0art\characters\xiaomian\walk-image2-v2\right.aseprite"
if not exist "%pixelEditor%" (
  echo Aseprite is not installed at:
  echo %pixelEditor%
  pause
  exit /b 1
)
if not exist "%pixelMaster%" (
  echo Project is missing: %pixelMaster%
  pause
  exit /b 1
)
start "" "%pixelEditor%" "%pixelMaster%"
