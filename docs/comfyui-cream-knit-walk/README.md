# 奶油针织八方向走路：ComfyUI 制作与验收

目标为八方向各 8 帧，共 64 张 1024×1536 透明 PNG。已接受的新表情保持不变。方向、命名及程序入口见 [八方向规范](../CHARACTER_WALK_8DIR.md)。

**当前目录包含制作工具与实验工作流，不代表 64 张美术已经合格。** 候选、失败样本和预览均保存到 `output/character-resources/cream_knit_walk_comfyui_v1/`。这些工具不自动写入运行时 `assets`。

**路线状态：2026-09-12 已停止继续试做。** 用户否定二维拆图骨架小样的腿形、落地脚尖和小臂运动，并明确要求放弃该路线。现改为试用现成三维模型与骨骼动作，再渲染八方向 PNG；最终播放格式仍是 PNG 序列。这里的旧流程仅保留为实验记录，不能把候选导入正式资源。

## 2026-09-12 实测结果

- Qwen 已生成正面、侧面、背面参考；侧面参考的 BiRefNet 真透明抠图成功，已在浅、深背景检查。方向参考不等于行走动画。
- Wan 49帧和97帧的两段自由生成视频均未通过：只完成半个步态，摆臂没有正确交换，存在头身漂移和末端裁脚；97帧末段还出现淡色文字样伪影。
- Qwen文字控制关键姿态未能可靠交换近远侧手脚；四步模型加骨架参考后把导向线画进成品；关闭加速、20步/CFG4的一次验证仍出现多余衣袖和错误换肢。
- 原生关键帧时间mask和索引的数据流已在CPU核实，但缺少合格的关键姿势，**尚未执行该受约束视频图的美术验证**。
- 因此目前没有把任何这一轮生成候选作为正式8方向步态接入。二维纹理骨骼小样已经被用户否定并停止；已接受的11张表情哈希全部保持一致。

## 制作方法

1. Qwen Image Edit 2511 按角色参考制作方向和关键姿势。近侧与远侧的手脚必须真实交换；方向正确的单张站姿不算步行资源。
2. 对关键姿势检查身份、服装、头身位置、脚底、低抬脚和反向摆臂。必要时附加明确的彩色骨架参考。
3. Wan 2.2 TI2V 5B 生成中间动作。实验图把接触 A、经过 C、换脚接触 B、经过 D、回到 A 固定到视频 latent 时间线上。
4. BiRefNet 为新姿势重新生成透明通道。原站姿 alpha 不适合新的手脚轮廓。
5. 逐帧和循环预览，选取完整步态，统一导出画布、尺度和根节点，再做实际桌面大小检查。需要另外协调位移速度与步幅。

49 帧图有 13 个 latent 时间片，关键姿势索引为 0/3/6/9/12。97 帧图有 25 个时间片，重复两周期。固定的是 latent 时间片，受视频 VAE 时序影响，并不保证某一张输出 PNG 与参考逐像素相同。该方法必须经过真实动画检查，节点可执行不等于步态合格。

默认视频候选是 **512×768**。即使后续导出1024×1536，也应明确标注放大来源，不能声称恢复了原生高分辨率细节。

## 本地环境

- Python：`C:\AI\ComfyUI-Installs\ComfyUI\ComfyUI\.venv\Scripts\python.exe`
- 隔离服务：`http://127.0.0.1:8190`
- 临时输入和输出：`build/comfyui-validation/input` 与 `output`
- Qwen 和 Wan 使用现有共享模型，不同时执行两个生成任务。
- 新增 BiRefNet 权重位于 `build/comfyui-validation/models/background_removal/birefnet.safetensors`，444,473,596 字节，SHA-256 `9ab37426bf4de0567af6b5d21b16151357149139362e6e8992021b8ce356a154`。下载已与官方仓库元数据匹配。
- 权重来源：[Comfy-Org/BiRefNet](https://huggingface.co/Comfy-Org/BiRefNet)。没有修改 Comfy Desktop 的共享安装目录。

启动现有隔离服务：

```powershell
Set-Location -LiteralPath 'C:\Projects\Personal\AIFriendsNext'
.\docs\comfyui-cream-knit\start-comfyui.ps1
```

## 工具

`directions.json` 保存八方向、屏幕位移、角度和英文朝向提示。

`submit_directions.py` 使用母图和右向步态参考生成单张方向候选，例如：

```powershell
Set-Location -LiteralPath 'C:\Projects\Personal\AIFriendsNext'
& 'C:\AI\ComfyUI-Installs\ComfyUI\ComfyUI\.venv\Scripts\python.exe' -B `
  '.\docs\comfyui-cream-knit-walk\submit_directions.py' --directions front back --name contacts_v2
```

此命令会真实提交本地任务，输出仍须检查；不能自动理解为完成这两个方向的动画。

`submit_cycle.py` 接收 `--contact-a`、`--contact-b`、`--passing-c`、`--passing-d` 四张实际参考路径，以及 `--direction` 和独立候选名 `--name`。默认49帧、512×768；`--frames 97` 使用两周期图。模板为 `wan22_keyposes_49.api.json` 和 `wan22_keyposes_97.api.json`，均使用已安装的原生节点，不需要自定义插件。未检查的参考图不能用来给关键姿势凑数。

`submit_cutouts.py --input <PNG文件或目录> --name <独立候选名>` 提交 BiRefNet 抠图，可用 `--indices 0,3,6` 只选自然顺序中的指定帧。每次任务保留源文件及哈希映射。

`preview_frames.py` 从真实 PNG 生成离线预览：

```powershell
& 'C:\AI\ComfyUI-Installs\ComfyUI\ComfyUI\.venv\Scripts\python.exe' -B `
  '.\docs\comfyui-cream-knit-walk\preview_frames.py' `
  --input '<实际PNG帧目录>' --output '<独立预览目录>' --fps 24
```

HTML 支持浅色、深色、棋盘背景、播放、逐帧、循环起止及步长。`--indices` 是自然排序后的零基索引；省略时保留整段原始序列。检查最终8帧、120ms/帧时用 `--fps 8.333333`。工具保留原图像素并报告重复帧，不会补造动作或自动对齐。

## 必须实际检查

- 同方向头、身体和鞋子是否始终同向，背面不能回头或露出朝镜头的鞋尖。
- 是否完整完成左、右两步，而非只生成半个周期后硬接回首帧。
- 腿交换时手臂是否反向交换；支撑、经过、落脚是否自然，不能靠滑动整张图模拟。
- 头顶、后鞋和抬起的脚是否有裁切；头身和根节点是否渐渐漂移。
- 是否出现文字、色块、水印样伪影、额外手脚或服装变化。
- 发丝、白色裙摆、袜子和鞋子在浅深背景上是否保留完整，透明边缘是否闪烁。
- 真实64张PNG是否为1024×1536、有有效alpha、逐方向8张完整，且在实际桌宠大小下循环自然。

程序的 `--walk-only` 测试使用 build 内的静态图复制夹具，只能验证资源加载逻辑；它不能替代上述美术验收。
