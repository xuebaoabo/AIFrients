# 小棉浅蓝针织家居装 · 六段动作与独立问候

用户已选择第二套为浅蓝针织家居装。维持成年真人小棉的脸、棕色卷发/刘海、近景镜头和黑沙发；衣服在画面外换好，随后走回来。坐姿和站姿图以 root 批准的最终文件作为参考；动画只有经过真实成片审核后才安装。

先完成并审核奶油衣 `greet/stand/sit/leave/return`。蓝色阶段必须完成下面六段真实独立视频及合法边界，再由 root 整套安装；不复制或改名已有视频来增加动作数量，不启用无法换回或坐回的半条路线。

root 已目视批准浅蓝参考图为 `output/character-resources/xiaomian_blue_references_v1/seated-blue-1024x576.png` 和 `standing-blue-1024x576.png`。它们来自内置 image_gen，来源/几何差异见同目录 `provenance.json`；袖口、指尖、裙摆约 15–25 px 的差异被接受为另一套衣服自己的姿态，**不能与奶油图片直接硬切**，必须先空场再以新服装返回。

| CLI action / 文件 action | 起始状态 | 完成状态 | 首图来源 | 尾图约束 |
|---|---|---|---|---|
| `change_blue` | `away_cream` | `standing_blue` | 已审核 `leave_cream` 实际末帧 | 已审核浅蓝站姿参考；画外换好后入场 |
| `sit_blue` | `standing_blue` | `seated_blue` | 已审核 `change_blue` 实际末帧 | 已审核浅蓝坐姿参考 |
| `stand_blue` | `seated_blue` | `standing_blue` | 已审核 `sit_blue` 实际末帧 | 已审核 `change_blue` 的真实站姿末帧 |
| `leave_blue` | `standing_blue` | `away_blue` | 已审核 `stand_blue` 实际末帧 | 同镜头已审核的空沙发参考或真实空场末帧 |
| `return_blue` | `away_blue` | `standing_blue` | 已审核 `leave_blue` 实际末帧 | 已审核 `stand_blue` 真实末帧 |
| `change_cream` | `away_blue` | `standing_cream` | 已审核 `leave_blue` 实际末帧 | 奶油 `stand_v2` 的已审核真实末帧 |
| `greet_blue`（另增独立问候） | `seated_blue` | `seated_blue` | 已审核 `sit_blue` 实际末帧 | 同一实际帧自动作为首尾 |

`change_blue → sit_blue → stand_blue → leave_blue → change_cream → sit_cream` 构成完整换蓝衣并换回奶油衣、坐回沙发的路线；`return_blue` 提供穿原蓝衣正常返回的选择。普通 sit/stand/leave/return 不跨服装状态。初始场景、资源目录和所有 action 始终属于 `realistic_xiaomian_sofa_v3`。

准备器沿用 `--name / --action / --from-video / --last-image / --seed / --frames / --prepare`，新增表列 action，不增加模型或依赖。六个物理动作强制提供**有精确 SHA/scene/action/from/to 审核的真实前段视频**和尾图；尾图必须保持 1024×576，并记录期望姿态、服装、画布和 SHA。画布/散列校验不能代替 root 的图片内容审核。独立蓝衣问候自动把真实前段末帧用于首尾。旧五个奶油 action 的 CLI 和提示词字节保持不变；新 `COMMON` 使用服装占位值，不再强行要求所有人物穿奶油衣。

上述六段物理动作默认各 73 帧，均为安静动作、caption 为空；无法完整完成动作时使用独立的 107 帧新候选，保留失败记录。换装两段的提示明确从空画面开始、已经在镜头外换好，不出现画内脱衣、衣服变形替换或淡入。每段成片仍需逐帧查看全景/脸部区域/手部，核对原生音轨、真实首尾和前后边界；原声音不擅自转码、替换或删除。

独立的 `greet_blue` 是上述六段安静动作之外的第七段。它默认 107 帧、同句“你回来了，今天想一起做什么？”，强制从已审核蓝衣坐姿的真实视频取末帧，并自动将同一帧作为首图和尾图（该 action 不接受另外传入 `--last-image`）。审核 decision 使用 `usable_native_av_preview`，独立检查真实语音/台词后生成自己的字幕/RMS元数据；不复用或换色奶油问候视频。公开交互仍使用同一个“面对面打招呼”按钮，由当前服装选择实际片段。

当前本机低驻留实跑参数为 `--sampling-reserve-vram 36 --conditioning-reserve-vram 36`，RAM/GPU free/设备估算使用量护栏仍分别为 2/2/28 GiB。保持单个本任务 GPU 作业；其它代理的云端参考图制作不应被误当成本机 ComfyUI 同时加载许可。暂停时立即只停止已核对身份的本任务进程树，保存实际 profile 与恢复命令。

安装前使用 `scripts/compare-h3-scene-joins.py` 检查所有同姿态合法组合，尤其是两个服装的 stand→sit、return→sit、return→leave，以及 change→sit/leave。数据只报告差异，不能自动宣称无缝；root 另做真实媒体的原生路线检查。
