# 小棉动画母版

当前新增成果：[Image 2 八方向全身步态](walk-image2-v2/README.md)。双击仓库根目录的 `启动像素动画编辑器.cmd` 打开右向工程，检查摆臂与迈腿的配合。

`xiaomian-standing-pilot-v1.aseprite` 保留为站立与眨眼的源工程。

站立小样包含固定身体、独立左右眼和隐藏原图；36 秒时间轴，13 个眼部阶段，支持眨眼后回到同一站姿。尚未拆分身体其他部件，也未制作其他场景。

`xiaomian-animation-master.aseprite` 保留为最初的工程骨架：锁定原图和九个空图层。

画布为原图尺寸 1122 × 1402，slice `canvas_anchor` 的基准点为 `(561, 1401)`。整理母版后再统一确定最终逻辑像素尺寸、调色板与脚底接触点。

站立小样另有与产品一致的 `foot_anchor`：`(561, 1366)`。场景和步行接入使用这个人物锚点；不要使用画布基准重新定位人物。

动画、交互预览与验证记录位于 `output/character-resources/xiaomian_standing_native_v1/`。通用制作环境说明见 `docs/PIXEL_ANIMATION_ENVIRONMENT.md`。
