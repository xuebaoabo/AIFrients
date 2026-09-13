# 奶油针织步行 PNG v5 · 颜色校正

2026-09-13 已将64张颜色校正后的 PNG 接入项目及运行目录。当前交付源是 **`final/frames/`**，根目录下的 `frames/` 是未采用的首轮试色，未接入。

以原待机 `assets/characters/xiaomian/character_pack_v03/cream_knit_v1/idle.png` 为唯一颜色基准。前一版步行图头发偏红棕、方向间明暗不一致，本次用本地 CIELAB 调色减小这些差异，不重新生成动作。

## 本轮调整

- 头发：分别校准头顶和长发区域，以平滑权重过渡，保留纹理和高光。原图长发的深阴影不会直接套到整个头顶。
- 针织衣物：小幅修正明度和暖色偏差。
- 皮肤：有界的小幅调色；脸部使用较弱权重，避免原本接近参考的脸色被过度改变。
- 每个原方向使用该完整8帧周期汇总的固定参数，40张原方向处理后生成24张严格镜像。没有逐帧自动曝光或逐帧直方图匹配。
- 仅修改RGB。1024×1536画布、所有像素位置、Alpha、动作、比例、步幅、帧序和每圈1420毫秒节奏全部保留。原待机、10张表情及TTS未修改。

## 文件

- `final/frames/`：已采用的64帧及源清单；源清单保留导出状态，安装状态登记在项目资源的清单中。
- `final/color-calibration.json`：参考图哈希、五方向共享参数和取样基准。
- `final/color-validation.json`：64帧透明度、完全透明像素和源文件保留验证。
- `final/validation.json`：命名、哈希、尺寸、透明通道及方向完整性检查。
- `final/palette-summary.json`：固定头顶区域校正前后色差的辅助统计。姿势和阴影会影响统计，不等同于全图一致性证明。
- `final/review/color-comparison-gray.png`、`color-comparison-white.png`、`color-comparison-dark.png`：原待机、调色前、调色后同尺度对比。
- `final/review/head-*.png`：各方向01/05关键帧头部对照。
- `final/review/eight-directions.gif`：保持1420毫秒周期的八方向复查动图。
- `runtime_before_v5/`：替换前实际运行的v4包及清单。

## 接入及验证

当前项目资源目录：`assets/characters/xiaomian/character_pack_v03/cream_knit_v1/walk_8dir_v1/`。64帧及清单已同步至 `build/characterpack-ninja-validation/bin/Debug/assets/` 的对应目录，复制哈希全部一致。

- 64帧、8个方向，结构检查0错误、0警告。
- 全部Alpha逐像素与v4相同，所有原透明像素不变；当前v4源文件、原待机未被改写。
- 白、灰、深色背景及头部关键帧已视觉复查。相比初版试色，最终版保留了较自然的暖棕色与头顶明暗。
- 生产渲染器完成 **98次渲染、422项断言、0失败**。
- 本轮未修改C++运行逻辑，不需要重新编译，重启桌宠即可加载；本轮未主动启动应用。

这些处理减小了与原待机的色差，不代表所有方向的局部光照完全相同。原生成图内少量发丝边缘残色和帧间阴影差异仍存在，未通过重画或改变Alpha去除。镜像姿势仍继承镜像光照。

## 复现与回退

调色脚本为 `scripts/match-walk-colors.py`，要求 Pillow、NumPy，输入v4完整包、原待机图以及一个新的输出目录。新目录必须为空，脚本不会覆盖原图。已采用的调用参数：

```text
--source output/character-resources/cream_knit_walk_png_v4/frames
--reference assets/characters/xiaomian/character_pack_v03/cream_knit_v1/idle.png
--destination output/character-resources/cream_knit_walk_png_v5/final/frames
```

重新生成时须改用新的输出目录。导入使用 `scripts/import-png-walk-pack.py --source <新包目录> --replace-recorded --backup <新的备份目录>`，会先验证已安装包，拒绝覆盖未登记的修改。

若要回退颜色，可将 `runtime_before_v5/` 作为导入源，仍提供新的备份目录，再同步运行目录并重启。v5仅调色，回到v4图片后仍保留相同的步幅和1420毫秒时序。
