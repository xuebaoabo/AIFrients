# 温暖冬装：表情与八方向行走

2026-09-13 已制作并接入实际桌宠。范围沿用用户确定的“表情＋行走”：11 种表情（原待机＋10 种变化）和 64 张透明步行 PNG（8 个方向，每方向 8 帧）。奶油针织 v5 资源保持原样。

用户已明确确认本套验收通过。验收记录保存在步行源包的 `production-summary.json`；导出和导入清单继续保留制作当时的状态，保持来源哈希不变。

## 直接查看

本轮已编译主程序、启动桌宠并切到 **温暖冬装**，播放检查完成后恢复自动表情。打开控制中心 → **角色与外观**：

1. 在 **预览表情** 中选择表情，点击 **▷ 在桌面预览**；结束后点 **恢复自动表情**。
2. 在 **八方向行走** 中依次点击方向；停止后恢复表情。
3. 自动散步沿用原有漫游开关和速度设置，只在浮动桌宠空闲时发生。

可以随时切回 **奶油针织**。本轮没有改变 TTS 引擎、声音配置或漫游参数，也没有验证真实音频合成。

## 资源与表现

| 内容 | 当前实现 |
| --- | --- |
| 原待机 | 使用包内冬装原图，文件逐字节保持不变 |
| 表情 | 待机、微笑、开心、害羞、思考、惊讶、难过、困倦、俏皮、期待、疑惑 |
| 表情制作 | 本地 ComfyUI 生成五官变化，仅在羽化眼睛和嘴部遮罩内合成；遮罩外像素和完整 alpha 保持原图 |
| 行走制作 | 以原冬装立绘为形象参考、奶油针织 v5 为步态参考，独立生成 40 帧；另外 24 帧由右向完整循环镜像 |
| 画布与位置 | 1024×1536 RGBA；冬装锚点 `(512, 1518)`；透明抠图、颜色校正、整体等比对齐 |
| 步行节奏 | 每圈 1420 毫秒，逐帧 `185/175/165/185/185/175/165/185` 毫秒；预览和自动散步相同 |
| 聊天反馈 | 使用本套表情；讲话时保持回复表情，结束行走后恢复表情 |

这里仍是每方向 8 帧，没有新增中间帧。少量头发、衣物阴影与围巾细节会随生成帧变化；三个左向循环同时镜像了发型和围巾的不对称细节。用户查看实际效果后已确认验收通过。

## 项目目录

所有路径位于 `C:\Projects\Personal\AIFriendsNext`：

| 用途 | 路径 |
| --- | --- |
| 原冬装待机 | `assets/characters/xiaomian/character_pack_v03/winter_v1/idle.png` |
| 运行表情 | `assets/characters/xiaomian/winter_comfyui_v1/` |
| 运行行走 | `assets/characters/xiaomian/character_pack_v03/winter_v1/walk_8dir_v1/` |
| 表情源与制作记录 | `output/character-resources/winter_expressions_v1/` |
| 步行原图、提示词与修订 | `output/character-resources/winter_walk_png_v1/` |
| 最终步行源包 | `output/character-resources/winter_walk_png_v1/final/frames/` |
| 运行检查记录 | `build/winter-runtime-verification.json` |

命名、方向对应及动画规则见 [八方向行走说明](CHARACTER_WALK_8DIR.md)。本轮没有开启旧 B01～B06 动画、独立口型、连续转身或三维外观。

## 编译和启动

现在程序已运行，无须再编译一遍。以后需要重新编译时，先退出桌宠，再在 PowerShell 执行：

```powershell
Set-Location -LiteralPath "C:\Projects\Personal\AIFriendsNext"

python .\build\run-clean-env.py --msvc `
  "C:\Program Files\CMake\bin\cmake.exe" `
  --build "C:\Projects\Personal\AIFriendsNext\build\characterpack-ninja-validation" `
  --target AIFriendsCharacterHost --parallel 4

if ($LASTEXITCODE -ne 0) { throw "主程序编译失败" }

Set-Location -LiteralPath "C:\Projects\Personal\AIFriendsNext\build\characterpack-ninja-validation\bin\Debug"
.\AIFriendsCharacterHost.exe
```

WPF 控制中心本次没有改动，继续使用已有构建。完整控制中心编译命令见 [表情说明](CHARACTER_EXPRESSIONS.md)。

如果只运行：

```powershell
Set-Location -LiteralPath "C:\Projects\Personal\AIFriendsNext\build\characterpack-ninja-validation\bin\Debug"
.\AIFriendsCharacterHost.exe
```

仅改图片且 C++ 目标没有重新链接时，不会自动触发资源复制。当前冬装包可用以下命令核验并同步到运行目录；相同内容重复执行不覆盖，遇到改过的目标文件会停止：

```powershell
Set-Location -LiteralPath "C:\Projects\Personal\AIFriendsNext"
& "C:\Users\13959\.cache\codex-runtimes\codex-primary-runtime\dependencies\python\python.exe" `
  .\scripts\import-winter-assets.py `
  --walk .\output\character-resources\winter_walk_png_v1\final\frames `
  --runtime-root .\build\characterpack-ninja-validation\bin\Debug
```

## 本轮验证

- 主程序编译通过；资源定义与动画 1781 项检查全部通过，外观切换设置测试通过。
- 生产 WIC/Direct2D 渲染器覆盖奶油与冬装：196 次渲染、865 项断言，0 失败。
- 冬装结构核验：64 帧、8 个方向，0 错误、0 警告；表情五官遮罩和原待机一致性检查通过。
- 实际桌宠接受全部 8 个方向、11 种表情播放指令；恢复自动表情成功，切换前后的声音和漫游设置相同。
