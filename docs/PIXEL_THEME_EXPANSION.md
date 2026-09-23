# 像素主题扩展

2026-09-24：全部 16 套已完成审核、安装并同步到日常 Release。重新启动后，在 **角色与外观 → 角色外观** 选择对应主题的细腻或简约像素版。

## 用户确认的唯一母图

用户在指出腿型问题后，明确选择自己上传的两张 PNG，并再次强调“用我给你发的这一版”。后续不得用其它修腿候选或分腿站姿替代，也不要继续修改这一基准的脸型、比例、腿型和站姿。

- 细腻版：`output/character-resources/pixel_user_approved_20260923/detailed.png`
- 简约版：`output/character-resources/pixel_user_approved_20260923/simple.png`
- 用户附件来源、原文件 SHA 和逐字节复制确认：[approval.json](../output/character-resources/pixel_user_approved_20260923/approval.json)。两张上传原图已逐字节锁定，交付前再次独立核验通过。

两张原文件均为 1024×1536 RGBA。它们直接作为更新版咖啡店待机图，其它主题仅以对应母图换服装。原始文件、生成候选及提示词均保留，不使用脚本重绘、变形、裁切保存或重新编码人物 PNG。透明间隙取帧和脚底校准只在运行时矩形中完成。

## 本次完整范围

另外七个主题各制作细腻、简约两套，每套 11 种静态表情＋八方向、每方向 8 帧行走，并接入桌宠：

| 主题 | 标识前缀 |
| --- | --- |
| 月亮睡衣 | `moon_pajamas` |
| 森系园艺 | `forest_garden` |
| 学院日常 | `academy_daily` |
| 小小魔女 | `little_witch` |
| 夏日海盐 | `summer_sea` |
| 冬日围巾 | `winter_scarf` |
| 未来星光 | `future_starlight` |

同时更新咖啡店两套，避免静态表情和动作又切回未通过的腿型。咖啡店运行 ID 保持 `cafe_pixel_detailed_v1` / `cafe_pixel_simple_v1`，新源素材放在 `output/character-resources/cafe_pixel_detailed_v2` / `cafe_pixel_simple_v2`。本次 v2 源修订已覆盖这两个 runtime v1 包；旧 v1 源保留，原运行包已在安装回执同目录的 `before/` 中备份。

总计 16 套（14 套新增＋2 套更新），共含 176 张表情、128 张方向图集、1024 个行走帧。完整目录映射在 `scripts/pixel-theme-packs.json`。

## 设置内的像素衣橱

在 **设置 → 角色与外观 → 像素衣橱** 可以并排比较细腻、简约两版，选择主题、11 种表情和八个行走方向，播放或逐帧查看，并切换棋盘格、白色、深色背景。衣橱直接读取安装目录的 PNG 和 `manifest.json`，无需启动浏览器或本地预览服务。

浏览只改变衣橱预览。点击某张卡片的 **穿上这套** 后，沿现有 `character.appearanceId` 草稿实时试穿；底部 **保存** / **撤销** 继续负责保存和回退。已有外观下拉及其他主题入口保留。离开分区、隐藏或最小化窗口会暂停衣橱动画；素材缺失或损坏只影响对应卡片。

实现位于 `apps/control-center/PixelWardrobeView.xaml`、`PixelWardrobeSprite.cs` 和 `PixelWardrobeCatalog.cs`。不新增 IPC 或浏览器依赖；按安装清单中的独立 source/destination 矩形和每帧时长显示素材。控制中心 Release 已编译发布；状态及清单回归共 156 项通过，覆盖真实 16 套素材、精确试穿 ID、旧响应保护新草稿、保存/撤销和坏清单隔离。测试入口为 `dotnet run --no-restore --project tests/control-center/VoiceMixerStateTests.csproj`。

真实 Release WPF 组件另通过 10 项隔离离屏检查：设置页模板挂接、760px 双列/460px 单列、深色模式、表情及图集解码、坏 PNG 卡片隔离；绑定错误日志为空。界面预览及日志保存在 `build/pixel-wardrobe-ui-check/`。此检查不创建桌面窗口、不连接真实 IPC，也不修改用户设置。

## 当前交付状态

全部 16 个 `selection.json` 均已完成审核并设置 `ready_for_packaging: true`。严格 prepare 校验结果为 16 套、176 表情、128 方向、0 错误。未通过的候选保留但未选入；程序已增加 14 个独立外观 ID，像素外观统一使用最近邻缩放、11 项真实表情和八方向入口。

2026-09-24 最终验证：

- Release Host、实际资源渲染测试、Animator 和 ConsumerSettings 均编译成功，退出码 0。
- `--pixel-theme-assets` 遍历全部 16 套：176 表情、1024 帧选择、1345 次渲染、5845 项断言，0 失败；缺图回退不算通过。
- Animator：2844 项检查，0 失败；ConsumerSettings：通过。
- 已逐字节核对仓库及 Release 共 608 份 PNG。编译布局 SHA-256：`01954d9e90878c7d222502041c1778a5775cda2b3d6894c784177687848cb602`。
- 浏览器已核查咖啡两张原图、夏日两种画风待机及背向第 8 帧、魔女眨眼与白背景、未来待机及切主题后帧归零。

综合验收和测试日志索引：[delivery-verification.json](../build/pixel-theme-expansion/delivery-verification.json)。安装记录：[installed.json](../build/pixel-theme-expansion/install-f8649fa1cd1c4eaab81e81c24347236e/installed.json)；咖啡旧运行包备份：[before/](../build/pixel-theme-expansion/install-f8649fa1cd1c4eaab81e81c24347236e/before/)。

程序验收不等于步态完美自然。轻微发饰、发梢、衣摆及步相差异已按包记录在 `visual-review.md`，部分方向仍可能略显僵硬。

## 制作、审核和打包约定

- 使用内置 imagegen。表情以本主题新待机图仅改五官；行走以新待机图确定身份、服装和腿型，旧咖啡图仅参考朝向/步相，不以旧图替代用户母图。
- 每个包的 `selection.json` 绑定 `approved_master` 的项目内路径及 SHA，登记每个选定 PNG 和完整 prompt。
- 表情须为 1024×1536 RGBA；背景有 alpha0、主体 alpha≥240。全画布只有 alpha1 的候选会被拒绝，需用 imagegen 修正透明背景。
- 图集视觉为 4×2。真实画布不一定整除，不能盲目按等分格裁鞋/帽。`scripts/inspect-pixel-atlas.py <图集>` 为只读测量，可从透明沟槽输出明确 `frame_regions`；它验证每个可见像素恰好属于一帧。
- 方向错误、人物被画布截断、无法用矩形分开相邻人物的图需重做。轻微发梢/衣摆漂移、相似落脚相位要在 `visual-review.md` 真实记录，不能宣称完全自然无缝。
- 原 PNG 字节不改。`scripts/pixel-theme-packs.py` 使用统一 alpha 测量生成运行时 source/destination 矩形与浏览器预览，校验母图、选择清单和布局哈希后才可安装。

## 重建与验证流程

1. 全部包完整审核，`ready_for_packaging=true`。
2. 带 Pillow 的 Python 执行 `scripts/pixel-theme-packs.py prepare --strict --write-header`。
3. 执行 `scripts/pixel-theme-packs.py install`。它验证全部旧文件；咖啡原始运行包必须与旧来源清单一致，安装前会备份。新主题的不同已有数据不会被静默覆盖。
4. 编译 Release 主程序及测试；构建依赖将 `assets` 同步到日常启动目录。
5. 运行 `AIFriendsCharacterPackRenderTests.exe <日常Release根目录> --pixel-theme-assets`，强制遍历全部 16 套、176 表情、1024 行走帧。缺图回退不算通过。
6. 执行 `scripts/pixel-theme-packs.py verify --deployed-root <日常Release根目录>`，比对原图、运行图、部署图及编译布局。

综合预览文件：[pixel_theme_preview/index.html](../output/character-resources/pixel_theme_preview/index.html)。全部 16 套已纳入预览，支持主题、两种画风、表情、方向、逐帧和背景切换；它是素材预览，不是实际桌面截图。

诊断和构建记录在 `build/pixel-theme-expansion/`。根代理批量生图的每次下一项请求前读取 `generation-control.json`；把 `enabled` 设为 false 可阻止其继续发出新请求，已经返回的图仍会保存。
