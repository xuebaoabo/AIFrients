# 表情优先模式

> 2026-09-18 更新：奶油针织、温暖冬装、圣诞心意已各扩展到 **28 种静态表情**，新增 51 张图片，桌面和悬浮模式共用。主程序与日常 Release 目录已更新，技术检查通过，用户美术验收待完成。请看 [28 种表情使用说明](CHARACTER_EXPRESSIONS_V2.md)。下文保留原 11 种表情的来源与历史记录。

当前奶油针织、温暖冬装和圣诞心意均使用各自的 11 种表情（含原待机），聊天和互动以表情反馈为主，移动时播放八方向 PNG 步行。制作、接入与运行记录见 [冬装使用说明](CHARACTER_WINTER.md) 和 [圣诞心意说明](CHARACTER_CHRISTMAS.md)。奶油与冬装已由用户验收，圣诞等待用户查看实际效果。

用户查看 B01～B06 的运行效果后，选择先做好聊天中的表情反馈。B01～B06 的走路、转身、整图眨眼和整图口型动画不再注册，也不在控制中心提供播放入口。51 张原始 PNG 仍保留，后续是否返工由实际需要决定。

2026-09-12 已按“表情＋八方向行走”接入本轮新制作的 64 张 PNG，详见 [八方向行走说明](CHARACTER_WALK_8DIR.md)。选择奶油针织后，在 **八方向行走** 中点击方向可直接试播；停止后恢复表情。旧 B01～B06 动画不会因此恢复。

## 先看表情

1. 关闭旧程序，启动新编译的主程序。
2. 打开控制中心 → **角色与外观**，将外观切换为 **奶油针织**、**温暖冬装** 或 **圣诞心意**。
3. 在 **预览表情** 下拉框选择表情，再点 **▷ 在桌面预览**。
4. 点击 **恢复自动表情**，让角色继续跟随聊天和互动变化。

主入口提供表情和这三套外观的八方向行走。奶油针织原有静态姿势和特效保留在默认折叠的 **可选姿势与高级设置** 中，供需要时单独查看。

## 11 种表情与图片来源

奶油针织待机图使用 `assets/characters/xiaomian/character_pack_v03/cream_knit_v1/idle.png`；其余 10 种表情使用已由用户确认的 `assets/characters/xiaomian/cream_knit_comfyui_v1/` 下的同名 PNG。2026-09-12 恢复奶油针织外观时继续使用这套表情，没有重新生成或覆盖图片。

2026-09-13 温暖冬装新增独立表情：待机使用原来的 `assets/characters/xiaomian/character_pack_v03/winter_v1/idle.png`，其余 10 种来自 `assets/characters/xiaomian/winter_comfyui_v1/`。本地 ComfyUI 仅制作眼睛、眉眼和嘴部变化，再在羽化五官遮罩内合成；遮罩外的 RGBA 和整张图的 alpha 与原立绘逐像素一致。衣服、围巾、身体比例和画布位置保持原图。文件名和功能与下表一致。

同日圣诞心意也已完成并接入：待机保持 `assets/characters/xiaomian/character_pack_v03/christmas_v1/idle.png`，其余 10 种使用 `assets/characters/xiaomian/christmas_comfyui_v1/`。使用本套五官坐标、遮罩与原图制作，同样保持遮罩外 RGBA 和完整 alpha，原服装与画布位置不变。

| 表情 | 图片 | 常见用途 |
| --- | --- | --- |
| 待机 Idle | `idle.png` | 普通回答、没有明确情绪时 |
| 微笑 Smile | `smile.png` | 欢迎、安慰、摸头反馈 |
| 开心 Happy | `happy.png` | 庆祝、鼓励、成功消息 |
| 害羞 Shy | `shy.png` | 明确的亲昵或害羞表达、摸头反馈 |
| 思考 Thinking | `thinking.png` | 已提交消息，等待回复 |
| 惊讶 Surprised | `surprised.png` | 明确惊讶的回复 |
| 难过 Sad | `sad.png` | 难过、委屈、失落等共情回复 |
| 困倦 Sleepy | `sleepy.png` | 晚安、困倦、安静休息 |
| 俏皮 Wink | `wink.png` | 玩笑、明确眨眼请求 |
| 期待 Starry | `starry.png` | 期待、星星眼请求 |
| 疑惑 Curious | `question.png` | 好奇、澄清问题、疑惑请求 |

奶油针织后 5 种原来属于姿势素材，现在也作为常用表情使用。三套外观的表情都是静态整图，并非可独立变形的五官模型。

软萌睡衣、学院时光、未来偶像仍使用各自的默认立绘作为缺失表情的回退，保持当前服装。经典小棉也保持自己的素材：难过/疑惑回退到思考，困倦回退到待机，俏皮回退到微笑，期待回退到开心。

## 聊天和互动

- 欢迎、休息、唤醒及普通互动以表情反馈为主，不再自动换成一套全身动作。
- 提交消息后显示思考；回复完成后根据回复文字选择表情。普通回答没有明确线索时保持待机。
- 如果该条回复有真实 TTS 播放，播放期间保持对应回复表情，不切换口型图片。结束、失败或取消后恢复正常状态。
- 摸头继续使用微笑/害羞反馈，已有特效开关继续生效。

可以直接发送以下短请求检查互动反馈：**“眨个眼” “星星眼” “疑惑的表情” “难过的表情” “困一点的表情”**。这些是明确请求；在较长句子里仅仅提到相关词语，不保证会触发同一互动。

回复表情采用有限的本地词表和否定判断，不需要额外模型请求，也不代表通用的情绪理解。它只检查回复文字的前 2048 个字符。例如：

| 回复示例 | 表情规则 |
| --- | --- |
| “不开心也没关系，我会陪你慢慢来。” | 难过，不因包含“开心”而笑 |
| “开心不起来的时候，不必勉强自己。” | 难过 |
| “听起来你很难过，抱抱你。之后会开心起来的。” | 共情优先于鼓励词，显示难过 |
| “抱抱你，辛苦了，我们慢慢来。” | 微笑，不把安慰直接当作害羞 |
| “没什么意外，一切照常。” / “我不惊讶。” | 不触发惊讶 |
| “晚安，今晚睡个好觉。” | 困倦 |
| “开个玩笑，逗你一下。” | 俏皮 |
| “好期待明天的旅行！” | 期待 |
| “你想先选哪一个？” | 疑惑/好奇 |

## 编译和运行

先退出正在运行的主程序与控制中心。在 PowerShell 整段执行：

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

以后只运行、不编译：

```powershell
Set-Location -LiteralPath "C:\Projects\Personal\AIFriendsNext\build\characterpack-ninja-validation\bin\Debug"
.\AIFriendsCharacterHost.exe
```

## 保留内容与验证状态

2026-09-13 圣诞接入后，主程序编译通过；资源定义与动画检查 1937 项、三套外观生产渲染的 1296 项断言均为 0 失败，外观切换设置测试通过。实际桌宠已从冬装切到圣诞，接受八方向与全部 11 种表情指令，最后恢复自动表情；声音与漫游值保持一致。记录见 `build/christmas-runtime-verification.json`。已接受的奶油和冬装 152 张相关图片哈希不变。

2026-09-13 冬装接入后，主程序重新编译通过；资源定义与动画检查 1781 项、生产渲染检查 865 项断言均为 0 失败，外观切换设置测试通过。实际桌宠已切换到温暖冬装，八个行走方向和 11 种表情的播放指令全部接受，随后恢复自动表情；切换前后的声音和漫游设置值一致。WPF 页面本次没有修改，沿用已有构建。用户随后查看实际效果，已确认冬装验收通过。

原来的 TTS 引擎、模型路径、声音选择和语音设置保持不变；本次只调整视觉表现。B01～B06 的原图、来源清单和导入核验脚本仍保留，没有删除或重画图片。旧动画体验的操作和测试记录见 [历史接入说明](CREAM_KNIT_FULL51_RUNTIME.md)，其中的播放入口不适用于当前版本。

此前表情优先模式接入时，主程序已完整重新编译，控制中心编译 0 警告、0 错误。表情匹配、语音期间的表情保持、旧资源保留与静态表情渲染检查均通过；控制中心完成 26 项离屏检查，0 绑定错误。历史验证记录见 [资源状态说明](CHARACTER_PACK_V03.md)。

本次没有向真实对话服务发送测试消息，也没有在实际音频设备上听音验收；请用你现有的聊天和声音配置体验。
