# 小棉像素动画制作环境

## 已安装

- 编辑器：Aseprite，官方 `v1.3.18.6` 源码本机编译版。程序显示 `1.3.18.6-dev`，可保存，不是试用版。
- 程序：`%LOCALAPPDATA%\Programs\AIFriendsTools\Aseprite-1.3.18.6\aseprite.exe`。
- 项目根目录双击 **启动像素动画编辑器.cmd**，打开当前 Q 版右向全身步态工程。
- 导出：PNG 图集 + JSON，保留每帧完整画布、帧时长、图层信息、动作标签和 slice 锚点。

未改动系统 PATH。源码、Skia、编译缓存和验证输出位于已被 Git 忽略的 `build/animation-tools/`；编辑器本体位于用户程序目录。

## 当前工程状态

当前为 Image 2 全身步态 v2，工程在 `art/characters/xiaomian/walk-image2-v2/`，预览和验证在 `output/character-resources/xiaomian_chibi_walk_image2_v2/`。袖子、手和身体重心参与动作。旧 `walk-native-v1` 上半身静止的方案已被替代，保留其中已确认的直腿造型作为制作来源；站立眨眼工程保留。

2026-09-26 已完成第一版原生站立眨眼小样：`art/characters/xiaomian/xiaomian-standing-pilot-v1.aseprite`。包含独立眼部与固定身体、36 秒时间轴。预览与具体边界见 `output/character-resources/xiaomian_standing_native_v1/README.md`。尚未制作身体其他动作或重制旧场景。

以下初始工程保留作为原图备份和后续拆层起点。

`art/characters/xiaomian/xiaomian-animation-master.aseprite` 是制作起点：

- 已认可的 Q 版小棉原图，以 **1122 × 1402** 原尺寸导入 `REFERENCE_LOCKED`，锁定可编辑状态。
- 上方预留后发、腿、身体、脸、眼睛、前发、手、道具、特效九个空图层。
- 只有一帧；尚未拆分身体部件、补画遮挡区域或制作动画。
- `canvas_anchor` 固定在画布底部中央 `(561, 1401)`，用于统一画布坐标。这是画布基准，不是测量得到的脚底接触点。

原图来源：`output/character-resources/xiaomian_cream_pixel_chibi_v1/xiaomian-cream-pixel-chibi-v1.png`。

整理母版时，一次性确定最终像素画布、调色板和脚底基准，再处理图层。完成各部件后隐藏参考层，以免导出时参考图叠在新绘制部件下面。不要对每帧独立缩放、自动裁边或重新量化颜色。

制作阶段使用编辑器时间轴与洋葱皮检查相邻帧。站立与眨眼小样已完成原生像素校验；浏览器自动实播因本地文件 URL 安全策略未验证。既有场景动画尚未重制。

## 导出

在项目根目录的 PowerShell 中运行：

```powershell
.\scripts\export-pixel-animation.ps1 `
  -InputFile '.\art\characters\xiaomian\xiaomian-animation-master.aseprite' `
  -OutputDirectory '.\build\pixel-animation-export\xiaomian' `
  -Columns 8
```

输出同名 `.png` 和 `.json`；默认不覆盖已有输出，需要替换时明确加 `-Force`。运行脚本只需要 PowerShell 和已安装的 Aseprite，不需要 Python。当前导出结果仍是单帧参考图，不能作为新动画验收。

导出脚本不裁边、不缩放、不合并重复帧。播放端仍需读取 JSON 中的帧时长与固定画布坐标；本次未修改产品播放逻辑。

## 验证记录

2026-09-26 已用安装后的 Aseprite 实际执行：

1. Lua 创建 32 × 32、两层、三帧的独立测试工程，帧时长分别为 100 / 200 / 300 ms。
2. 保存为 `.aseprite` 后重新打开，核对图层、帧时长、动作标签及锚点。
3. 导出 96 × 32 透明 PNG 与 JSON，逐帧核对像素、颜色和固定位置。
4. 母版保存后重新打开，与原图导入的渲染结果逐像素对比一致。

机器可读记录：`build/animation-tools/environment-receipt.json`。这些检查验证编辑器及导出链路；未做 GUI 操作验收，也不代表动画观感验收。

## 重建

本机已有 Visual Studio 18 Professional C++、CMake 4.4、Ninja。脚本固定了官方源码与 Skia 归档版本及本次下载的 SHA-256；散列用于重复构建核对，不代表厂商签名。

```powershell
.\scripts\setup-pixel-animation-tools.ps1 -Build -Install
```

脚本中的构建工具路径对应本机，其他电脑需按其安装位置调整。第一次执行需访问 GitHub；安装目录需要当前用户写入权限。保留安装目录中的 `EULA.txt`，不要把编辑器本体作为项目资源分发。

官方资料：[自行编译说明](https://www.aseprite.org/faq/#if-aseprite-source-code-is-available-how-is-that-you-are-selling-it)、[v1.3.18.6 源码](https://github.com/aseprite/aseprite/releases/tag/v1.3.18.6)、[命令行导出](https://www.aseprite.org/docs/cli/)。
