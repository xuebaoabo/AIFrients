# 温暖冬装 PNG 行走 v1

2026-09-13 已接入实际项目，用户随后明确确认本套验收通过，记录在 `production-summary.json`。运行与编译入口见 [温暖冬装说明](../../../docs/CHARACTER_WINTER.md)。

## 当前选用资源

- `originals/`：40 张已选用的绿色背景原图，五个独立方向各 8 帧。额外的 `walk_right_01_transparency_trial.png` 是未采用的假透明试作，不参与处理。
- `cutouts/`：40 张真实透明抠图和 `processing.json`，保留输入哈希。
- `final/frames/`：当前安装的 64 帧、逐帧清单和分方向颜色参数。24 张左向图由对应右向循环整体镜像。
- `final/review/`：最终各方向联系表、GIF 和不同背景的颜色对照，仅用于美术检查。
- `final/validation.json`：64 帧、8 个完整方向，结构检查 0 错误、0 警告。
- `production-summary.json`：当前 40 张选图的最终来源、原图哈希、导入状态及技术检查记录。

`final/frames/manifest.json` 保留导出时的 `prepared_for_visual_review` 状态，作为不可变来源记录；实际安装状态见项目 `assets/characters/xiaomian/character_pack_v03/winter_v1/walk_8dir_v1/manifest.json`，当前为 `imported_for_user_evaluation`。导出状态不表示尚未接入。

## 形象、步态与处理

形象参考为项目原冬装 `winter_v1/idle.png`；步态参考为当前已接受的奶油针织 v5 帧。每张由内置生图工具以参考图编辑制作，保留原角色、冬装、大衣、围巾、深色袜和冬靴。选图后执行本地抠图、颜色校正和整体等比对齐。

五个独立方向为 `front`、`front_right`、`right`、`back_right`、`back`。每方向 8 帧共享一组有界颜色校正，以原冬装待机为参考，区分头发、大衣与深色袜。对齐采用单一等比缩放和平移，缩放约 0.9825～1.0230，没有分别拉伸头、腿或鞋。先处理原方向，再产生左向镜像。

统一画布为 1024×1536 RGBA，根节点 `(512, 1518)`；帧序 01→08→01，时长为 `185/175/165/185/185/175/165/185` 毫秒，一圈 1420 毫秒。没有插帧或新增连续转身动画。

少量衣物阴影和发丝轮廓在帧间仍有变化。左向完整镜像同时反转围巾、头发等不对称细节。技术检查不能替代用户对角色比例、落脚和循环观感的评价。

## 生成记录与第 06 帧修订

`generation-plan.json` 记录最初五张方向基准；后续任务和提示词在 `remaining-jobs.json`，工具输出对应关系在 `batch-*.json`。`prompts/` 保留基准与修订提示词。批次清单是历史输出，不应直接用来覆盖当前已选原图。

正面第 06 帧最初摆臂相位不对，进行了两次修订：

1. 初始版本保留在 `revisions/walk_front_06_before_arm_fix.png`。
2. 首次修改 `revisions/walk_front_06_arms_revision.png` 仍未采用。
3. 最终采用 `revisions/walk_front_06_from_phase05.png`：以冬装第 05 帧为主要形象与手臂参考，以奶油第 06 帧约束腿部相位。此文件已复制到 `originals/walk_front_06.png`，透明图和最终包均从该版本重新处理。

最终生图源文件为 `C:\Users\13959\.codex\generated_images\01a086ab-30cd-75a3-bb07-8d56e7332280\exec-50be5ea9-8945-4e83-919b-843989b4fce2.png`。当前选图以 `production-summary.json` 和实际原图哈希为准。

## 复现处理与导入

在项目根目录，用已有 Pillow/NumPy Python 环境运行 `scripts/prepare-generated-walk.py` 完成绿色背景抠图，再用 `scripts/package-winter-walk.py --destination <新的项目内目录>` 做冬装专用颜色与对齐处理。后者默认读取本目录 `cutouts/`，并拒绝复用已有输出目录。

结构核验使用 `scripts/validate-generated-walk.py`，联系表使用 `scripts/review-generated-walk.py`。导入使用 `scripts/import-winter-assets.py`，它先核验全部 11 张表情与 64 张行走图，再同步项目和指定的 build 运行目录。不要使用奶油专用的 `import-png-walk-pack.py` 导入冬装。

本轮已通过主程序编译、1781 项动画检查、两套外观的 196 次真实渲染和 865 项断言。桌宠实际接受全部八方向播放并恢复自动表情，声音和漫游设置保持原值。
