# 三维骨骼走路试作

这是用于比较制作路线的三维演示人偶，**不是奶油针织角色的完成外观**。现已在 `codex/3d-walk-integration` 分支作为独立可选外观接入，说明见项目 `docs/CHARACTER_WALK_3D_TRIAL.md`。程序最终仍播放透明 PNG 序列；三维仅用于制作这些帧。

模型与现成动画来自 Quaternius Universal Animation Library 的免费 Standard 版。随包 `source/License.txt` 声明 CC0；来源和 ZIP 哈希保存在 `source/provenance.json`。没有使用付费版本、外部生成服务或水印。

- 官方资源页：https://quaternius.com/packs/universalanimationlibrary.html
- 作者下载页：https://quaternius.itch.io/universal-animation-library
- 本地模型：`source/UAL1_Standard.glb`，含原作者绑定的网格、骨骼与动画。
- 动作：`Walk_Loop`，无根节点位移版本；完整周期约 1.333333 秒。
- 制作工具：本机 Godot 4.7.2，实际三维渲染，不使用 ComfyUI 推测中间姿势。
- 采样：每方向 24 帧预览对应 18 fps；每方向 8 帧则应约 166.7 ms/帧。直接改为 120 ms 会加快动作，不能当作原速。
- 相机：固定正交投影；只按八个朝向旋转完整模型。不会逐帧裁切、重新居中或拉伸四肢。

## 本轮判断范围

查看双腿交替、支撑腿与抬脚、脚掌接地、肩肘摆动、八个朝向及循环衔接。通过文件尺寸和透明通道检查只说明 PNG 可用，不代表动作已经被用户接受。

原作者的根位移动作一周期向前约 1.3 米。将来换成角色模型并接入时，需按实际画面缩放和循环时长计算桌面移动速度，避免滑步。

## 后续仍缺

奶油针织角色的合适三维模型、头发和服装，以及该模型套用动作后的视觉检查。现有二维原画不能自动等同为完整三维模型；本轮人偶只验证走路动作和 PNG 导出路线。

已有表情和 TTS 没有在本轮更改。

## 已完成的结果

- `preview_24/index.html`：八方向动态预览，可切换方向、逐帧查看、切换背景；192 张 512×768 帧，原速 18 fps。
- `preview_24/overview.gif`：八方向同步动画总览。
- `preview_8/index.html`：64 张 1024×1536 帧的八相位预览，原速 6 fps。此项在工作目录中提供。
- `frames_8_1024/`：按程序文件名约定导出的 64 张透明 PNG，每方向 8 张；已复制至人偶专属运行资源目录，没有覆盖奶油针织。
- 两套预览审计均确认尺寸统一、所有图片有透明通道且非空、每张像素内容唯一、原 PNG 哈希未变化。
- 固定画布下所有人物完整可见。动作原速循环，不重复最后的首帧。

重新渲染指令见项目 `docs/walk-3d-render/README.md`。资源包内附有 `tools/render/` 与 `tools/preview/` 的制作脚本和说明。ZIP 收录平滑预览、64 张高清 PNG、模型来源与制作工具；工作目录另保留 192 张原始低分辨率帧及八相位预览。
