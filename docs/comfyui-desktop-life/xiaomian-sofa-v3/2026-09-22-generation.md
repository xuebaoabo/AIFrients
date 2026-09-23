# 2026-09-22 · 真人小棉动作恢复记录

**最新状态：用户明确不喜欢当前真人脸，已暂停真人风并改用卡通风。** 本文后续内容保留为已完成制作/技术审核的历史，不能解释为用户接受此真人形象，也不能据此自动恢复真人或浅蓝真人任务。卡通方向以 root 的新文档和资源为准。

已核对 return 作业的 PID、创建时间、run ID 与目录，立即停止完整进程树，未等待采样步结束。controller 64332、launcher 53332、worker 45936、conhost 63740 均确认退出；本任务 H3/GPU 与 CPU ASR 残留扫描均为空，GPU 锁 JSON 不存在。返回停在 **1/8**，没有 `return_v1/sample.mp4`；已完成的首尾 VAE/CLIP 条件、坐下/离场原片及所有审核/失败记录均保留。

精确暂停记录：`output/character-resources/desktop_life_pilot_v1/realistic/xiaomian_sofa_v3_return_v1/pause-receipt-2026-09-22-cartoon-switch.json`，包括身份核验、停止确认与 36/36 参数。只有用户未来明确要求重返真人工作，才能考虑恢复；未完成采样没有中间 checkpoint，届时应从第 0 步重做。蓝衣仅完成参考图和 CPU 契约，**没有启动任何蓝衣真人视频生成**。本资源代理未安装资源。

用户明确“继续”后恢复 `xiaomian_sofa_v3_stand_v1`。复用经过散列校验的首图 VAE、CLIP 条件；上次暂停没有中间采样 checkpoint，因此采样从第 0 步重新开始。

## 当前设备余量与受控变体

- 原配方采样 attempt 2：启动可用 RAM 9.26 GiB，50.66 秒后触发 RAM 2 GiB 护栏，采样尚未开始。
- 原配方采样 attempt 3：设备上其它应用变化后，可用 RAM 回升；启动 12.18 GiB，39.15 秒时 RAM 降至约 1.95 GiB，护栏只终止本轮 worker 进程树。没有停止用户应用。200 个量化层仍为 INT8，LoRA 正常加载。
- attempt 4：通过本项目 runner 的 `--sampling-reserve-vram 36` 使用 Comfy 原生低显存逐层装载。该选项只改变采样阶段的权重驻留预算，默认值/其它阶段仍保留原 16 GiB reserve；实际参数写入独立 attempt receipt、worker metrics 与完成结果。原 VAE/CLIP recipe 不被重写，模型、图像、提示词、随机种子、画布、帧数均保留。
- 所有实跑均保持 RAM 2 GiB、设备估算使用量 28 GiB 的硬护栏。Comfy/ROCm 的设备空闲值不代表其它进程的全局专用显存余量，不能独立与 CPU 内存相加。没有改全局环境、下载模型、修改 Comfy 源码或关闭用户应用。
- 新参数的默认兼容、仅采样生效、配方不变以及无效范围拒绝已有 CPU 合约测试；连同已有 H3 检查共 26 项通过。低驻留可能明显变慢；并不据此宣称不同执行路径的输出逐像素相同。

## 质量检查边界

新版检查器输出所有帧的全景、脸部与手部/下半身连续联系表，以及实际首尾、音轨数值和曝光测量。只有实际成片完成且逐帧检查通过后，才记录 `usable_sofa_transition_candidate`。待机、起身、离场、返回和坐下不能用生成指令或未完成的采样代替。

## 首段实际结果及修正

`stand_v1` attempt 4 成功完成全部 8 步和音视频解码，采样约 1,077 秒。输出为 1024×576、73 帧、原生 32 kHz 双声道 AAC；SHA `96c24c44e8e5555c6257fd0118d821492af0f3d899f371c0a9b9c58a4b2e255e`。音轨有限值正常、原声道峰值约 0.152，无 full-scale 越界。

**该片被拒绝作为站立动作安装**：固定近景下约 2.2 秒完成起身，但随后擅自转身走向右侧，最后一帧已在画面边缘，不能作为稳定的 `standing_cream` 状态。`qa/visual-review.json` 已写明确拒绝 decision；没有为了交付数量把离场中的末帧充当站好。

从原片实际第 52 帧提取并检查了一个站姿图片候选：`output/character-resources/h3-action-inputs/xiaomian_sofa_v3_standing_from_motion_v1/frame-052.png`，SHA `a5181308e1846510f05d361cfafed1fa3d9d2e80779674532448b85b75e67a15`。镜头/沙发比例不变，头部自然超出近景上边缘，针织裙和手臂符合站姿。它只作为新生成的尾图约束，**不代表原片获准**，也不使用之前被拒绝的两张拉远站姿图。

新版 `stand_v2` 使用问候实际末帧作为首图、上述真实站姿图作为尾图，107 帧；提示词去掉“准备往右走”，明确前半段起身、后半段保持正面原地站稳，不转身、不迈步。新首尾 VAE 条件已完成。

为后续双图 CLIP 条件补充了显式 `--conditioning-reserve-vram 36`：采用本机 Comfy 原生 `initial_device=cpu`、`load_device=cuda`、`offload_device=cpu`，触发原生分层装载。默认仍保留原 CUDA 初始装载；该设备选择和实际参数独立写入 receipt，没有更改或降低模型量化精度。此次实际验证 95.43 秒完成，RAM 最低 4.55 GiB、设备峰值约 9.23 GiB，输出张量形状/有限值/哈希检查通过；与原采样参数检查合计 27 项 CPU 测试通过。

新版站起已完成，见下节。后续结果以候选目录中的 `run.json` 和 SHA 绑定的 `qa/visual-review.json` 为准。

## 暂停恢复配置复审

独立只读审查发现普通 `run --directory ...` 续跑原本会丢失前次显式的低驻留参数；已修复为“本次 CLI 非空值 → 保存的 `resume_memory_profile` → 旧 attempt 命令 → 旧默认”。保存 profile 不参与或改写素材 recipe，已完成的首图/CLIP缓存仍按原散列校验复用；显式保存为 `null` 表示旧默认。CLIP 完成时额外核对实际 CPU/CUDA 构造方式，避免 reserve 数值同为 16 却混淆不同装载方式。

18 项自包含 CPU 恢复与 receipt 反例测试通过，连同已有 H3 检查共 **41 项通过**。当前运行中的 worker/控制器使用固定启动快照，后续恢复才会使用新的配置继承逻辑；旧 attempt 命令也保存了两个 36 GiB 参数，能够被新逻辑恢复。

## 站起 v2 已完成审核，等待坐下组成可返回路线

- 视频：`output/character-resources/desktop_life_pilot_v1/realistic/xiaomian_sofa_v3_stand_v2/sample.mp4`。
- SHA：`333947a9284e73e93ae558b729e5c24f8c3eb0d35a39f79db8c0fb5f175a6bdc`；1024×576、107 帧、24 fps，约 4.46 秒；原生双声道 AAC 保持不变。
- 实际查看了全部 107 帧全景、全部脸部固定区域和全部手部/下半身区域、首尾大图与边界。约 2.6 秒完整站起，之后保持在沙发前，没有第一版随后走到右边缘的错误；镜头固定，头自然越过画面上缘。细小衣纹、手部和姿态收稳的变化仍存在，不宣称像素级无缝。
- 问候末帧→站起首帧 MAE 2.7725/255，尾图→真实末帧 MAE 2.2480/255；`qa/visual-review.json` 已为 `usable_sofa_transition_candidate`，`stand_cream: seated_cream → standing_cream`，字幕为空。
- 真正的站姿端点是该候选的 `qa/last-frame.png`，SHA `bde27b3606d6bf56c5054db5e74dd0ed3eb30823c02c1d31153545fd084271fb`。后继统一使用这个真实末帧，不能拿旧中间帧或失败视频的末帧替代。
- 原音轨有限值/时间戳正常，原声道峰值 0.60782 / 0.59835，无 full-scale 越界；AV 时长差约 0.0217 秒。CPU ASR 给出孤立 `you`，VAD 仅 6 个 32 ms 窗口过阈值、最长连续 96 ms，**没有据此确认该单词是实际对白，也没有声称绝对无语音/无音乐**。不造字幕、不去除或转码原音，主观听感保留给用户验收。

交付顺序按 root 调整为先做 **站起→坐下**，两段都通过后再启用，避免用户站起后无法坐回。`sit_v1` 首图为上述真实站姿末帧，尾图为已通过问候的真实首帧。再做 `stand → leave → return`，return 回到同一真实站姿锚点；全图核对 `stand→sit`、`return→sit`、`return→leave` 等合法连接。

`scripts/compare-h3-scene-joins.py` 已能对所有已审核、姿态兼容的动作组合输出实际末帧→首帧并排图和测量；它不自动批准或安装。先用已审核问候与站起验证，再随坐下/离场/返回完成扩充；最新范围见下节及 `visual-join-review.json`。安装与主程序验收由 root 执行，本资源代理没有把站起单独发布到 assets。

## 奶油坐下与离场成片

- `xiaomian_sofa_v3_sit_v1/sample.mp4` 已逐帧审核通过，SHA `d34565852a75cc3b2c2867b138a345aac2a70e586e4e4b96952013f7a320588b`；73 帧/约 3.04 秒，确实落座并将双手合到膝上。原声道峰值约 0.03415/0.03363、无越满刻度，VAD 0/96 个活动窗口；ASR 的孤立 `you` 没有被当成对白，caption 保持空。独立复核了概览、真实首尾及所有坐↔站/问候合法端点：stand→sit MAE 1.9458、sit→greet 2.8471、sit→stand 1.7908/255。站起和坐下可一起进入 root 的安装/原生播放验证。
- `xiaomian_sofa_v3_leave_v1/sample.mp4` 已逐帧审核为可用离场候选，SHA `89e7ae4069d0f2664100c692e0e03d17663bf46c0817887d96bfdf89262aac48`；73 帧/约 3.04 秒，人物实际从右侧走出，第 51–72 帧完整空场。固定近景下头始终画外，因此不能声称审核了未出现的人脸。stand→leave MAE 2.0187/255；原音保持，左声道 AAC 解码 peak 1.01211，有 5 个解码样本略超满刻度（约 0.156 ms），这不等同证明编码前削顶。VAD 0/96、最大 0.25986，未核实 ASR 的孤立 `you` 为语音，caption 为空。主观听感仍待用户播放验收。
- return 曾按实际 leave 末帧→已审核 stand 真实末帧开始生成，随后按用户画风切换要求在 1/8 停止，没有成片；在 return 通过前，leave 也不应单独发布成用户无法返回的空场状态。

当前 `xiaomian_sofa_v3_join_qa_v1/visual-join-review.json` 已记录 6 个经目视检查的精确视频连接；返回完成后继续覆盖 return→sit、return→leave 等全部合法组合。

## 浅蓝契约扩展（CPU侧，无提前生成）

用户选择浅蓝针织家居装后，准备器增加六段独立物理动作与独立 `greet_blue`，仍先完成奶油闭环，再进入蓝色。root 已批准的蓝色图只作为另一套服装自己的姿态参考，不能与奶油图直接硬切。旧五个奶油提示词 SHA 保持不变；新的服装路由、真实视频端点约束、默认帧数/空字幕和蓝色问候契约均已验证，完整 H3 CPU 检查 **48 项通过**。详细接口和可换回的路线见 [蓝色流程](BLUE_OUTFIT_WORKFLOW.md)。
