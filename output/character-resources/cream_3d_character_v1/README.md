# 奶油针织角色三维外观试版

> 已停止：用户要求与原奶油针织角色完全一致的形象，本程序化近似造型不符合要求。此目录仅保留试作记录，不作为接入资源或后续建模基础。

本轮用 Godot 构建新的三维头脸、棕色长发、奶油针织裙和短靴，再用已验证的 Quaternius 骨骼走路驱动。输出正面、侧面走路以及静态三视图，用于判断角色化后的外观。它是简化建模试版，尚未替换桌宠的运行资源，也不代表原画已经精确还原。

## 运行

在 PowerShell 执行，输出目录必须选一个尚无 `render_manifest.json` 的新目录：

```powershell
Set-Location -LiteralPath 'C:\Projects\Personal\AIFriendsNext'
.\docs\cream-3d-character\render.ps1 `
  -Out 'C:\Projects\Personal\AIFriendsNext\output\character-resources\cream_3d_character_v1\renders' `
  -Frames 24 -Width 768 -Height 1152

& 'C:\AI\ComfyUI-Installs\ComfyUI\ComfyUI\.venv\Scripts\python.exe' `
  .\docs\cream-3d-character\build_preview.py `
  --input 'C:\Projects\Personal\AIFriendsNext\output\character-resources\cream_3d_character_v1\renders' `
  --output 'C:\Projects\Personal\AIFriendsNext\output\character-resources\cream_3d_character_v1\preview'
```

这里 Python 仅打包预览，不通过 ComfyUI 生成或修改图片。渲染使用本机 `C:\Tools\Godot\godot.exe`，启动器把缓存与运行工程放在忽略的 `build/cream-3d-render-runtime` 中。使用真实 GPU 渲染，不能用 headless 产生 PNG。添加 `-StillsOnly` 可只检查外观三视图。

生成结果：

- `renders/`：3 张自然站姿和正面/侧面各 24 帧走路 PNG；768×1152，straight RGBA。固定相机、固定地面，不逐帧居中或缩放。
- `preview/index.html`：离线可用的双视图播放器，支持暂停、逐帧、静态三视图与背景切换。
- `preview/walk_review.gif`、`appearance_review.png`、`walk_contact_sheet.png`：便于直接查看的动图、静态三视图与关键帧对照。它们仅供预览，运行资源仍是未修改的透明 PNG。
- `cream_knit_static.tscn`：独立的静态 Godot 几何场景，保存当前自然站姿，不含步行动画；可复用的运动构建流程保存在脚本中。
- `render_manifest.json`：源动作、时序、脚本与图片哈希以及每帧关节点。
- `validation.json`：PNG 哈希、透明通道、边缘留白和帧数检查。它不等于美术质量合格证明。

## 建模与动作边界

`cream_head.gd` 制作连续脸部曲面、几何眼睛与长发；`cream_body.gd` 制作连续衣服曲面、腿部与短靴。角色的可见部分均为重新构建的三维几何，可以从不同角度渲染。

`cream_motion.gd` 读取真实骨架：走路保持髋、膝、踝、前掌的原始 Y/Z 轨迹，横向间距缩至 85%，上躯干、肩宽和手臂独立按比例适配。原动画周期约 1.333 秒，24 帧约为 18 FPS。关节轨迹保持不代表鞋表面一定完全不滑，仍需结合前后掌姿态与实际视觉判断。

静态三视图采用单独编写的 `NeutralStand`，腿使用源 rest 关节、双脚平行，两臂自然下垂稍屈；不是原 `Idle_Loop` 的前后分腿姿势。模型静态场景通过 [Godot PackedScene](https://docs.godotengine.org/en/stable/classes/class_packedscene.html) 保存。

目前的限制：程序化的脸与头发仍不等于原画的精细造型；没有完整面部表情、头发物理和布料碰撞系统。裙内不可见腿面按下摆裁去，以减少试版衣服穿模；不适合直接当作完整通用人体模型使用。这轮应先判断脸型、比例、裙装和步态是否值得继续精修。

源骨架与步行动作来自 [Quaternius Universal Animation Library](https://quaternius.itch.io/universal-animation-library)，CC0；原许可随预览保存。角色造型参考用户现有奶油针织图片。

原 `main` 回滚点 `46d7025` 和已接入的人偶试验提交 `1b3dea6` 保留。本目录及预览资源独立于桌宠的已选外观。

## 本轮验证

- Godot 实际导出正面与侧面各 24 帧、静态三视图 3 张，共 51 张；每张 PNG 的哈希、RGBA 通道、完整边缘和两组动画的独立帧数均由打包脚本核对。
- 骨骼适配的 headless 检查覆盖真实步行动作、待机采样与自然站姿；额外验证脚掌前区不受鞋跟弯曲修正影响。
- 静态场景可在 Godot 中独立载入，包含真实 MeshInstance3D，无外部位图或代码脚本依赖。
- 本地浏览器已验证播放/暂停、下一帧与静态三视图切换。美术观感仍以预览中实际看到的角色为准。
