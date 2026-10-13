@echo off
setlocal
cd /d "%~dp0"
set "CHARACTER_CANDIDATE=%~dp0build\character-settings-ipc-20261005\bin\Release"
set "CHARACTER_PROFILE=%CHARACTER_CANDIDATE%\isolated-data\manual-rest-companion"
set "CHARACTER_RUNTIME=%CHARACTER_CANDIDATE%\isolated-runtime\manual-rest-companion"
if not exist "%CHARACTER_CANDIDATE%\AIFriendsCharacterHostRest.exe" (
  echo The isolated character candidate is missing.
  pause
  exit /b 1
)
if not exist "%CHARACTER_CANDIDATE%\isolated-control-center\AIFriendsIsolatedCharacterSettings.exe" (
  echo The private settings application is missing.
  pause
  exit /b 1
)
set "TEMP=%CHARACTER_RUNTIME%\temp"
set "TMP=%TEMP%"
set "APPDATA=%CHARACTER_RUNTIME%\appdata"
set "LOCALAPPDATA=%CHARACTER_RUNTIME%\localappdata"
set "DOTNET_GENERATE_ASPNET_CERTIFICATE=false"
set "DOTNET_SKIP_FIRST_TIME_EXPERIENCE=1"
set "DOTNET_CLI_TELEMETRY_OPTOUT=1"
if not exist "%TEMP%" mkdir "%TEMP%"
if not exist "%APPDATA%" mkdir "%APPDATA%"
if not exist "%LOCALAPPDATA%" mkdir "%LOCALAPPDATA%"
echo Private rest companion session. Close the chat/settings window to use the floating character.
echo Settings are retained in this project's isolated profile. Existing user settings remain untouched.
echo Right-click the character, choose Interaction, then the mood interaction menu and Rest Companion. Start, pause, skip or end from the card.
"%CHARACTER_CANDIDATE%\AIFriendsCharacterHostRest.exe" --isolated-data-root "%CHARACTER_PROFILE%" --isolated-character-session
set "CHARACTER_EXIT=%ERRORLEVEL%"
if not "%CHARACTER_EXIT%"=="0" (
  echo The session did not start or ended with an error. Review "%CHARACTER_PROFILE%\logs".
  pause
)
exit /b %CHARACTER_EXIT%
