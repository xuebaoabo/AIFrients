# 28 种静态表情

2026-09-18：奶油针织、温暖冬装、圣诞心意各保留原有 11 种表情，新增 17 种，共 28 种。桌面和悬浮模式共用表情资源与聊天反馈；生活场景视频是后续独立阶段。

当前状态：51 张新增素材已生成、完成助手视觉检查并导入；Debug 与 Release 主程序编译通过，日常启动目录已更新。控制中心列表遗漏修正后，用户已确认验证通过。本轮后续进入桌面生活视频小样阶段，现有表情保持不变。

2026-09-18 控制中心修正：此前主程序已提供 28 种表情，但 WPF 页面仍用旧 11 项白名单筛选，导致重新编译后预览列表依旧缺少新增项。现已增加原生表情分类元数据，控制中心据此展示，并兼容此前不带分类的 28 项列表。新增界面状态回归覆盖完整列表、刷新保留选择、预览指令与旧版兼容，72 项设置／语音／列表状态检查通过。主程序和 WPF 控制中心的日常 Release 文件均已更新。

## 使用方法

通过项目原有的 **启动 AI Friends.cmd** 打开程序，进入控制中心 → **角色与外观**，选择上述三套外观之一。在 **预览表情** 中选择表情，点击 **▷ 在桌面预览**；结束后点击 **恢复自动表情**。

新增表情：大笑、兴奋、得意、松口气、感动、担心、尴尬、鼓嘴、生气、坚定、认真、怀疑、无聊、疲惫、泪眼、坏笑、无语。

聊天可使用明确短请求，例如 **“做个生气的表情” “鼓嘴” “认真一点” “给我看看泪眼的表情”**。需要开启“互动表情反馈”；请求在该条聊天回复完成后显示，若有真实 TTS 播放则在播放期间保持。普通回复继续按本地文字规则选择表情。推断会避开引用、假设和否定；生气、怀疑等情绪要求明确的角色自述，不代表通用的情绪理解。

其他外观继续使用自身已有图片作为回退，不会因为缺少新图而切换服装。原来的 11 张表情和步行图片保持不变。

## 制作与资源

新增运行资源目录：

- `assets/characters/xiaomian/cream_knit_expressions_v2/`
- `assets/characters/xiaomian/winter_expressions_v2/`
- `assets/characters/xiaomian/christmas_expressions_v2/`

每个目录仅新增 17 张透明 PNG 与来源清单。待机和原有 10 种表情仍走原路径，不以复制图片凑足 28 种。

生成使用本地 ComfyUI、Qwen Image Edit 2511 INT8 与 Lightning 4 步工作流。各服装使用自己的原始立绘，面部局部合成保留整张图的透明通道及遮罩外像素。眉毛和张嘴形状需要完整覆盖旧、新五官区域；小样发现的双眉与嘴沿衰减通过修正局部遮罩处理，模型原始输出和旧合成结果保留可追溯。

候选与工作流位于 `output/character-resources/<style>_expressions_v2/batches/expansion_20260917/`，其中 `<style>` 为 `cream_knit`、`winter` 或 `christmas`。生成、收集、重新合成及审核导入命令见 [制作工具说明](comfyui-expressions-v2/README.md)。

`expression-preview.png` 是面部对照，`desktop-preview.png` 是缩小后的整身对照；`desktop-white.png` 与 `desktop-dark.png` 是另行检查的 192×288 浅深背景预览。它们是离线素材预览，不是实际桌面截图。技术检查与助手的看图记录不等于用户已完成美术验收。

“无聊／疲惫”等克制表情在小尺寸下主要靠眉眼和嘴形区分；奶油、冬装的“无语”偏向轻微语塞或委屈，未完全达到提示词设想的半闭眼效果。这些差异已记入审核记录，后续可按实际喜好精修。

## 程序变化

- 统一 28 种表情的 ID、中文标签及缺图回退，预览列表从同一目录产生。
- 新增明确表情请求和回复文字匹配，沿用现有聊天、TTS 与六秒反应状态。
- 桌面与悬浮模式使用同一表情选择和透明 PNG 渲染路径。
- 同一路径的回退图片共享已加载纹理，避免无扩展素材的外观重复加载相同大图。

日常启动入口使用的 `build/bin/Release/AIFriendsCharacterHost.exe` 及 51 张新增图片已经同步更新并核对哈希。原程序备份保存在 `build/expressions-v2-release-deployment/AIFriendsCharacterHost.before.exe`；没有改动已保存的声音、漫游或外观设置。

自行构建时同时编译主程序和控制中心即可，以下现有命令有效。构建前退出旧主程序与控制中心，运行新的 Release 输出：

```powershell
cmake --build "C:\Projects\Personal\AIFriendsNext\build" --config Release --target AIFriendsCharacterHost AIFriendsControlCenter --parallel 4
if ($LASTEXITCODE -ne 0) { throw "构建失败，请先查看错误信息。" }

Start-Process -FilePath 'C:\Projects\Personal\AIFriendsNext\build\bin\Release\AIFriendsCharacterHost.exe' `
    -WorkingDirectory 'C:\Projects\Personal\AIFriendsNext\build\bin\Release'
```

## 验证记录

- 原有 33 张表情文件的 SHA-256 全部保持不变。
- 51 张新增 PNG 均为 1024×1536 RGBA；原图 alpha、修正遮罩外像素、来源与输出哈希检查通过。
- 回复推断 60 个案例及 5 项生命周期检查通过；互动视觉测试通过；表情呈现 238 项检查，0 失败。
- 资源与动画绑定 2322 项检查，0 失败。
- 生产 WIC/Direct2D 渲染测试：9604 个姿势／特效／表情组合、308 次动画帧选择、8 套外观的 240 次桌面渲染，共 10439 次渲染、12496 项断言，0 失败。使用隐藏测试窗口，没有改变用户桌面。
- 导入与重新合成工具完成缺图、哈希失效、覆盖冲突、故障回滚和并发保护等隔离测试；三套真实候选均通过完整导入校验。
- 本轮没有向真实聊天服务发送测试消息，也没有试听真实 TTS；上述聊天和语音保持结果来自本地行为测试。

本机沙箱下的 Visual Studio/MSBuild 文件跟踪器返回权限错误，因此 Release 使用独立的 `build/expressions-v2-release` Ninja 目录完成构建，再将经哈希核对的 Release 主程序同步到日常目录。没有修改 Visual Studio 工程或全局编译设置。

## 后续阶段

接下来再制作桌面生活视频的虚拟、写实短样，验证固定人物、房间、服装和片段衔接，然后增加独立互动面板与视频播放器。完整范围见 [双风格桌面生活方案](CHARACTER_EXPERIENCE_EXPANSION.md)。
