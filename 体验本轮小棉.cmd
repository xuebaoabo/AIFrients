@echo off
setlocal
set "XIAOMIAN_EXPERIENCE_DIR=%~dp0build\reminder-date-native-release-isolated-20261003\bin\Release"
if not exist "%XIAOMIAN_EXPERIENCE_DIR%\AIFriendsCharacterHost.exe" goto incomplete
if not exist "%XIAOMIAN_EXPERIENCE_DIR%\control-center\AIFriendsControlCenter.exe" goto incomplete
if not exist "%XIAOMIAN_EXPERIENCE_DIR%\assets\characters\xiaomian" goto incomplete
start "" /D "%XIAOMIAN_EXPERIENCE_DIR%" "%XIAOMIAN_EXPERIENCE_DIR%\AIFriendsCharacterHost.exe"
exit /b 0
:incomplete
echo The latest experience files are incomplete. See USER_EXPERIENCE.txt in output\validation\merged-usability-closeout-20261003.
pause
exit /b 1
