# 八方向原生步行工程

每个工程有 56 帧：12 帧起步、32 帧循环、12 帧收步。使用时间轴的三个标签分别播放。

- [前](front.aseprite)
- [左前](front_left.aseprite)
- [左](left.aseprite)
- [左后](back_left.aseprite)
- [后](back.aseprite)
- [右后](back_right.aseprite)
- [右](right.aseprite)
- [右前](front_right.aseprite)

固定身体层已锁定并链接各帧，远侧腿和近侧腿可分别编辑。画布为 1122 × 1402，`foot_anchor` 为 `(561, 1366)`。

跨方向转身由运行时组合方向站姿；原生方向工程含该方向的腿部起步、循环和收步。导出方法见仓库中的 `output/character-resources/xiaomian_chibi_walk_native_v1/README.md`。
