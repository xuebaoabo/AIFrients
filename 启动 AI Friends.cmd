@echo off
title AI Friends
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0scripts\run-local-voice.ps1"
if errorlevel 1 pause
