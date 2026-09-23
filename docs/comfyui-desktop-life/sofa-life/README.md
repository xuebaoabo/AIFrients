# 真人沙发生活小样

这组资源针对正面全身沙发互动。用户接受的书桌真人母图作为身份参考，由本机 Qwen Image Edit 2511 生成沙发构图，再由本机 Wan2.2 TI2V 5B 生成动作。虚拟版不在本次资源范围内。

画面为 1024 × 640，24 fps。固定房间、镜头和光照，奶油毛衣、灰褐长裤；角色上方保留起身空间，左侧保留桌面图标空间。`sofa_poster_v1` 的站立余量不足，视频使用构图调整后的 `sofa_poster_v2`。

每次视频生成都保存工作流、提示词、种子、实际输入图 SHA-256 和 ComfyUI job/history。`inspect-sofa-life.py` 保存实际解码首帧、末帧、12 帧全景和人物检查图，以及逐帧差异数值。输入后续片段时，使用前一段**实际解码末帧**，不用原始母图重新摆姿势。

状态边分别命名：

| 片段 | 起点 | 终点 |
| --- | --- | --- |
| stand_cream | 奶油衣坐姿 | 奶油衣站姿 |
| sit_cream | 奶油衣站姿 | 奶油衣坐姿 |
| leave_cream | 奶油衣站姿 | 空房间 |
| return_cream | 空房间 | 奶油衣站姿 |
| change_blue | 空房间 | 蓝色衣站姿 |
| sit_blue / stand_blue | 蓝色衣站姿 / 坐姿 | 蓝色衣坐姿 / 站姿 |
| leave_blue / return_blue | 蓝色衣站姿 / 空房间 | 空房间 / 蓝色衣站姿 |
| change_cream | 空房间 | 奶油衣站姿 |

上表是状态图，不代表全部已生成。**实际交付以 `assets/scenes/realistic_sofa_v1/manifest.json` 中的 segments 为准。** 只有 `qa/visual-review.json` 对应视频哈希一致且明确接受对应动作，安装器才允许导入。未成功生成或没有检查通过的状态边不安装，控件保持不可用。

坐下动作允许从已经检查的起身动作反向导出，再单独检查坐下的重心和手脚运动。这样的配对在 `derivation.json` 中如实记录，不冒充第二次模型生成。禁止反转走路视频来伪装正常走回来。

原生播放器结束后保持真实末帧，不通过双人影像叠化掩盖动作跳变。端点连续仍需要检查：输入图经过 VAE 和 H.264 后会有细微纹理差异，不能据此宣称像素级无缝。

## 已验证的时间切块曝光问题

`sofa_stand_cream_v1` 使用时间窗口 32、重叠 8，在第 24、48、72 帧的固定墙面产生约 4.4–5.2 / 255 的 RGB 台阶。之后立即复用相同采样 latent，只把时间窗口改为 128；ComfyUI 的 `execution_cached` 证实节点 1–9 全命中，未重新采样。`sofa_stand_cream_t128_v1` 的相同边界最大通道变化降到 0.056 / 255，动作、镜头相同，没有使用后期曝光校正或跨帧混合。

| 实际边界 | 时间窗口 32：墙面 RGB 变化 | 时间窗口 128：墙面 RGB 变化 |
| --- | --- | --- |
| 23 → 24 | +4.440 / +4.985 / +4.438 | -0.033 / +0.039 / -0.007 |
| 47 → 48 | +4.839 / +5.230 / +4.640 | -0.028 / -0.007 / -0.056 |
| 71 → 72 | +4.643 / +5.102 / +4.670 | 0.000 / +0.015 / +0.008 |

因此新沙发片段默认使用空间窗口 512、空间重叠 64、时间窗口 128、时间重叠 8。97 帧片段已实测成功；更长片段的内存和时间切块仍需单独验证。原始 32 窗口视频保留为对照，没有安装。最终 `stand_cream` 采用 128 窗口视频，`sit_cream` 反向派生、poster 和后续离场输入都从这一份最终视频取帧。

辅助命令均使用本地 ComfyUI Python：

```powershell
$sofaPython = 'C:\AI\ComfyUI-Installs\ComfyUI\ComfyUI\.venv\Scripts\python.exe'
& $sofaPython -B scripts/generate-sofa-life.py --help
& $sofaPython -B scripts/inspect-sofa-life.py <candidate/sample.mp4>
& $sofaPython -B scripts/install-sofa-life.py --help
& $sofaPython -B scripts/preview-sofa-life.py
```

生成服务使用现有 `docs/comfyui-cream-knit/start-comfyui.ps1` 启动的项目隔离实例，监听 `127.0.0.1:8190`，输出都留在项目目录；没有下载新模型或使用付费外部生成服务。
