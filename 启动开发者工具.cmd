@echo off
title AI Friends Developer Tools
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\launch-developer-tools.ps1"
if errorlevel 1 pause
