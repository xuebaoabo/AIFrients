@echo off
chcp 65001 >nul
cd /d "%~dp0"
python -B scripts\validate-xiaomian-emotion-originals-v2.py --check-pixels
set "xiaomianPreflightExit=%errorlevel%"
echo.
echo 此入口只核验项目内原件，不安装、不启用，也不修改小棉资料。
echo 返回 2 表示缺图阻塞，1 表示校验失败，0 仅表示请求的核验通过。
echo Windows 脚底对齐、符号放置、实际渲染和用户验收另行完成。
pause
exit /b %xiaomianPreflightExit%
