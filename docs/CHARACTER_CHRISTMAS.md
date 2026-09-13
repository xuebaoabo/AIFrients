# 圣诞心意：表情与八方向行走

2026-09-13 已制作并接入实际桌宠：原待机加 10 种表情、8 个方向各 8 张步行 PNG，共 75 张运行图片。主程序已重新编译，并切换到 **圣诞心意**。本套等待用户查看实际效果后验收。

## 直接查看

打开控制中心 → **角色与外观**，选择 **圣诞心意**：

1. 在 **预览表情** 中选择表情，点击 **▷ 在桌面预览**；结束后点 **恢复自动表情**。
2. 在 **八方向行走** 中点击方向；停止后恢复表情。
3. 自动散步沿用原有漫游开关和速度设置，在浮动桌宠空闲时发生。

奶油针织和温暖冬装仍可随时切换，已接受的 152 张相关图片文件哈希保持不变。本次外观切换前后的声音、TTS 模型和漫游设置值一致。

## 资源制作

| 内容 | 当前实现 |
| --- | --- |
| 原待机 | 使用包内圣诞原图，逐字节不变 |
| 表情 | 待机、微笑、开心、害羞、思考、惊讶、难过、困倦、俏皮、期待、疑惑 |
| 表情制作 | 本地 ComfyUI 生成眼睛和嘴部变化，在羽化五官遮罩内合成；遮罩外 RGBA 和整张图的 alpha 保持原图 |
| 行走制作 | 圣诞原图约束形象与服装，已接受的奶油针织 v5 对应帧约束步态；独立生成 40 帧，另外 24 帧由右向完整循环镜像 |
| 画布与位置 | 1024×1536 RGBA，锚点 `(512, 1510)`；绿色背景抠图、颜色校正及整体等比对齐 |
| 比例对齐 | 整体缩放约 0.9797～1.0178，保持本张图各部位的相对比例 |
| 步行节奏 | 每帧 `185/175/165/185/185/175/165/185` 毫秒，一圈 1420 毫秒；原地预览和自动散步使用相同时序 |
| 聊天反馈 | 使用本套表情；真实 TTS 播放期间保持回复表情，结束行走后恢复表情 |

每方向仍为 8 帧，没有新增中间帧。发丝轮廓、蝴蝶结、金色装饰和衣物阴影在帧间仍有少量变化；三个左向循环同时镜像头饰等不对称细节，不能保证跨方向的装饰侧别完全一致。技术检查通过不等于美术已经由用户验收。

## 项目目录

以下相对路径均位于 `C:\Projects\Personal\AIFriendsNext`：

| 用途 | 路径 |
| --- | --- |
| 圣诞原待机 | `assets/characters/xiaomian/character_pack_v03/christmas_v1/idle.png` |
| 运行表情 | `assets/characters/xiaomian/christmas_comfyui_v1/` |
| 运行行走 | `assets/characters/xiaomian/character_pack_v03/christmas_v1/walk_8dir_v1/` |
| 表情源、遮罩和生成记录 | `output/character-resources/christmas_expressions_v1/` |
| 步行原图、提示词与处理记录 | `output/character-resources/christmas_walk_png_v1/` |
| 当前最终步行源包 | `output/character-resources/christmas_walk_png_v1/final/frames/` |
| 运行检查记录 | `build/christmas-runtime-verification.json` |

实际安装和验收状态统一记录在步行源目录的 `production-summary.json`。源清单保留导出时的状态和哈希，运行清单登记导入来源。命名和方向对应见 [八方向行走说明](CHARACTER_WALK_8DIR.md)。

## 编译和启动

本轮已编译并启动。以后需要重新编译时，先退出桌宠，在 PowerShell 执行：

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

WPF 控制中心本次没有改动，继续使用已有构建。只启动时执行：

```powershell
Set-Location -LiteralPath "C:\Projects\Personal\AIFriendsNext\build\characterpack-ninja-validation\bin\Debug"
.\AIFriendsCharacterHost.exe
```

当前包已同步到运行目录。仅调整资源、没有重新链接主程序时，可核验并重新同步同一包：

```powershell
Set-Location -LiteralPath "C:\Projects\Personal\AIFriendsNext"
& "C:\Users\13959\.cache\codex-runtimes\codex-primary-runtime\dependencies\python\python.exe" `
  .\scripts\import-christmas-assets.py `
  --walk .\output\character-resources\christmas_walk_png_v1\final\frames `
  --runtime-root .\build\characterpack-ninja-validation\bin\Debug
```

导入脚本会先核验完整 11 张表情和 64 张行走图；相同内容重复运行不覆盖文件，发现目标被修改则停止。后续返工需保留旧包、重新登记来源，再同步新版本。

## 本轮验证

- 主程序编译成功；动画测试 **1937 项检查，0 失败**；外观切换设置测试通过。
- 生产 WIC/Direct2D 渲染器覆盖奶油、冬装、圣诞：**216 次动画帧选择、294 次渲染、1296 项断言，0 失败**；包括真实 PNG 加载、缺帧/坏帧停用、跨服装不借图、表情与换装重载。
- 圣诞步行结构核验 64 帧、8 个完整方向，0 错误、0 警告；原待机、表情 alpha 和遮罩外像素核验通过。
- 已查看五个原方向的最终联系表、表情对照以及白/灰/深色背景下与原立绘的颜色对照。
- 实际桌宠从冬装切到圣诞，接受全部 8 个方向和 11 种表情播放指令，最后恢复自动表情。声音和漫游参数值保持一致。

本轮未调用真实聊天服务或试听 TTS 音频。编译测试目标时，旧三维测试的宽字符转窄字符代码仍报告一条 C4244 警告，未影响编译与测试通过。
