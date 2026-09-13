# 温暖冬装表情 v1

2026-09-13 已生成并接入实际桌宠，共 11 种：原待机，以及微笑、开心、害羞、思考、惊讶、难过、困倦、俏皮、期待、疑惑。用户随后明确确认本套验收通过，统一记录在 `../winter_walk_png_v1/production-summary.json`；原导出与导入清单保留制作当时的状态。

源图是 `assets/characters/xiaomian/character_pack_v03/winter_v1/idle.png`。`sprites/idle.png` 与其逐字节一致；其余 10 张仅合成新的眼睛、眉眼和嘴部，在羽化五官遮罩外的 RGBA 与原图逐像素一致，所有表情的完整 alpha 也与原图一致。原图 alpha 最大值为 254，保持原样，没有人为改成 255。

表情生成使用本地 ComfyUI 的 Qwen Image Edit 2511 INT8 和 Lightning 4 步工作流。入口为 `scripts/generate-theme-expressions.py`，冬装配置在 `docs/comfyui-winter/appearance.json`。使用原冬装的坐标和遮罩生成，没有套用奶油衣服或替换整个头部。

| 文件/目录 | 用途 |
| --- | --- |
| `sprites/` 中的 11 张 PNG | 完整 1024×1536 透明运行图；疑惑文件名为 `question.png` |
| `expression-preview.png` | 表情对照图 |
| `manifest.json` | 来源、逐图哈希、ComfyUI prompt ID 和像素一致性记录 |
| `status.json` | 10 项生成任务全部完成，无失败或待处理任务 |
| `audit/` | 五官遮罩和逐表情核验数据 |

本目录清单保留生成时的 `candidate_visual_review` 状态。当前实际安装目录为 `assets/characters/xiaomian/winter_comfyui_v1/`，其中运行清单状态为 `imported_for_user_evaluation`；原待机运行路径仍直接指向原冬装目录。

使用 `scripts/import-winter-assets.py` 与冬装步行一起导入；脚本核验原待机哈希、全部表情 alpha、遮罩外像素和文件清单。重复导入相同内容不覆盖，检测到修改过的目标时停止。

接入后实际桌宠已接受全部 11 种表情的播放指令，随后恢复自动表情。使用方法、编译启动命令见 [温暖冬装说明](../../../docs/CHARACTER_WINTER.md)。
