# 提示词与来源

本轮使用 Codex 内置 `image_gen`。官方说明内置生成使用 GPT Image 2，计入 Codex 使用额度，无需个人 API key。

- `*-keys.txt`：对应 `source/*-keys-8.png` 的八方向姿势与部件参考。
- `cleanplates.txt`：对应 `rig/cleanplates-raw.png`，生成去除手臂后的躯干/头发底图。
- `drafts/`：未采用的直接多帧生成请求，不能用于重建最终资源。

生成输入为已确认的小棉原图及对应方向母版。最终全身动作由保存的 Image 2 图稿、已确认的直腿图层和原生动画工程组合。具体来源与验证边界见上级 README 和 manifest。
