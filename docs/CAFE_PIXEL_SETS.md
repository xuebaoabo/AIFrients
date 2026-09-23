# 咖啡店员像素套装

**版本说明：本文件保留 2026-09-23 历史初版的素材、渲染流程和验收记录。** 2026-09-24 已完成以用户上传原图为唯一母图的 v2 源修订，并覆盖当前运行包；运行 ID 仍为 `cafe_pixel_detailed_v1` / `cafe_pixel_simple_v1`。两张上传原图逐字节锁定并直接作为咖啡待机图，没有改动用户选定的腿型、比例和站姿。

当前选定源素材：[细腻版 v2](../output/character-resources/cafe_pixel_detailed_v2/selection.json)、[简约版 v2](../output/character-resources/cafe_pixel_simple_v2/selection.json)。本次连同另外七主题共 **16 套已完成安装和 Release 部署**；当前流程、验收数字和综合预览见 [像素主题扩展](PIXEL_THEME_EXPANSION.md)，综合回执见 [delivery-verification.json](../build/pixel-theme-expansion/delivery-verification.json)。咖啡旧运行资源已备份到安装回执同目录的 [before/](../build/pixel-theme-expansion/install-f8649fa1cd1c4eaab81e81c24347236e/before/)。

用户选择同时制作细腻、简约两种像素风，统一为咖啡店店员主题；范围为每套 **11 种表情、八方向行走并接入桌宠**。白衬衣、焦糖围裙、棕色格纹裙、奶白袜和棕色玛丽珍鞋，保留小棉的棕色长卷发和棕眼。

## 使用入口

重新启动日常 Release 后，在 **角色与外观 → 角色外观** 选择：

- **咖啡店员 · 细腻像素**：`cafe_pixel_detailed_v1`
- **咖啡店员 · 简约像素**：`cafe_pixel_simple_v1`

表情预览提供自然、微笑、开心、害羞、思考、惊讶、难过、困倦、俏皮眨眼、期待星星眼、疑惑。八方向面板可以分别播放，停止后恢复角色表情；自动漫游沿用原有开关。这里的 11 种表情是静态状态，不表示逐帧眨眼或口型同步动画。

[历史初版两版对比预览](../output/character-resources/cafe_pixel_preview/index.html) 保留供对照；当前修订版请使用 [16 套综合预览](../output/character-resources/pixel_theme_preview/index.html)，可选择表情、方向、暂停和逐帧查看，并切换背景。它是素材预览，不是实际桌面截图。

## 初版素材与来源（归档）

| 每套内容 | 规格 |
| --- | --- |
| 11 张表情 | 1024×1536，真正透明 RGBA PNG |
| 8 张方向图集 | 1448×1086，视觉按 4 列×2 行排列；通常每格 362×543，返工图按透明间隙记录独立帧矩形 |
| 64 个步行帧 | 每方向 8 帧，按行播放，每圈 1420 毫秒 |

两套共 22 张表情、16 张图集、128 个步行帧。所有图片使用 **内置 imagegen** 生成；选定 PNG 按原始字节保存和安装，没有用程序绘图、补帧、重绘或重新采样原文件。

完整生成提示词、精确原图选择及原始候选位于：

- [细腻版选择清单与提示词路径](../output/character-resources/cafe_pixel_detailed_v1/selection.json)
- [简约版选择清单与提示词路径](../output/character-resources/cafe_pixel_simple_v1/selection.json)

选择清单中的每一项都记录对应 `source` 和 `prompt`。旧候选保留，未选入运行包。画风参考来自先前两张已确认的像素试作图，咖啡制服先生成独立 idle，再以该 idle 生成其余表情和行走。

运行资源分别在：

- `assets/characters/xiaomian/cafe_pixel_detailed_v1/`
- `assets/characters/xiaomian/cafe_pixel_simple_v1/`

每个 `manifest.json` 记录原图、提示词、运行 PNG、布局和 C++ 布局头文件的 SHA-256。打包要求 `ready_for_packaging: true`、完整 11 表情和八方向，并拒绝覆盖不同的已有 PNG 或清单。

## 初版渲染与检查（归档）

运行时直接读取图集的对应帧区域，同一方向共享纹理。两张细腻版斜前方返工图未严格落在等分格子中，因此使用明确的帧矩形，避免裁到鞋底或邻帧头发；打包检查每个可见像素恰好属于一帧。新外观使用最近邻缩放。原图的非显示 RGB 中可能有背景颜色，但 alpha 为零的部分不参与合成；检查以实际透明合成和 alpha 数据为准。

图集每个方向使用统一的等比缩放，参照本套 idle 的主体高度；各帧通过显示位置校准脚底。此校准仅调整渲染矩形，不修改 PNG。浏览器预览和 `CafePixelAtlasLayout.h` 由同一份测量生成。打包同时验证图集、idle 和编译布局的一致性，避免换图后仍使用旧裁切或比例。

部分初稿曾出现高抬腿、步相重复或中途转错方向，已分别返工并在选择清单中固定版本。最终仍保留少量 AI 逐帧生成带来的发梢、衣摆及明暗变化。细腻版斜前方的部分落脚相位仍较相似，虽有经过和换脚迹象，循环仍偏僵硬；本次作为可运行初版供用户实看，不宣称自然完整两步循环已经通过最终美术验收，也不宣称手工像素逐点对齐或完全无缝。

内部较细的情绪语义会回退至本套 11 张表情，界面只列出实际制作的 11 种。新外观不注册其他服装的姿势或贴纸。

## 初版重建顺序（历史流程）

以下为旧 v1 源的历史流程，不用于覆盖当前 v2 修订。当前 16 套重建、安装和验证统一使用 [像素主题扩展中的流程](PIXEL_THEME_EXPANSION.md#重建与验证流程)。

1. 完成源素材和 `selection.json` 的视觉审核。
2. 使用带 Pillow 的 Python 执行 `scripts/prepare-cafe-pixel-preview.py --write-header`，同步预览和编译布局。
3. 分别执行 `scripts/package-cafe-pixel-assets.py --pack cafe_pixel_detailed_v1 --install` 和 `--pack cafe_pixel_simple_v1 --install`。
4. 编译 Host 及测试目标，将新增资产同步到运行目录；源或布局变更后必须重新编译。
5. 运行 `AIFriendsCharacterPackRenderTests.exe <部署根目录> --cafe-pixel-assets`。该模式要求真实包的全部表情和方向可解码，缺图回退也视为失败。

2026-09-23 初版历史验收：两套已安装并同步日常 Release，38 个运行 PNG 与原始选择及部署目录逐字节一致，两份 manifest 均绑定最终编译布局。Release Host 构建成功；动画测试 2844 项通过，设置与界面元数据测试通过。日常运行目录的真实资源完成 22 表情、128 帧选择、169 次 Direct2D 渲染、735 项断言，0 失败。打包保护测试 7 项通过。程序验证不代替用户对步态和画风的最终判断。

初版历史验证记录见 `build/cafe-pixel-qa/delivery.json`；实际测试输出在同目录保留。初版交付没有更改用户当前外观、声音或漫游偏好。当前修订的轻微发饰、衣摆与步相差异见各包 `visual-review.md`，不宣称完美自然步态。
