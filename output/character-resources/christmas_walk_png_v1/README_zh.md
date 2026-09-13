# 圣诞心意 PNG 行走 v1

2026-09-13 已接入项目和实际桌宠，等待用户查看效果验收。当前安装与技术检查状态在 `production-summary.json`，运行和编译入口见 [圣诞心意说明](../../../docs/CHARACTER_CHRISTMAS.md)。

## 当前资源

- `originals/`：40 张已选用的绿色背景原图，五个独立方向各 8 帧。
- `cutouts/`：40 张透明抠图及 `processing.json`，逐张记录原图和处理结果哈希。
- `final/frames/`：当前安装的 64 帧、逐帧清单和每方向共享的颜色参数；24 张左向帧为对应右向完整循环的镜像。
- `final/review/`：8 个方向联系表和 GIF，以及白、灰、深色背景下的颜色对照，用于检查美术。
- `final/validation.json`：64 帧结构、命名、尺寸、透明通道、清单与哈希核验，0 错误、0 警告。
- `generation-plan.json`、`remaining-jobs.json`、`prompts/`、`batch-*.json`：参考图、提示词与生成结果对应关系。
- `production-summary.json`：最终选图来源、哈希、安装和运行检查记录；验收尚待用户确认。

`final/frames/manifest.json` 保留导出时的 `prepared_for_visual_review` 状态及哈希。实际运行清单在项目 `assets/characters/xiaomian/character_pack_v03/christmas_v1/walk_8dir_v1/manifest.json`，记录 `imported_for_user_evaluation` 和来源清单哈希。

## 形象、步态与处理

以原圣诞 `christmas_v1/idle.png` 为形象和服装参考，以用户已接受的奶油针织 v5 对应帧为步态参考。内置生图工具逐张制作五个方向的原图：`front`、`front_right`、`right`、`back_right`、`back`。后续每帧同时参考本方向第 01 帧以保持服装设计。

原图先执行本地绿色背景抠图，再按头顶、长发、红色布料、象牙白装饰和腿部肤色做有界颜色校正。每方向 8 帧共享参数，透明通道在调色前后逐像素不变。最后整体等比对齐，缩放约 0.9797～1.0178；完成五个原方向后生成三个左向镜像。

画布为 1024×1536 RGBA，根节点 `(512, 1510)`。每方向 8 帧，按 01→08→01 循环；时长 `185/175/165/185/185/175/165/185` 毫秒，一圈 1420 毫秒。原地预览和自动散步相同，没有新增中间帧或连续转身。

发丝、蝴蝶结、金色装饰和衣物阴影在帧间仍有少量变化；左向完整镜像同时反转头饰等不对称细节，跨方向侧别不保证完全一致。步态使用已认可的参考制作，最终落脚、比例和循环观感仍需用户在桌宠中判断。

## 复现处理与导入

在 `C:\Projects\Personal\AIFriendsNext` 使用现有 Pillow/NumPy Python 环境：

1. `scripts/prepare-generated-walk.py`：绿色背景抠图。
2. `scripts/package-christmas-walk.py --destination <新的项目内目录>`：默认读取本目录 `cutouts/`，校色并对齐，拒绝覆盖已有输出目录。
3. `scripts/validate-generated-walk.py` 与 `scripts/review-generated-walk.py`：结构核验及检查图。
4. `scripts/import-christmas-assets.py`：核验 11 张表情和 64 张步行图，导入项目及指定 build 运行目录；拒绝覆盖被改动的目标文件。

不要用奶油或冬装导入器处理圣诞资源。原圣诞待机、已接受的奶油和冬装图片保持不变。

本轮主程序编译通过；1937 项动画检查、三套外观的 294 次真实渲染和 1296 项断言全部通过，外观切换设置测试通过。实际桌宠已从冬装切到圣诞，接受全部八方向和 11 种表情指令并恢复自动表情，声音和漫游设置保持原值。
