# 现成 GLB 步行 → 八方向透明 PNG

这套工具已在本机 Godot **4.7.2**、Radeon 8060S 上实际导出。当前模型是 Quaternius 的 CC0 人形步态样机；用于检查真实骨骼行走，尚未制作奶油针织角色的 3D 外观，也不自动接入运行时 assets。

稳定来源：`output/character-resources/walk_3d_trial_v1/source/UAL1_Standard.glb`，许可证在同目录 `License.txt`。使用 **无 Root Motion** 版本及 `Walk_Loop` 动画；原周期 **1.333333373 秒**。脚本不逐帧回正 hips，不删除任何根骨或髋部摆动。

## 已运行的命令

八方向 × 24 帧，512×768，原周期播放约 18 FPS：

```powershell
Set-Location -LiteralPath 'C:\Projects\Personal\AIFriendsNext'
.\docs\walk-3d-render\render.ps1 `
  -Model 'C:\Projects\Personal\AIFriendsNext\output\character-resources\walk_3d_trial_v1\source\UAL1_Standard.glb' `
  -Animation 'Walk_Loop' `
  -Out 'C:\Projects\Personal\AIFriendsNext\output\character-resources\walk_3d_trial_v1\frames_24' `
  -Frames 24 -Width 512 -Height 768 -OrthoSize 2.1
```

八方向 × 8 帧，1024×1536，原周期每帧约 **166.667ms**：

```powershell
Set-Location -LiteralPath 'C:\Projects\Personal\AIFriendsNext'
.\docs\walk-3d-render\render.ps1 `
  -Model 'C:\Projects\Personal\AIFriendsNext\output\character-resources\walk_3d_trial_v1\source\UAL1_Standard.glb' `
  -Animation 'Walk_Loop' `
  -Out 'C:\Projects\Personal\AIFriendsNext\output\character-resources\walk_3d_trial_v1\frames_8_1024' `
  -Frames 8 -FullSize -OrthoSize 2.1
```

以上目录保存了已有结果。重新试跑请给 `-Out` 新目录，工具会拒绝覆盖已有 `render_manifest.json` 的结果。

只看第一张时添加 `-Directions right -Probe`；仅查看 GLB 动画名与骨骼结构时添加 `-Inspect`。其它模型可用 `-FrontYaw` 校正原始正前方，单位为绕 Y 轴的角度。默认相机先按绑定姿势边界留安全余量，可能比较小；本模型已目视确认 `-OrthoSize 2.1` 适合步行试作。

底层 GDScript 支持 `--model --animation --out --frames --width --height`，以及 `--fullsize`、`--probe`、`--inspect`、`--directions`、`--front-yaw`、`--ortho-size`。通常使用 PowerShell 启动器即可，不必自己拼底层参数。

## 渲染规则

- `GLTFDocument` 直接导入原始 GLB 和内置动画，不依赖编辑器预导入缓存。[Godot 文档](https://docs.godotengine.org/en/stable/classes/class_gltfdocument.html)
- 固定正交相机，Y 向上，+Z 是正面；人物绕 Y 轴依次旋转 0/45/90/135/180/225/270/315°。对应 `front/front_right/right/back_right/back/back_left/left/front_left`。
- 所有方向、所有帧共用一次校准得到的模型尺度、地面高度、相机位置与画布。没有逐帧 bbox 居中或缩放。
- `AnimationPlayer` 设置为手动模式并暂停，用 `seek(time, true, true)` 采样。第 i 帧时间是 `duration*i/N`，i 从 0 到 N−1；不重复周期末帧。[Godot 文档](https://docs.godotengine.org/en/stable/classes/class_animationplayer.html)
- 输出名为 `walk_front_01.png` 等；原 GLB 文件不变。192 帧与 64 帧两套结果都来自实际骨骼动画渲染。
- `render_manifest.json` 记录 GLB 哈希、原动画长度、每帧时间和 PNG 哈希，以及 root/pelvis/foot/ball 等骨骼世界坐标。`ball_l/r` 是前脚掌骨。透明边界检查不能代替脚部骨骼和实际接触检查。

## 透明通道与本机验证

使用真正的 Windows/OpenGL 3 Compatibility 渲染驱动和透明 `SubViewport`，4× MSAA。**渲染 PNG 时不能使用 `--headless`**：本机该模式只有 Dummy renderer。启动器通过 `Start-Process -WindowStyle Hidden` 运行，并把项目窗口设为最小化。

实测 Godot 的透明 SubViewport 读回图像，其 RGB 已经乘过 alpha：alpha=64 的边缘 RGB 最大也只有 64。直接存 PNG 会在普通图片查看器再次乘 alpha，导致黑边。`render_glb.gd` 在保存前仅对半透明像素执行 `RGB*255/alpha`，转换成普通 PNG 所需的 straight RGBA8，再记录最终文件哈希。

验证样本保留在 `build/walk-3d-research-render/front_pilot_21`（原始预乘）与 `front_pilot_straight`（修正）中。两者 alpha 完全一致，不透明 RGB 完全一致；修正只作用于半透明边缘。该处理不改动作、骨骼或角色位置。

运行工程副本、Godot 用户数据与缓存放在 `build/walk-3d-render-runtime`；stdout、stderr 和 Godot 日志放在指定输出目录。启动器只为子进程临时设置 APPDATA/LOCALAPPDATA，随后恢复，不修改系统环境变量。本机仍会报告无法读取系统证书库；本流程不访问网络，实际 PNG 导出成功。

相机的 `pixels_per_world_meter`、`pixels_per_source_meter` 可用于后续估算移动速度；当前相机水平看向 −Z，正面/背面运动轴沿镜头深度，不能直接用它的零屏幕位移推算桌宠上下移动速度。此轮不改变程序的行走速度或动画计时。
