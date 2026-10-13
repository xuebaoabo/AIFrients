# 小棉 · Image 2 全身步态 v2

预览入口：[preview/index.html](preview/index.html)。支持八方向循环、起步/收步，以及 3 分钟或 10 分钟走走停停的陪伴预览。

本版修正上版上半身完全静止的问题。手臂独立前后摆动，肩部保持连接，身体有轻微重心起伏；斜向采用较小步幅，避免脚位相互穿过。

正面步态的两只手臂始终在躯干和头发前方绘制，已修正后摆时一侧手臂消失的问题。`front-arm-visibility.json` 记录全部 56 帧的双手可见性，包括起步和收步。

## 资源

- 八个方向，每方向 32 帧行走循环，25 FPS，周期 1280 ms。
- 每方向 12 帧起步、12 帧收步；每份 Aseprite 工程有 56 帧、7 个图层。
- RGBA 全身图集：320 × 400 单帧，循环图集 2560 × 1600，过渡图集 2560 × 1200。
- Aseprite 源文件：`art/characters/xiaomian/walk-image2-v2/`。
- 运行资源：`assets/characters/xiaomian/cream_knit_chibi_pixel_v1/walk_image2_v2/`。
- 全部最终提示词：`prompts/*-keys.txt` 与 `prompts/cleanplates.txt`。

## 制作方式

本轮使用 Codex 内置绘图工具。官方说明内置图片生成使用 GPT Image 2，计入 Codex 额度，不需要个人 API key：<https://learn.chatgpt.com/docs/image-generation>。

Image 2 重绘了八方向动作参考、头发/躯干底图、袖子和手。随后在 Aseprite 中制作独立摆臂、腿部、身体起伏和前后遮挡关系。腿部沿用已确认的直腿造型，重新编排步态。最终帧不是让绘图模型逐张自由重画，也没有采用产生重影的光流补帧。

`source` 中的八姿势图是动作与部件来源，不作为逐帧播放器输入。文件名包含 `draft` 的图和 `review/right-inbetweens.png` 是已否决试验，不属于最终资源。

循环、起步末帧和收步首帧使用同一个姿态。运行时复用循环图集的第零帧作衔接，避免两个不同图集的 GPU 采样差异。表情 PNG 保持原始字节。行走按各方向步幅校准移动速度，全部帧共享同一脚底锚点和尺寸换算。

## 重建

1. `prepare-image2-walk.lua`：将 Image 2 八姿势图规范到统一画布。
2. `prepare-image2-rig-bases.lua`：选择待拆分的身体姿态；`rig/cleanplates-raw.png` 是已保存的 Image 2 底图。
3. `build-image2-rig.lua`：逐方向重建分层工程、图集、逐帧 PNG 和 WebP。
4. `verify-image2-front-arms.lua`：检查正面 56 帧中双手在遮挡后的实际可见比例；重新生成正面工程后必须重跑。
5. `export-image2-gallery.lua`：导出八方向对照。
6. `package-image2-walk.ps1`：复制运行资源并写入清单。
7. `verify-image2-walk.py`：只读检查 PNG/WebP、动作变化、锚点稳定性、帧衔接、双手可见性报告和表情原图哈希。

校验结果见 `verification.json`。原生 Direct2D 渲染测试与构建结果见 `completion.json`。未自动重启桌面宠物，也未进行真人长时间桌面验收。
