@echo off
setlocal
set "studio=%~dp0build\tools\AIFriendsPackageStudio\AIFriendsPackageStudio.exe"
if not exist "%studio%" (
    echo Build Package Studio first:
    echo powershell -NoProfile -File "%~dp0scripts\build-package-studio.ps1"
    pause
    exit /b 1
)
start "" "%studio%" --project "%~dp0."
endlocal
