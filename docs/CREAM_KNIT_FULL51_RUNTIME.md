# 奶油针织 B01～B06 使用说明

> **历史说明：当前版本已改为表情优先。** 用户查看动画效果后选择关闭新增的走路、转身、整图眨眼和整图口型；B01～B06 的 51 张原图保留，但不再注册为奶油针织运行时动画，控制中心也不再提供本页所述的播放入口。请按 [当前表情使用说明](CHARACTER_EXPRESSIONS.md) 运行和检查。原 TTS 引擎与语音设置保持不变，说话期间保持回复表情。
>
> 下文保留上一版的接入、操作和验证记录；其功能状态与测试统计均属于历史版本，不能作为当前表情模式的验收结果。

已将你提供的 51 张 PNG 全部接入奶油针织主题，保留原图，不以先前的返修建议阻止使用。原有 55 张 CharacterPack 图片和 TTS 设置保留；查看效果后再决定哪些图需要调整。

## 先运行

关闭已运行的主程序与控制中心，在 PowerShell 执行：

```powershell
Set-Location -LiteralPath "C:\Projects\Personal\AIFriendsNext\build\characterpack-ninja-validation\bin\Debug"
.\AIFriendsCharacterHost.exe
```

## 查看新增效果

1. 打开控制中心，进入“角色与外观”，把“角色外观”选为“奶油针织”。选择立即生效；点击保存可保留下次启动的外观。
2. 在“动作与表情”中，使用“预览连续动作”选择动作，再点击“播放动作”。可以依次查看自然眨眼、向左走路、向右走路、顺时针转身、逆时针转身、全部口型轮播。
3. 使用“预览单个口型”选择 MBP、AA、E、I、O、U、FV、SZ、SH、L，再点击“查看口型”，可停留在单张图上检查。
4. 点击“停止预览并恢复自动状态”或“恢复自动状态”，回到日常表现。新消息、切换外观、选择表情或姿势也会结束动画/口型预览。

手动预览期间暂停自动漫游，因此走路预览是在当前位置检查步态。连续动作循环播放，单个口型保持显示；不会因等待几秒就退出。口型轮播用于查看全部图片，不会播放语音。其它服装主题暂不显示这批动画和口型入口。

## 日常运行行为

| 情况 | 当前效果 |
| --- | --- |
| 空闲 | 自动播放一次约 200 毫秒的眨眼。手动眨眼预览每次动作之间另留约 900 毫秒睁眼间隔 |
| 自动漫游 | 先转向行走方向，再移动并循环播放 01～08 帧；停止后转回正面 |
| 走路节奏 | 默认每帧 120 毫秒；“高级动作设置”里的行走帧时长可以覆盖默认节奏 |
| 转身节奏 | 每帧 55 毫秒；23 张新转身图加原有正面图构成完整循环 |
| 真实 TTS 播放 | 保留原有声音引擎与配置；按实际播放音量，在 MBP、I、O、AA 之间切换基础开合 |
| 欢迎、休息、互动手势 | 静态姿势优先于自动动画，继续使用已有场景规则 |

自动口型需要开启“启用互动姿势”。当前使用实际 PCM 播放音量的 RMS 驱动开合，没有音素时间轴，因此还不是精确的逐音素对口型。全部 10 张口型都能通过手动预览检查；轮播速度不代表真实发音时长。

新图以原始整张图片切换，帧间的位置、衣服、头发或步态差异会直接出现在播放中。此前的 [静态检查报告](cream-knit-full51-review/README_zh.md) 可作为对照；是否返工以你看过效果后的决定为准。

## 需要重新编译时

关闭主程序与控制中心，在 PowerShell 整段执行：

```powershell
Set-Location -LiteralPath "C:\Projects\Personal\AIFriendsNext"

python .\build\run-clean-env.py --msvc `
  "C:\Program Files\CMake\bin\cmake.exe" `
  --build "C:\Projects\Personal\AIFriendsNext\build\characterpack-ninja-validation" `
  --target AIFriendsCharacterHost --parallel 4

if ($LASTEXITCODE -ne 0) { throw "主程序编译失败" }

python .\build\wpf-offline-build.py

if ($LASTEXITCODE -ne 0) { throw "控制中心编译失败" }

Set-Location -LiteralPath "C:\Projects\Personal\AIFriendsNext\build\characterpack-ninja-validation\bin\Debug"
.\AIFriendsCharacterHost.exe
```

## 本次验证

主程序编译通过，WPF 编译 0 警告、0 错误。动画控制测试 244 条断言通过，视觉状态和 PCM 播放测试通过；使用编译输出资源的渲染检查完成 7 外观、2052 组合、135 次帧选择、2233 次渲染、2832 条断言，0 失败。控制中心 13 项离屏检查通过，0 绑定错误。

这次没有向真实对话服务发消息，也没有在实际音频设备上听音验收。资源和程序已具备运行预览条件，美术连续性由实际观看评估。
