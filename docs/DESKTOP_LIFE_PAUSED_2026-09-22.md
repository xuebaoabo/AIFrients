# 2026-09-22 暂停记录：第一段卡通招呼已完成

用户最新要求：“完成一步之后先暂停。明天继续做”。**这一阶段已完成并暂停，等待用户再次说继续；不自动开始后续动作，也不恢复真人生成。**

## 已交付

- 用户已确认卡通沙发母图，形象参考当前 Floating 小棉。静态图使用内置 image_gen；视频使用本机 ComfyUI H3。
- 首段为眨眼、轻歪头招呼，1024×576、24 fps、73 帧、约 3.04 秒。全部帧的脸、手及场景已检查，固定镜头和卡通画风保持；最终观感仍待用户看视频反馈。
- 正式动作资源无音轨，聊天仍使用应用已有 TTS。对 H3 原视频只做视频流复制封装，73 帧解码 RGB 和 PTS 全部一致，没有重新编码画面。原始 AV 保留。
- 独立场景 `cartoon_xiaomian_sofa_v1` 已接入并同步日常 `build/bin/Release`，目前只安装 `greet`。其它动作资源缺失时保持禁用。

入口：**角色与外观 → 桌面生活 → 卡通小棉·沙发生活（小样）→ 打开桌面互动 → 面对面打招呼**。没有替用户改当前场景、声音偏好或自动启动应用。

已安装视频：`assets/scenes/cartoon_xiaomian_sofa_v1/clips/greet.mp4`

SHA256：`329ec6fe4e81c754bc684dc5c19c2bacf25c32e83206cd72b5418140fdd5d24a`

原始 AV：`output/character-resources/desktop_life_pilot_v1/cartoon/cartoon_xiaomian_sofa_v1_greet_v1/sample.mp4`

静音交付来源：`output/character-resources/desktop_life_pilot_v1/cartoon/cartoon_xiaomian_sofa_v1_greet_silent_v1/`；其 `provenance.json` 保存精确来源及逐帧等价结果。原音曾被 ASR 识别为 “Mm.”，低 VAD 不构成无声／无音乐证明，因此原音只保留存档，没有带进本次交付。

## 验证与停止状态

- 主程序及控制中心 Release 编译通过，dotnet 构建输出没有此前的中文乱码。新资源同步成功，source 与 Release 四个文件 SHA 全部一致。
- 控制器 146、请求 115、安装器 Python 26、控制中心状态 121、原生元数据 38、隐藏互动面板 43 项检查通过，设置持久化测试通过。
- 实际部署的卡通 `--greet-only` 播放检查通过，272 次采样；第 24 帧暂停一秒全程冻结，恢复仍在第 24 帧，之后正常播完并保持末帧。没有把静音片段虚报为带台词 AV 验收，也没有运行坐站／完整换装验收。
- 无本任务 H3 或 ASR 进程残留，GPU 任务锁已释放；本片 12 个阶段进程身份均已确认退出。没有启动卡通后继视频。

证据：`build/cartoon-scene-integration-qa/cartoon-greet-installed-smoke.jsonl`、`final-assets-and-jobs.json`；原片目录的 `completed-first-clip-pause-receipt.json`。

## 明天的恢复位置

1. 先收集用户对本段视频的反馈；已确认的是静态形象，不将自动审核当作用户视频验收。
2. 从本段**实际解码末帧**制作起身动作，再从起身实际末帧制作坐下，形成同一服装的坐站闭环。
3. 站姿参考已保存为 `output/character-resources/cartoon_xiaomian_sofa_v1/standing-guide-v1.png`，只是参考图，还没有站姿视频。保持近景机位，头部随起身自然超出顶部，不为容纳全身擅自拉远镜头。
4. 目前 `scripts/prepare-h3-cartoon-action.py` 仅实现首段招呼准备；扩展动作前仍需添加卡通专用提示词和审核状态绑定，不可调用写实提示词生成卡通后继。
5. 坐站验证后再扩离场、返回及用户选择的浅蓝针织换装。真人任务继续暂停，旧产物保留。

模型继续使用 `C:/AI/ComfyUI-Shared/models`，无需再次下载。后续 H3 继续沿用采样／条件阶段 reserve 36、系统 RAM 与设备可用下限各 2 GiB、设备估算占用上限 28 GiB；禁止同时运行第二个 GPU 生成作业。

详细风格、提示词和实现记录见 [卡通桌面生活](DESKTOP_LIFE_CARTOON.md)。
