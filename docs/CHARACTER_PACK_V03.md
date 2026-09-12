# 角色资源扩展 V0.3：当前为表情优先

用户试用 B01～B06 后，认为连续动作效果不理想，已选择先做好聊天和互动表情。原 CharacterPack 的 55 张 PNG 与新增 51 张 PNG 均保留原图；当前奶油针织不注册新增走路、转身、整图眨眼和整图口型动画，也不显示相关播放入口。现有 TTS 引擎和语音配置保持不变。

指定目录的编译、运行命令及可直接尝试的聊天请求见 [表情使用说明](CHARACTER_EXPRESSIONS.md)。

用户随后明确只扩展八方向走路，其余围绕表情。对应的移动控制与独立 PNG 入口已经接入并验证，但新的 64 帧步行美术尚未制作；详见 [八方向行走当前状态](CHARACTER_WALK_8DIR.md)。下方表情版本的完整渲染数字是此前验证记录，本轮追加检查见该说明。

## 当前入口与功能

控制中心 → **角色与外观** → **奶油针织** → **预览表情**，可以查看待机、微笑、开心、害羞、思考、惊讶、难过、困倦、俏皮、期待、疑惑共 11 种表情。点击 **恢复自动表情** 后，表情随聊天和互动变化。

原有静态姿势和 8 种特效保留在默认折叠的 **可选姿势与高级设置** 内。普通欢迎、休息、唤醒和互动转为表情反馈；高级预览仍可单独检查原有静态图片。

| 范围 | 当前实现与限制 |
| --- | --- |
| 聊天表情 | 回复使用有限本地词表选择表情；没有明确线索时保持待机。难过/共情优先于同一句中的鼓励词，安慰“抱抱”使用微笑，处理常见否定；不声称具备通用语义理解 |
| 思考状态 | 提交消息后沿用真实的 Thinking 状态；没有新增录音或搜索服务 |
| 真实语音 | 实际 TTS 播放时保持该条回复的表情；结束、失败或取消后恢复。视觉上不再根据 PCM 音量切换整图口型，原来的 TTS 引擎、模型和声音设置继续使用 |
| 互动 | 摸头继续微笑/害羞反馈；可发送“眨个眼”“星星眼”“疑惑的表情”“难过的表情”“困一点的表情”等明确短请求 |
| 待机与动作 | 奶油针织的 B01～B06 动画停用；浮动桌宠已接入八方向步行控制，等待新图，每个方向须完整可加载才启用。经典小棉保持自己的原有素材能力 |
| 主题皮肤 | 保留 7 个外观、实时切换、保存、重载和同主题回退；5 个其它服装主题缺少的表情仍使用各自默认立绘，不换成奶油针织图片 |
| UI 配套 | 保留控制中心头像、品牌横幅、隐私插画，首次启动插画和回复气泡头像；真实文字、按钮与进度由控件显示 |
| 特效 | 保留脸红、汗滴、爱心、生气、困意、闪光、思绪、眼泪，以及已有开关；图片内原先画入的图标仍属于图片内容 |

## 表情资源映射

奶油针织基础 6 种表情使用 `idle.png`、`smile.png`、`happy.png`、`shy.png`、`thinking.png`、`surprised.png`。本次将原有 `sad.png`、`sleepy.png`、`wink.png`、`starry.png`、`question.png` 同时登记为难过、困倦、俏皮、期待和疑惑表情，没有新增生图。

这些文件位于 `assets/characters/xiaomian/character_pack_v03/cream_knit_v1/`。经典小棉的新增表情回退仍使用自身资源：难过/疑惑→思考，困倦→待机，俏皮→微笑，期待→开心。其它 5 个服装主题的 11 种表情入口均回退到本主题 `idle.png`。

`CharacterAppearanceCatalog.h` 和 `CharacterDefinition.cpp` 定义外观与图片映射；`CharacterExpression.h` 表示常用表情，`CharacterVisualState.h` 继续单独表示可选姿势和特效。视觉控制不替代对话业务状态。

## 保留的原图与核验

原 CharacterPack 白名单包含 55 张 PNG、53 个唯一来源；来源哈希及原始能力记录在 `assets/characters/xiaomian/character_pack_v03/manifest.json`。

B01～B06 包含 2 张眼部、10 张口型、23 张转身和 16 张走路图，仍位于奶油针织目录下的 `blink`、`mouth`、`turn`、`walk` 子目录。来源映射记录在同目录的 `full51_manifest.json`。保留文件不代表在当前版本播放这些动画，也不代表美术已通过验收；更早的 26 张生成包没有混入。

可单独核验原图：

```powershell
Set-Location -LiteralPath "C:\Projects\Personal\AIFriendsNext"
python .\scripts\import-character-pack.py --verify
python .\scripts\import-cream-full51.py --verify
```

## 验证与历史记录

本次表情优先版本完成以下验证：

- 原生主程序完整重新编译通过；WPF 控制中心编译通过，0 警告、0 错误。
- 表情推断通过 30 个回复样例和 5 种新增表情的生命周期检查，覆盖否定、安慰优先级、问句、反应及回落。
- 表情展示测试 63 项检查、0 失败，覆盖聊天、实际语音事件期间的表情保持与互动反馈；原有 `CharacterVisualTests` 通过。
- 资源动画测试 287 项检查、0 失败：确认 51 张实验图片仍保留，奶油针织默认没有注册动画片段。
- 使用编译输出资源完成 GPU 渲染检查：7 个外观、3762 种组合、28 次经典外观动画帧选择、3841 次渲染、4358 条断言，0 失败；覆盖新增后的全部 11 种表情。
- WPF 控制中心完成 26 项离屏检查，0 绑定错误。

尚未向真实对话服务发送测试消息，也未进行实际设备听音验收。自动检查验证程序行为与资源可加载性，实际表情的视觉质量仍需用户体验。

开发备注：本轮同时修复本机 CMake/Ninja 对本地化 MSVC `showIncludes` 输出的头文件依赖识别，通过保留原始编码的前缀探测（`ENCODING NONE`）避免中文资源输出解析错误。随后重新构建 95 个文件，确认目标对象记录了 69 个头文件依赖，并通过仅修改头文件的 dry-run 确认应用、渲染器和视觉控制器会重新编译。

[B01～B06 历史接入说明](CREAM_KNIT_FULL51_RUNTIME.md) 保留上一版动画操作及测试记录。[51 张静态审查报告](cream-knit-full51-review/README_zh.md) 保留来源命名和返修建议。它们不代表当前表情模式需要继续补全动作；后续优先补哪些表情，由实际使用效果决定。

原 CharacterPack 的首次启动、回复气泡与设置页面沿用已有实现。历史验证中，`DistributionTests` 有一项要求默认内置语音模型目录，而工作区已有逻辑允许首次安装选择外部模型并默认留空；没有为消除该历史失败而回退用户的 TTS 模型设置。

## 原 CharacterPack 预览

以下是原资源接入时的离屏预览，仅展示原有图片与 UI，不包含当前新版表情菜单，也不是动画效果验收。控制中心预览使用假数据。

![七套外观](images/character-pack-v03/appearances.png)

![姿势与特效示例](images/character-pack-v03/poses-effects.png)

[控制中心常规页](images/character-pack-v03/control-center-general.png) · [控制中心隐私页](images/character-pack-v03/control-center-privacy.png)

[首次启动欢迎页](images/character-pack-v03/first-run-welcome.png) · [隐私页](images/character-pack-v03/first-run-privacy.png) · [模型加载页](images/character-pack-v03/first-run-loading.png) · [完成页](images/character-pack-v03/first-run-complete.png)
