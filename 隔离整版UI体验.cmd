@echo off
chcp 65001 >nul
setlocal
set "AIFRIENDS_UI_PROJECT=%~dp0"
set "AIFRIENDS_UI_PROJECT=%AIFRIENDS_UI_PROJECT:~0,-1%"
set "AIFRIENDS_UI_BUNDLE=%AIFRIENDS_UI_PROJECT%\build\visual-refresh-ui-bundle-20261004\ui-03"
set "AIFRIENDS_UI_PROFILE=%AIFRIENDS_UI_PROJECT%\output\validation\visual-refresh-20261004\manual-ui-profile-03"
powershell.exe -NoLogo -NoProfile -NonInteractive -Command "$ErrorActionPreference='Stop';$root=[IO.Path]::GetFullPath($env:AIFRIENDS_UI_PROJECT);if(!$root.Equals('C:\Projects\Personal\AIFriendsNext',[StringComparison]::OrdinalIgnoreCase)){exit 10};$bundle=[IO.Path]::GetFullPath($env:AIFRIENDS_UI_BUNDLE);$paths=@($bundle,(Join-Path $bundle 'AIFriendsCharacterHost.exe'));$paths+=([IO.Path]::GetFullPath($env:AIFRIENDS_UI_PROFILE));foreach($p in $paths){if(!$p.StartsWith($root+'\',[StringComparison]::OrdinalIgnoreCase)){exit 11};$part=$p;while($part.Length -ge $root.Length){if(Test-Path -LiteralPath $part){$item=Get-Item -LiteralPath $part -Force;if(($item.Attributes -band [IO.FileAttributes]::ReparsePoint) -ne 0){exit 12}};if($part -eq $root){break};$part=[IO.Path]::GetDirectoryName($part)}};if((Get-FileHash -LiteralPath $paths[1] -Algorithm SHA256).Hash -cne '9FDA98730BD1FFE373214985EEAFA2E487B2EA2EEABA88D4CB06F59AFF07C1FD'){exit 13};exit 0"
if errorlevel 1 (
  echo 本轮入口校验失败；未启动小棉，请保留当前文件交付核对。
  pause
  exit /b 1
)
start "" /D "%AIFRIENDS_UI_BUNDLE%" "%AIFRIENDS_UI_BUNDLE%\AIFriendsCharacterHost.exe" --isolated-data-root "%AIFRIENDS_UI_PROFILE%"
if errorlevel 1 (
  echo Host launch request failed.
  pause
  exit /b 1
)
endlocal
exit /b 0
