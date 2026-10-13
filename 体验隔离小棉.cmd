@echo off
setlocal
chcp 65001 >nul
set "XIAOMIAN_ISOLATED_EXE=%~dp0build\reminder-date-native-release-isolated-20261003\bin\Release\AIFriendsCharacterHost.exe"
set "XIAOMIAN_ISOLATED_PROFILE=%~dp0output\validation\xe-character-resources-20261004\manual-profile-01"
if not exist "%XIAOMIAN_ISOLATED_EXE%" (
    echo 未找到隔离 Host，请查看交付回执。
    pause
    exit /b 1
)
powershell.exe -NoLogo -NoProfile -NonInteractive -Command "$taskHash = Get-FileHash -LiteralPath $env:XIAOMIAN_ISOLATED_EXE -Algorithm SHA256 -ErrorAction Stop; if ($taskHash.Hash -ne 'FE7D75606B80FD2E115B68EBFFFE6186CB879409A139726B30E92B303126AD07') { exit 1 }"
if errorlevel 1 (
    echo Host 与已验证版本不一致，已停止。
    pause
    exit /b 1
)
echo 入口：右键小棉 - 更多 - 形象资源与预览。
echo 可检查既有资源、查看映射、独立预览、明确应用和恢复经典小棉。
echo 只使用项目内新私有数据；网络、凭据、真实音频、模型发现及全局热键关闭。
echo 私有目录：%XIAOMIAN_ISOLATED_PROFILE%
start "" "%XIAOMIAN_ISOLATED_EXE%" --isolated-data-root "%XIAOMIAN_ISOLATED_PROFILE%"
if errorlevel 1 (
    echo 启动失败，请查看交付回执。
    pause
    exit /b 1
)
endlocal
