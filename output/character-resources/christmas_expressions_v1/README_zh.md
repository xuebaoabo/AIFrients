# 圣诞心意表情 v1

2026-09-13 已生成并接入实际桌宠，共 11 种：原待机，以及微笑、开心、害羞、思考、惊讶、难过、困倦、俏皮、期待、疑惑。当前等待用户查看效果验收，状态统一记录在 `../christmas_walk_png_v1/production-summary.json`。

源图为项目 `assets/characters/xiaomian/character_pack_v03/christmas_v1/idle.png`。`sprites/idle.png` 与原图逐字节一致；其余 10 张仅在羽化的眼睛和嘴部遮罩内合成，遮罩外 RGBA 和整张图的 alpha 保持原图。原图 alpha 最大值为 254，也原样保留。

生成使用既有本地 ComfyUI 的 Qwen Image Edit 2511 INT8 和 Lightning 4 步工作流。脚本是 `scripts/generate-theme-expressions.py`，圣诞专用五官坐标和遮罩在 `docs/comfyui-christmas/appearance.json`。

| 文件或目录 | 用途 |
| --- | --- |
| `sprites/` | 11 张 1024×1536 RGBA 运行图，疑惑文件名为 `question.png` |
| `expression-preview.png` | 已检查的表情对照图 |
| `manifest.json` | 来源、PNG 哈希、ComfyUI prompt ID 和像素一致性记录 |
| `status.json` | 10 项生成任务全部完成，0 失败、0 待处理 |
| `audit/` | 羽化五官遮罩和每张图的核验数据 |

源清单保留生成时的 `candidate_visual_review` 状态。实际已安装到项目 `assets/characters/xiaomian/christmas_comfyui_v1/` 及 Debug 运行目录，运行清单记录 `imported_for_user_evaluation`，不能将源清单的状态误读为未接入。

使用 `scripts/import-christmas-assets.py` 与本套步行一起导入。脚本在复制前验证原待机哈希、alpha、遮罩外像素及完整文件清单。桌宠已接受全部 11 种表情播放指令并恢复自动表情，使用与编译入口见 [圣诞心意说明](../../../docs/CHARACTER_CHRISTMAS.md)。
