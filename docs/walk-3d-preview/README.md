# 3D 走路渲染预览工具

读取现成渲染帧，生成可离线打开的预览包。它不修腿、不补帧、不自动对齐人物，也不判断动作是否合格。

依赖：Python 3.10+、Pillow。本机可使用 ComfyUI 的 Python 环境。

输入目录中的文件应命名为：

```text
walk_front_01.png ... walk_front_24.png
walk_front_right_01.png ... walk_front_right_24.png
walk_right_01.png ... walk_right_24.png
walk_back_right_01.png ... walk_back_right_24.png
walk_back_01.png ... walk_back_24.png
walk_back_left_01.png ... walk_back_left_24.png
walk_left_01.png ... walk_left_24.png
walk_front_left_01.png ... walk_front_left_24.png
```

编号须连续，默认从 01 开始。`--frames` 可指定每方向帧数；省略时自动检查八方向长度一致、编号无缺口。方向名称是输入合同，程序不依据画面内容猜测朝向。

在实际 3D 渲染完成后运行，将下面的输入和输出目录替换为实际目录：

```powershell
& 'C:\AI\ComfyUI-Installs\ComfyUI\ComfyUI\.venv\Scripts\python.exe' -B `
  'C:\Projects\Personal\AIFriendsNext\docs\walk-3d-preview\build_preview.py' `
  --input 'C:\Projects\Personal\AIFriendsNext\build\walk-3d-renders' `
  --output 'C:\Projects\Personal\AIFriendsNext\output\character-resources\walk_3d_preview' `
  --frames 24 --fps 25
```

只检查已经渲染好的部分方向时，可加 `--directions front,right,back`。个别方向缺帧会报错，不会复制静止图补齐。

输出包含：

- `index.html`：不依赖服务器或网络，可切方向、逐帧、调速和切换浅色、深色、棋盘背景；八个方向使用相同帧位同步显示。
- `frames/`：源 PNG 的字节副本，复制后复核 SHA-256。
- `gifs/`：每方向循环 GIF。
- `overview.gif`：所有指定方向的同步 GIF 总览。
- `contact_sheet.jpg`：每方向最多八个均匀采样相位；原索引写在格下。
- `contact_sheets/`：每方向全部帧的联系表。
- `audit.json`：文件与解码像素哈希、尺寸、模式、alpha 范围、透明/半透明像素数、非空边界、重复帧及首尾相同检查、GIF 时长和源文件完整性。

GIF 使用百分之一秒的时间单位，帧时长按累计时间均衡取整；遇到相邻相同图片时编码器可能合并停留时长，PNG 副本仍保留全部索引。GIF 总帧数和时长会写入审计文件。

所有缩略图使用统一画布与比例，按源图原点绘制；尺寸或位置不一致会如实显示。PNG 中若没有透明区域，背景切换不会替它抠图。源 PNG 不会被修改。
