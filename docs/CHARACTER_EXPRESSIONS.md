# 表情优先模式

用户查看 B01～B06 的运行效果后，选择先做好聊天中的表情反馈。当前奶油针织外观使用 11 种已有表情：新增的走路、转身、整图眨眼和整图口型动画不再注册，也不在控制中心提供播放入口。51 张原始 PNG 仍保留，后续是否返工由实际需要决定。

后续已按“表情＋八方向行走”接入独立步行资源入口，详见 [八方向行走说明](CHARACTER_WALK_8DIR.md)。新步行图尚未制作，目前奶油针织仍以这些表情运行；旧 B01～B06 动画不会因此恢复。

## 先看表情

1. 关闭旧程序，启动新编译的主程序。
2. 打开控制中心 → **角色与外观**，将外观切换为 **奶油针织**。
3. 在 **预览表情** 下拉框选择表情，再点 **▷ 在桌面预览**。
4. 点击 **恢复自动表情**，让角色继续跟随聊天和互动变化。

主入口只列出表情。原有静态姿势和特效保留在默认折叠的 **可选姿势与高级设置** 中，供需要时单独查看。

## 11 种表情与图片来源

以下图片均位于 `assets/characters/xiaomian/character_pack_v03/cream_knit_v1/`，来自原有 CharacterPack；本次没有生成新图。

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

后 5 种原来属于姿势素材，现在也作为常用表情使用。它们仍是静态整图，并非可独立变形的五官模型。

温暖冬装、软萌睡衣、学院时光、圣诞心意、未来偶像仍使用各自的默认立绘作为缺失表情的回退，保持当前服装。经典小棉也保持自己的素材：难过/疑惑回退到思考，困倦回退到待机，俏皮回退到微笑，期待回退到开心。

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

原来的 TTS 引擎、模型路径、声音选择和语音设置保持不变；本次只调整视觉表现。B01～B06 的原图、来源清单和导入核验脚本仍保留，没有删除或重画图片。旧动画体验的操作和测试记录见 [历史接入说明](CREAM_KNIT_FULL51_RUNTIME.md)，其中的播放入口不适用于当前版本。

主程序已完整重新编译，控制中心编译 0 警告、0 错误。表情匹配、语音期间的表情保持、旧资源保留与静态表情渲染检查均通过；控制中心完成 26 项离屏检查，0 绑定错误。详细验证记录见 [资源状态说明](CHARACTER_PACK_V03.md)。

本次没有向真实对话服务发送测试消息，也没有在实际音频设备上听音验收；请用你现有的聊天和声音配置体验。
