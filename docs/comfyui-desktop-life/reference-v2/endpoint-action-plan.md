# 近景连续动作与首尾参考

2026-09-20。当前只完成 CPU 合同检查；以下新版动作尚未运行 GPU，也没有新动作成片。已验收问候与原始模型文件保留。新版母图由 root 使用 Floating 小棉作为外观参考另行生成：成年真人、长棕卷发和薄刘海、奶油针织裙、黑沙发近景。已选定 `realistic/xiaomian_sofa_v3_seated_ready/poster.png`，SHA-256 `a2fe9e963f542603cc5e791c1fb0fa1672c6c75fb38f43d246de676270c2a2be`；首尾同图的 `xiaomian_sofa_v3_greet_v1` 已 CPU prepare，等待 root 释放私有 Comfy 服务后再开始 GPU。

## 本机原生契约

`MiniMaxH3ImageToVideo.execute()` 已有可选 `first_frame` 和 `last_frame`（本机 `comfy_extras/nodes_minimax_h3.py:124`）：首图按画布 `resize=disabled`，尾图为保持比例的 `center` cover-crop；CLIP 收到的图像顺序是首图、尾图。两张图分别用 VAE 编码，条件索引分别为 0 和 `frame_count - 1`。107 帧对应 0 / 106。未增加 custom nodes 或新模型。

分阶段 runner 的 `prepare` 新增 `--last-image`。工作流节点 6 的 `last_frame` 指向 `['18', 0]`，节点 18 为 `LoadImage`。有尾图时这两个输入必须同时提供。尾图复制到候选 `last-frame.png`，其 SHA 和参考契约版本进入 recipe；首图和尾图的 SHA、画布、索引及 resize 方式一起绑定 VAE/CLIP 阶段元数据及张量树。缺失、调换或替换图像时不允许复用旧阶段。

原来 first-only 的 recipe 算法与张量格式保持不变。已完成的低清 v4 和高清 turbo8 v1 的历史 recipe hash 均重新计算一致，没有修改这些候选的 recipe。更早失败的 v3 没有 recipe fingerprint，本来就不属于当前可恢复格式，保持原样。

`scripts/tests/test_h3_staged_last_frame.py` 有 15 组纯 CPU 检查，其中一个仅提取并执行本机原生节点的 Python 条件构造函数，用假 CLIP/VAE 验证实际顺序、裁剪和帧索引；另有真实 `prepare` 的临时目录集成检查，确认图像复制、recipe 绑定和覆盖拒绝。测试不导入 torch/Comfy、不加载模型。GPU 上两张参考图的峰值、速度及质量仍待首条实跑。

## 动作顺序

| 动作 | 首图来源 | 尾图约束 | 验收重点 |
| --- | --- | --- | --- |
| greet | 已确认新版母图 | 同一母图 | 少量表情和眨眼；说完后回到坐姿。相同首尾参考只能减少漂移，不能保证逐像素闭环 |
| stand | 已审核 greet 的实际最后一帧 | 首批可不指定 | 起身有重心、膝盖和手部支撑；固定近景下头部允许自然出顶边，不为保住头部而拉远镜头 |
| leave | 已审核 stand 的实际最后一帧 | 可用已审核空房参考；无参考时仅提示 | 从画面右侧完整离开，末尾真正无人，背景不变 |
| return | 已审核 leave 的实际最后一帧 | 已审核站姿参考，必须指定 | 从同侧走入，人物和服装由站姿参考约束；首图空房不能单独承担人物身份参考 |
| sit | 已审核 return 的实际最后一帧 | 已审核坐姿参考，必须指定 | 屈膝坐下，身体连续落到沙发，末尾回到面对镜头的坐姿 |

顺序动作必须串行生成和验收；下一段取前一段实际解码的最后一帧，不重新取原母图。先把同一套服装的四段物理动作接好。后续换装可发生在离场期间，由返回段的另一套已审核站姿参考约束，不在画面内把衣服变形为另一套。

场景固定为 `realistic_xiaomian_sofa_v3`，状态值为 `seated_cream`、`standing_cream`、`away_cream`；审核动作值为 `greet`、`stand_cream`、`leave_cream`、`return_cream`、`sit_cream`。问候审核 decision 为 `usable_native_av_preview`，其余为 `usable_sofa_transition_candidate`，并绑定准确 from/to 和视频 SHA。准备器拒绝旧场景、错误前序状态和 quiet 动作中的问候字幕。此契约与安装器的 5 组纯 CPU 对照检查通过。

音频：greet 使用固定中文台词，其余四段只提示安静房间、轻脚步或衣料声，不添加自动说话。每段单独检查是否真的符合提示，不能把 prompt 当结果。

## 准备命令（不会提交 GPU）

`scripts/prepare-h3-sofa-action.py` 默认只输出计划，`--prepare` 才写入新的候选和输入记录；它在任何情况下都不调用运行接口。

```powershell
# 母图路径替换成 root 实际确认的新版文件。
& 'C:/AI/ComfyUI-Installs/ComfyUI/ComfyUI/.venv/Scripts/python.exe' -B scripts/prepare-h3-sofa-action.py `
  --name xiaomian_sofa_greet_v3 --action greet --image '<新版母图路径>' --seed 202609200101

# 前段必须有精确 SHA 绑定的 qa/visual-review.json。
& 'C:/AI/ComfyUI-Installs/ComfyUI/ComfyUI/.venv/Scripts/python.exe' -B scripts/prepare-h3-sofa-action.py `
  --name xiaomian_sofa_stand_v3 --action stand --from-video '<已审核新版问候MP4>' --seed 202609200102
```

实际执行前加 `--prepare`，审核候选输入记录，再由 root 明确启动 `h3-staged-runner.py run --directory ...`。`return` 和 `sit` 必须加 `--last-image`，否则准备器拒绝。从前段提取的末帧会保存视频 SHA、审核 SHA、实际帧号、时间戳及 RGB/PNG SHA；已有名称拒绝覆盖。

默认画布仍是 1024×576、8 步官方 LoRA、256 query 原生分块、相同内存护栏。问候保持 107 帧；非说话物理动作先试原生网格有效的 73 帧（3.042 秒），动作完成不足再用新候选名回到 107 帧，不覆盖失败版本。上一条单参考 107 帧高清采样进程墙钟约 24.5 分钟，解码约 104 秒。双参考增加 VAE 和 CLIP 条件工作，可能增加采样开销；当前没有实测，不能照搬旧耗时作保证。

`scripts/compare-h3-endpoints.py` 对实际成片输出 `qa/boundary-comparison.json` 和差异联系图，记录输入图→实际首帧、尾图约束→实际末帧、前段实际末帧→当前实际首帧、同片首尾的整图/墙面/沙发/人物区域差异。旧问候片段首尾整图平均 RGB 绝对差为 14.73/255；新片必须实际测量和目视检查，不用“首尾同图”提示词直接宣布无缝。
