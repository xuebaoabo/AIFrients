@echo off
setlocal
title Xiaomian
cd /d "%~dp0"
powershell.exe -NoLogo -NoProfile -ExecutionPolicy Bypass -File "%~dp0tools\start-isolated-experience.ps1" %*
set "XIAOMIAN_EXIT=%ERRORLEVEL%"
if not "%XIAOMIAN_EXIT%"=="0" (
  echo Startup failed. See the error above; preserve the current files for diagnosis.
  if not defined AIFRIENDS_LAUNCHER_NONINTERACTIVE pause
)
exit /b %XIAOMIAN_EXIT%
