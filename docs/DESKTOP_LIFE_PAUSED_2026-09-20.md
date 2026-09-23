# 用户暂停记录 · 2026-09-20 · 真人小棉 V3

> 2026-09-22 用户已明确说“继续”，暂停已解除。新版问候已安装、同步 Release 并通过实际静音 AV 检查；起身恢复进展见 [本轮生成记录](comfyui-desktop-life/xiaomian-sofa-v3/2026-09-22-generation.md)。下文保留暂停当时状态。

用户在看过新版母图及问候视频后明确说“暂停，明天继续”。已停止本轮生成，不安排自动恢复，等待用户再次说继续。

## 已实际停止

- 候选 `output/character-resources/desktop_life_pilot_v1/realistic/xiaomian_sofa_v3_stand_v1` 在采样 **2/8** 时暂停。
- 生成代理按 controller PID、创建时间、run_id 和目录核对，只终止本轮 PID 2860 / 38996 / 26976 / 53080，确认全部退出。
- `run.json` 与 `pause-receipt.json` 已记录 `paused_by_user`。首图 VAE 与 CLIP 条件完整保留；**没有中间采样 checkpoint，恢复时需要从第 0 步重做采样**，不是从第 3 步续算。
- 本轮 Qwen 私有服务 8190 早已停止，记录在 `build/xiaomian-sofa-v3-qa/comfy-stop.json`。没有其它本轮生成或 ASR 进程继续运行。

## 当前已完成

用户认可前一版近景小样并要求形象更贴近小棉，因此采用已验收奶油针织立绘的棕色长卷发、轻薄刘海、温柔神态和针织裙，保持成年真人表现。可爱虚拟视频仍未展开，84 张已验收静态表情保持原样。

新版选定母图为 `output/character-resources/desktop_life_pilot_v1/realistic/xiaomian_sofa_v3_seated_ready/poster.png`，SHA `a2fe9e963f542603cc5e791c1fb0fa1672c6c75fb38f43d246de676270c2a2be`。已向用户展示。空沙发约束图为 `xiaomian_sofa_v3_empty_ready/poster.png`，SHA `3b1ac71f0611fc0c9fec9c65a1bee5c2c308157089930f44b041d5876c2c4c58`。两个 `standing_v1/v2` **图片**均因拉远镜头而排除，不得使用；正在采样的 `stand_v1` **视频**采用问候的实际末帧，未使用这两张图。

新版问候已经实际生成并审核：

- `output/character-resources/desktop_life_pilot_v1/realistic/xiaomian_sofa_v3_greet_v1/sample.mp4`
- SHA `c458dd195fd4a9e403ee0abba767e7d2856ace17b9c057e22ef0964a34e99f5f`
- 1024×576 / 107 帧 / 24fps，約 4.46 秒，原生 AAC 双声道。
- 实际独立 ASR：“你回来了，今天想一起做什么？”；review 已写为 `usable_native_av_preview`，scene/action/from/to 与新安装器匹配。
- 已检查全景、全部人脸、手部及真实首尾；首尾整图 MAE 约 1.57/255，旧片约 14.73/255。只能说明差异减小，不宣称像素级无缝。
- 原始声道峰值约 0.915，无 full-scale 超限。用户主观音色／口型／完整桌面验收不冒称已完成。
- 已在对话内直接展示该 MP4。

## 代码和安装边界

新版场景 ID 为 `realistic_xiaomian_sofa_v3`，显示名“真人小棉·奶油针织（小样）”；V2 保留原 ID，显示名改为“真人近景沙发（初版）”。`IsCloseSofaScene()` 统一 v2/v3，主程序对话触发门控及人物坐标锚点已接入。

原生控制器支持问候和奶油／蓝色的坐、站、离场、返场、换装图，只按已安装且可达的片段启用按钮。站立问候先坐下，离场问候先回来再坐下；蓝衣不复用奶油衣问候；普通动作不绕路换装。字幕和 RMS 跟实际当前片段，预载不出声，保持整段播放／不透明末帧／最新请求排队。

**本轮代码已经 Release 编译通过并更新 `build/bin/Release`，但 V3 素材尚未安装进 `assets` 或运行目录。** 当前编译运行不能据此声称已能播放新 V3 问候；原 V2 已安装视频仍保留。不要把母图、测试假素材或缺失动作当成新互动已交付。

- 控制器静音回归 101 项通过：`build/desktop-close-native-qa/xiaomian-controller-tests.log`。
- 原生 metadata 38、隐藏面板 43、WPF 111 及配置持久化通过：`build/desktop-xiaomian-ui-qa/`。
- 新安装器 `scripts/install-xiaomian-sofa-life.py` 完成，18 项 CPU 检查通过，默认 dry-run，**尚未执行 --install**。它要求精确视频 SHA、scene/action/from/to/review 决策、首尾输入绑定；poster 要与坐姿片段真实第一帧逐像素一致。允许安静音轨和空台词；缺轨不造波形。拒绝覆盖不同现有资源。
- `scripts/h3-staged-runner.py` 新增可选尾图，实际 VAE/CLIP 张量已用新版问候跑通，旧 first-only recipe 兼容。`prepare-h3-sofa-action.py` 会校验前段审核及姿态，并取真实末帧作为后继首图；`compare-h3-endpoints.py` 产出纹理／姿态边界比较。
- H3 的 `stages/**/*.safetensors` 本地续跑缓存已加入 `.gitignore`，磁盘文件保留；没有删除缓存、提交或推送。

## 恢复后的顺序

1. 用户再次说继续后，使用 `stand_v1/pause-receipt.json` 中的准确命令恢复；复用完整首图／条件，采样从 0 重做。默认护栏仍为 RAM 2 GiB、估算设备占用 28 GiB，不改用户其它 ComfyUI／应用或全局环境。
2. 先安装已经审核的新问候也可以；调用新安装器时用 `--clip greet=.../xiaomian_sofa_v3_greet_v1/sample.mp4 --poster .../xiaomian_sofa_v3_greet_v1/qa/first-frame.png`，先 dry-run 再 `--install`。资源安装后用原 Host+ControlCenter Release 命令同步并做真实媒体原生播放检查。
3. 站起先试 73 帧（3.04 秒），不得把半站、人物缩小、镜头拉远或淡消失标成完成；不足则创建新 107 帧候选，不覆盖失败记录。
4. 审核后实际末帧接续离场 → 返回 → 坐下：离场末图用 `empty_ready`；返回尾图用已审核站起的真实末帧；坐下尾图用同一坐姿基准。每段逐帧、声音与边界检查后才安装。安静动作 caption 为空，不能继承问候台词。
5. 起身、离场、返回、坐下尚未有完成成片；换装的蓝色服装图及相应视频尚未制作。当前只实现了这些状态的代码和缺失资源禁用。后续需要继续补齐，不能宣称本轮已完成换装。

更完整的母图和流程记录见 [V3 说明](comfyui-desktop-life/xiaomian-sofa-v3/README.md)。原共享 H3 五件模型已下载并校验，不重复下载，不复制到项目。原 28 表情、旧阅读／远景／V2 媒体以及用户声音／场景设置都保留。
