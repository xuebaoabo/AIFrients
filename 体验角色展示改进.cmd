@echo off
setlocal
cd /d "%~dp0"
set "DISPLAY_CANDIDATE=%~dp0build\floating-display-integration-20261005\bin\Release"
if not exist "%DISPLAY_CANDIDATE%\AIFriendsCharacterHost.exe" (
  echo The display candidate is missing.
  pause
  exit /b 1
)
for /f %%G in ('powershell -NoProfile -Command "[Guid]::NewGuid().ToString('N')"') do set "DISPLAY_RUN=%%G"
if not defined DISPLAY_RUN exit /b 1
set "DISPLAY_PROFILE=%DISPLAY_CANDIDATE%\isolated-data\preview-%DISPLAY_RUN%"
set "DISPLAY_TEMP=%~dp0output\validation\floating-display-integration-20261005\preview-temp-%DISPLAY_RUN%"
set "TEMP=%DISPLAY_TEMP%\temp"
set "TMP=%TEMP%"
set "APPDATA=%DISPLAY_TEMP%\appdata"
set "LOCALAPPDATA=%DISPLAY_TEMP%\localappdata"
mkdir "%TEMP%" "%APPDATA%" "%LOCALAPPDATA%"
echo Running the bounded display preview with a fresh project-local profile.
echo The sequence uses existing artwork. Real data, models, network and audio stay disabled.
echo The character will close after the sequence. Native frame PNGs remain in the private logs folder.
"%DISPLAY_CANDIDATE%\AIFriendsCharacterHost.exe" --isolated-data-root "%DISPLAY_PROFILE%" --isolated-display-check
set "DISPLAY_EXIT=%ERRORLEVEL%"
if not "%DISPLAY_EXIT%"=="0" (
  echo Preview failed. Review the private logs: "%DISPLAY_PROFILE%\logs"
  pause
  exit /b %DISPLAY_EXIT%
)
echo Preview completed. This is an automated check, not user acceptance.
start "" "%DISPLAY_PROFILE%\logs"
pause
exit /b %DISPLAY_EXIT%
