# Image 2 全身步态

八个 `.aseprite` 工程均包含 56 帧：起步 12 帧、循环 32 帧、收步 12 帧。帧时长为 40 ms，脚底锚点 `(160,389)`，画布 `320 × 400`。

工程分开保存远侧手臂、左右腿、头发与躯干、手臂前后遮挡、近侧手臂和肩部遮盖，共七个图层。动作中袖子与手真实摆动，躯干随重心轻微起伏；腿保持直腿结构。

头发、躯干底图、袖子与手来自本轮 Codex 内置 Image 2 重绘；腿部沿用 `../walk-native-v1/` 中已确认的造型，并重新编排步态。旧工程仍是重建依赖。

完整资源、提示词和验证说明：[资源说明](../../../../output/character-resources/xiaomian_chibi_walk_image2_v2/README.md)。

重建脚本：`scripts/pixel-animation/build-image2-rig.lua`，参数 `root` 为仓库绝对路径、`id` 为方向。无需重新生成图片即可从保存的底图和部件重建。
