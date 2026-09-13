# 奶油针织步行 · 人体比例校正版

用户认可 v2 的走路动作，要求只调整人体，并明确授权本地校正。当前项目已使用本目录的 `frames_refined/`，八方向各 8 帧，共 64 张。原待机、已接受表情和 TTS 设置未修改。

## 本次调整

- 以已认可的 `assets/characters/xiaomian/character_pack_v03/cream_knit_v1/idle.png` 为参照，头部横向扩大约 10%～14%，按方向分别调整头高、肩、腰线和裙摆位置，让躯干更长、腿的相对长度更接近待机。
- 使用每方向固定的平滑单调映射；保留原来每帧的自然起伏，不逐帧把头和腰强行对齐。左右三组仍为完整循环镜像。
- 帧序、左右腿交替顺序、1333 毫秒手动播放周期和现有漫游参数不变。没有重新生成角色或合成新的动作相位。躯干与肢体的轮廓随比例调整发生几何变化。
- 标记保护的鞋袜矩形和所有 `y>=1300` 像素与 v2 逐像素相同，保留脚底、脚尖及抬脚鞋形；保护区外使用平滑过渡。所有变形保持单调，没有坐标翻折。

头、肩、腰、裙摆的基准是人工视觉估计，约有 10～20 像素误差，不是解剖测量或相机标定。现有发丝、表情绘制和遮挡细节不会因几何修正自动重画。背面高抬腿帧露出的大腿相应变短；最终观感需要在实际桌宠中确认。

## 当前文件

- `frames_refined/`：实际接入的 64 帧与来源清单。
- `calibration-refined.json`：实际使用的比例映射和 40 张原方向鞋袜保护框。
- `review_refined/`：各方向 contact、GIF，以及待机/原步行/校正后的同尺度对照。
- `validation_refined.json`：64 帧、8 个完整方向，0 错误、0 警告。
- `foot-preservation-validation.json`：从保存的 PNG 重新读取后验证保护像素完全相同。
- `runtime_before_correction/`：替换前实际运行的 v2 包，64 PNG 与原 manifest 均完整保留。

`frames/`、`review/`、`calibration.json` 是首轮内部试算，因部分抬腿帧膝部压缩过紧而未接入。修订版将鞋保护区外的过渡扩大至横向 150、纵向 320 像素，静帧复查已消除该新增尖折。

## 使用与恢复

打开控制中心 → 角色与外观 → 奶油针织 → 八方向行走。点击方向在桌宠上试播，点击停止恢复表情。原地预览按素材节奏，自动散步仍按用户的漫游设置。

本轮只是资源更新，没有新增运行时身体拉伸代码。运行目录已同步，并通过生产 WIC/Direct2D 渲染器的 98 次渲染、421 项断言检查。

需要恢复 v2 时，先退出桌宠，再将 `runtime_before_correction/` 的 64 张 PNG 与 manifest 复制回项目 `assets/characters/xiaomian/character_pack_v03/cream_knit_v1/walk_8dir_v1/`，并同步到 `build/characterpack-ninja-validation/bin/Debug/` 下的同名 `assets/` 路径。此恢复只涉及步行包。

再次制作时使用 `scripts/correct-walk-proportions.py`，输入 v2 交付目录、校正 JSON 和新的非重叠输出目录。导入使用 `scripts/import-png-walk-pack.py --source <新输出目录> --replace-recorded --backup <新的项目内备份目录>`；导入器先核对当前资源是否仍匹配清单，不覆盖用户改动，并在复制失败时恢复备份。
