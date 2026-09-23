# 桌面生活：可爱虚拟版与写实版小样

> 后续状态：用户认可写实方向，但虚拟视频画风未通过，暂缓并待真人版验收后按 Floating 可爱形象重做。真人版现已完成 8 类互动及原生桌面接入，见 [真人桌面生活第一版](../DESKTOP_LIFE_REALISTIC.md)。以下保留首轮双风格小样记录。

2026-09-18：已用本地 ComfyUI 完成两张场景母图及两段视频候选，等待用户选择人物和画风。此前 28 种表情已由用户确认验证通过，本轮没有修改角色运行代码、表情资源或声音设置。

## 直接查看

- [本地对比预览](http://127.0.0.1:8176/preview/index.html)
- [离线预览文件](../../output/character-resources/desktop_life_pilot_v1/preview/index.html)
- [可爱虚拟版 MP4](../../output/character-resources/desktop_life_pilot_v1/virtual/video_v1/sample.mp4)
- [写实版 MP4](../../output/character-resources/desktop_life_pilot_v1/realistic/video_v1/sample.mp4)

两段均为原生 **1024×576、24fps、49 帧、2.041667 秒、H.264 / yuv420p、无音轨**，没有用静态图复制帧凑成视频。它们没有安装到桌宠；当前编译运行仍使用已验收的静态角色模式。

| 小样 | 母图来源 | 视频中的实际表现 |
| --- | --- | --- |
| 可爱虚拟版 | 以现有奶油针织小棉为参考，Qwen Image Edit 2511 INT8 + Lightning 4 步生成窗边书桌场景 | 安静阅读，后半段闭眼微笑；没有完成回到睁眼姿势的闭环 |
| 写实版 | Z-Image Turbo 生成一位虚构成年女性的写实场景 | 从低头看书到抬起视线，动作较克制；视线没有完全转向镜头 |

两段均使用 Wan 2.2 TI2V 5B，从各自母图生成。原计划是抬眼、眨眼并微笑；实际结果与提示词并非完全一致，因此按上表描述，不将它们登记为完整互动动作或无缝待机循环。

## 已检查与仍需挑选

已经查看两张母图、视频首中尾全画面以及每隔 6 帧提取的 9 张面部细节图；未发现明显换脸、多余肢体或桌面道具大幅变形。解码检查每段均有 49 个不同的 RGB 帧，时间戳正常，无音轨。数字指标只说明文件和解码情况，不代替美术验收。

浏览器已实际验证两段播放、风格切换、进度重置，以及虚拟版定位到 50%、写实版定位到 75%。最初使用的普通静态服务器不支持视频范围请求，造成进度无法跳转；现已提供支持 HTTP Range 的本地服务，问题已实际复验修复。

当前限制：

- 首尾姿势不同，预览默认关闭循环，不能直接作为无缝壁纸循环。
- 虚拟版书页偏空白，墙上的人物投影较明显；后续可调整构图。
- 正面人物身份、较大的手部动作、拿杯子及与任意语音同步的口型都还没有验证。
- 两种风格的人物和场景仍为候选，尚未接入桌面播放器或互动分支。

本轮原图生成分别约 86.21 秒和 44.14 秒；两段视频分别约 265.35 秒和 230.08 秒。这是本次记录，不是后续速度承诺。虚拟段常规 VAE 解码触发显存不足后由 ComfyUI 自动改为分块解码并成功完成。所有结果和工作流均保留。

## 目录与溯源

`output/character-resources/desktop_life_pilot_v1/` 中：

- `virtual/poster_v1/`、`realistic/poster_v1/`：母图、API 图、任务记录和完整 ComfyUI 历史。
- `virtual/video_v1/`、`realistic/video_v1/`：视频、API 图、任务记录和完整历史。
- `preview/`：离线页面、解码报告、首中尾联系表及 9 帧面部细节图。
- `review.json`：本轮助手的检查记录与未完成事项。
- `source-reference.json`：原小棉立绘与白底参考输入的来源及哈希。

每个 `job.json` 记录工作流、输入和输出 SHA-256；`workflow.api.json` 中保留实际模型名、完整提示词、种子与采样参数。提示词集合为 [prompts.json](prompts.json)。视频的 MP4 为实际生成文件，没有额外重绘、补帧或放大。

## 本地预览服务

在项目根目录运行以下命令可重新打开本地预览服务。它只监听本机，不向外网发布，也不修改桌面设置：

```powershell
python -B scripts/serve-desktop-life-preview.py
```

然后打开 [对比预览](http://127.0.0.1:8176/preview/index.html)。也可直接用播放器打开两个 MP4。

## 生成与复用

使用本地服务 `http://127.0.0.1:8190` 和 ComfyUI 自带 Python：

```powershell
$lifePython = 'C:\AI\ComfyUI-Installs\ComfyUI\ComfyUI\.venv\Scripts\python.exe'
& $lifePython -B scripts/generate-desktop-life.py --help
```

本目录保存的是 **API 工作流**，由脚本提交；没有将它们标为经过画布导入验证的 UI 工作流。重新生成应使用新的候选名称，先准备再提交。示例只准备，不启动生成：

```powershell
& $lifePython -B scripts/generate-desktop-life.py prepare `
  --workflow docs/comfyui-desktop-life/virtual_video.api.json `
  --style virtual --name video_v2 --kind video --output-node 13
```

模板 `LoadImage` 引用的 PNG 必须预先放在项目的 ComfyUI 输入目录 `build/comfyui-validation/input/desktop_life_pilot_v1/`。当前虚拟参考为原立绘叠白底，虚拟和写实视频输入为各自完整母图。准备时会核对并记录所有输入哈希；生成前再次核对。

对返回的 `job.json` 执行 `submit --job <路径>` 才会提交本地任务，`collect --job <路径> --watch` 会等待并收集实际文件。不要同时操作同一个 job；不确定的提交会按固定任务 ID 查找，避免盲目重发。想调整提示词时先创建独立工作流和新候选，不修改已完成任务的证据。

下一步应先根据小样选择人物与场景，再制作能回到同一待机姿态的片段，以及明确的打招呼、回应和喝茶分支，之后接入桌面播放器。
