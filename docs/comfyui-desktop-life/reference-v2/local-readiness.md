# MiniMax H3 本机准备情况

检查与恢复时间：2026-09-18、2026-09-20。用户已明确批准下载，并要求选择合适的位置；五文件已完整安装在既有 `C:/AI/ComfyUI-Shared/models`。下载固定官方版本，直接写目标目录旁的 `.partial`，完成大小与 SHA-256 校验后才改为正式文件名。项目内仅保存小型工作流、元数据和验证报告，不保存第二份权重。9 月 20 日恢复时没有重复下载模型。

**当前已完成：五件权重完整校验，以及 512×288 和 1024×576 两条本地 H3 / 107 帧中文问候预览。** 高清实际成片为 `output/character-resources/desktop_life_pilot_v1/realistic/sofaclose_h3_greet_1024_turbo8_v1/sample.mp4`，SHA-256 `0729b786d3e14870f5cca87ed49761bb4730f118c5d30d5d0fbc515c15ff35d1`。它是 24 fps、4.458 秒的 H264 视频与 AAC 32 kHz 双声道原生音频。已检查全部 107 帧人脸、抽样全景/手部、逐帧解码和独立 CPU Whisper 台词，允许作为原生播放预览；人物表演、音色和逐音素口型仍待用户验收。

原先低清成片完整保留在 `output/character-resources/desktop_life_pilot_v1/realistic/sofaclose_h3_greet_staged_v4/sample.mp4`，SHA 为 `d370ea5399d2cec596eef814c00b4ddb7cfb69e0f3e4f476aec07f315ae51ac3`。两条 ASR 都识别为“你回来了今天想一起做什么”。两条都有前倾等姿态变化，均不能当成无缝循环。

## 官方来源与下载范围

采用 [Comfy 官方原生 I2V 工作流](https://github.com/Comfy-Org/workflow_templates/blob/main/templates/video_minimax_h3_i2v.json)，模型来自 [Comfy-Org/MiniMax-H3](https://huggingface.co/Comfy-Org/MiniMax-H3)。固定 revision 为 `7e75982b97cd5a41d2dcfa1904ee88d0686d6fd1`，逐件官方 LFS SHA、准确字节数、固定下载 URL 和完整目标路径均在 `model-download-plan.json`。

| 目标子目录 / 文件 | 官方字节数 | GiB |
| --- | ---: | ---: |
| diffusion_models/minimax_h3_fl2va_pruned_int8_convrot.safetensors | 20,970,379,616 | 19.530 |
| text_encoders/qwen3vl_32b_minimax_h3_nvfp4_awq.safetensors | 15,687,142,551 | 14.610 |
| vae/minimax_h3_video_vae_fp16.safetensors | 5,207,808,496 | 4.850 |
| vae/minimax_h3_audio_vae_fp32.safetensors | 605,254,808 | 0.564 |
| loras/minimax_h3_fl2v_turbo_8step_v1.0_comfyui_bf16.safetensors | 1,956,193,000 | 1.822 |
| **合计** | **44,426,778,471** | **41.376** |

四个基础组件为 42,470,585,471 字节；8 步 LoRA 用于官方模板的可选加速分支，高清成片已经实际使用此分支。没有下载第二份 Ref2VA 主模型、控制网、风格 embeddings 或第三方 ZIP。五件完成记录和官方校验值在 `model-download-completion.json`；恢复运行还检查了文件大小、修改时间及固定版本来源，修改时间变化时重新核对完整 SHA。

## 已有原生节点

本机 ComfyUI 0.33.2 已包含 `MiniMaxH3ImageToVideo`、`MiniMaxH3ReferenceToVideo`、`MiniMaxH3SigmaShift` 和 `EmptyMiniMaxH3LatentAV`。第一/最后帧是 `MiniMaxH3ImageToVideo` 的原生输入。本次官方 I2V 模板需要的实际运行节点均已安装，不需要升级或加载 custom nodes。

较新的 `MiniMaxH3AddGuide` **未安装**，不能把文档中的任意时间点引导功能算作本机已具备。当前只准备已有的原生首尾帧路径。[官方原生工作流说明](https://docs.comfy.org/tutorials/video/minimax/minimax-h3-native)明确区分 FL2VA 与 Ref2VA；首尾图约束用本次 FL2VA 即可，不把 Ref2VA 的多模态参考能力冒充这份权重的能力。

## AMD 的实际实现和小探针

本机为 Radeon 8060S / `gfx1151`，PyTorch `2.12.0+rocm7.14.0`。现有 `comfy_kitchen/backends/hip` 含已经编译的 `_C.abi3.pyd`，其 `architectures.json` 明确列出 `gfx1151`。本次没有安装、编译或替换这些库。

后续 Win32/DXGI 实测澄清了容量：物理 RAM 64 GiB、OS 可见约 31.648 GiB，GPU 专用约 31.827 GiB，共享系统内存上限约 15.824 GiB。Torch 报告的约 43.868 GiB 是可借共享内存的池，不能当作独占显存，也不能再把共享池加到 CPU RAM 上。证据在 `build/h3-hardware-budget.json`。最终成功的分阶段 worker 使用 16 GiB soft reserve、RAM 2 GiB 下限和估算设备已用 28 GiB 采样保护线；这些采样保护不是 WDDM 的绝对硬显存上限。

`scripts/probe-minimax-h3-local.py` 使用很小的显式张量，不加载 H3 权重，四项均成功：

| 探针 | 结果 |
| --- | --- |
| INT8 ConvRot 线性计算 | 实际选择 `comfy_kitchen.backends.hip`；与 BF16 参考平均误差约 0.00255，输出有限值 |
| NVFP4 权重存储 → BF16 反量化计算 | 成功；这验证存储/回退路径，没有声称 AMD 有原生 NVFP4 tensor-core 运算 |
| FP16 默认 PyTorch SDPA，有/无 mask | 均成功 |
| BF16 默认 PyTorch SDPA，有/无 mask | 均成功 |

详细结果在 `local-amd-kernel-probe.json`。虽然显式输入只有 KB 级，库的固定工作区使实测峰值约 **76 MiB**；不能把整段探针的实际分配说成只有几 KB。探针进程已退出。PyTorch 提示该 GPU 的 Flash/Mem-efficient attention 属实验路径；测试没有设置实验开关，标准回退计算成功。Triton 和 SageAttention 未安装，也没有为本次测试启用它们。

另一个更接近 H3 的探针检查了**本机已经编译的 HIP INT8 attention**：`head_dim=128`，FP16/BF16，有/无 mask 均成功，与标准 SDPA 的平均差约 0.00183–0.00271。结果在 `local-hip-attention-probe.json`。本机原生 `ModelAttentionBackend` 节点实时枚举中包含 `comfy kitchen attention`，因此准备了仅对当前模型选择该后端的 `minimax-h3-i2v-amd-ck-smoke.api.json`；未修改全局选项或安装外部 SageAttention。这样可避免把 H3 的长视频序列直接交给可能占用很大的 O(N²) 普通 math attention；短序列探针仍不能保证整段视频的质量或峰值内存。

## NVFP4 回退的内存边界

本机 `comfy/ops.py` 的 `pick_operations()` 将 AMD 上的 NVFP4 标记为 emulated。`_load_quantized_module()` 仍以 `QuantizedTensor` 保留压缩权重，只把对应层的 `_full_precision_mm` 打开；不是在加载时把所有 NVFP4 权重一次性展开成 BF16。前向运算通过 `CastBiasWeightContext` 反量化当前层，执行普通线性计算，离开上下文后释放临时权重。因此存在实际本地实现，但单层展开、视觉编码、attention 激活、调度工作区和模型装卸仍占额外内存。

本地 H3 文本编码实现注明 Qwen3-VL-32B 的转换权重截断到第 50 层；不能只凭“NVFP4 文件 14.61 GiB”推断整条流程一定放得下。扩散主模型、编码器和 VAE 的文件大小之和也不能直接视作一次采样的峰值显存。初始小探针成功只证明所用基础算子可执行，当时尚未完成整模加载或峰值内存验证；随后两条 107 帧成片才提供实际整流程证据。

上面的限制针对初始小算子探针；之后的整条流水线已经通过。最终采用四个独立进程，顺序为 VAE 首图、CLIP 条件、UNet 采样、VAE 解码。VAE 只在当前 worker 的 CUDA 构造作用域初始化；CLIP/UNet 装载期间必要时仅回收该 worker 自身的可分页工作集，可能增加缺页 IO，不改变系统/其它应用的工作集，也不增加显存容量。参见 [Microsoft EmptyWorkingSet 文档](https://learn.microsoft.com/en-us/windows/win32/api/psapi/nf-psapi-emptyworkingset)。

成功低画布运行的关键数据：首图 17.4 秒、条件 35.1 秒、20 步采样 393.7 秒、音视频解码 52.9 秒。采样使用本机 `attention_sub_quad`，以 256 个 query 分组，每组仍保留完整 K/V；CPU 跨分组检查与完整 SDPA 最大差为 2.68e-7。成功采样的 Torch 峰值 allocated 20.55 GiB、reserved 20.95 GiB；解码峰值 allocated 9.71 GiB。

早期同图尝试、触发护栏的尝试，以及 progress 回调参数/Windows 短时文件占用造成的尝试均保留在各候选/attempt 中。不能把这些错误全部归为模型 OOM。上游 [comfy-kitchen #110](https://github.com/Comfy-Org/comfy-kitchen/issues/110) 在相同 GPU 型号、不同 ROCm 版本上报告过 H3 的 CK attention 对齐错误；[ComfyUI #15759](https://github.com/Comfy-Org/ComfyUI/issues/15759) 和 [#16160](https://github.com/Comfy-Org/ComfyUI/issues/16160) 分别涉及内存管理与 attention 回退。它们支持谨慎使用已有 PyTorch 分块路径，但没有证明与本机早期异常的根因相同。

文本编码器完成官方 SHA 校验后，又只读检查了其 231,400 字节 safetensors 头及量化元数据：实际有 350 个 NVFP4 层和 1 个 INT8 层；最大 NVFP4 线性权重按原逻辑形状展开到 BF16 为 262,144,000 字节（250 MiB）/层。见 `verified-text-encoder-header-memory.json`。这补充了真实文件的层级权重数据，但不是总显存上限；激活、并发预取、模型装卸等没有计入。

## 高清恢复实跑结果（2026-09-20）

高清采用 1024×576、107 帧、24 fps，固定 seed `202609180911`，官方 `minimax_h3_fl2v_turbo_8step_v1.0_comfyui_bf16.safetensors`，强度 1.0、8 步 `res_multistep` / `simple`。9 月 18 日用户暂停时只完成了采样 4/8，并没有保存中途 denoising checkpoint。9 月 20 日收到“继续”后，校验并复用首图/条件阶段，采样从第 0 步重做；历史暂停和失败尝试完整保留，没有声称从第 5 步断点续算。

四阶段仍使用独立进程，原生 `attention_sub_quad` 每批 256 个 query、完整 K/V，`reserve-vram=16`、2 GiB 系统 RAM 下限、28 GiB 估算设备占用保护线。采样前后均有 200 个 INT8 量化层、19,267,584,000 字节量化存储，没有把整个模型强制展开为 BF16。LoRA 使用本机原生 `LoraLoaderModelOnly` 路径，没有修改 ComfyUI 全局源码、启用实验 attention 开关或安装新的包。

| 阶段 | 本次是否重做 | 进程墙钟秒数 | worker 初始化后秒数 | 最低系统空闲 GiB | Torch allocated 峰值 GiB |
| --- | --- | ---: | ---: | ---: | ---: |
| VAE 首图 | 校验后复用 | 15.731 | 6.150 | 8.068 | 9.709 |
| CLIP 条件 | 校验后复用 | 68.398 | 56.970 | 4.823 | 16.173 |
| 8 步采样 | attempt 2 完成 | 1472.508 | 1365.589 | 4.826 | 20.358 |
| 音视频解码 | attempt 1 完成 | 103.993 | 79.539 | 10.201 | 9.709 |

进程墙钟包含 worker 启动、库导入及退出；两列不应混用。高清采样 Torch reserved 峰值 21.939 GiB、估算设备已用峰值 22.420 GiB；设备数值仍是统一内存池遥测，不冒充独占物理显存。VAE 使用模型原生的 256 像素空间分块和语义时间分块，逐段向 CPU 输出；没有套用旧 Wan 的 temporal 参数。所有阶段进程均已退出。完整按 SHA 绑定的结果在高清候选 `qa/execution-summary.json`、`run.json`、各阶段结果和日志中。

实际检查得到 107 个严格递增时间戳的视频帧，4.458 秒视频与 4.480 秒解码音频相差约 21.7 ms；左侧静态墙面相邻 RGB 均值最大跳变为 0.424/255。全 107 帧的人脸顺序联系表及 12 个全景/手部采样显示人物、服装和黑沙发保持稳定，存在前倾、歪头、眨眼和小手势，末帧姿态不同于首帧。因此仍按手动播放一次、保持不透明末帧处理。

CPU Whisper 本地转写耗时 122.030 秒，独立识别为“你回来了今天想一起做什么”；用于字幕的标点为“你回来了，今天想一起做什么？”。原始双声道各自峰值为 0.935564 / 0.923996，没有任一原声道超过 full-scale。检查脚本的 mono 等功率混音分析峰值为 1.303683，这是两个声道叠加后的分析信号，不能据此称原始 AAC 已削波。因此保留原始音视频字节，没有无必要地再次有损编码。

`qa/visual-review.json` 的 `usable_native_av_preview` 只表示已实际查看的预览可接入原生播放器，用户验收状态为 pending。ASR 不等于音色或逐音素口型验收。这次首批仍只有固定台词问候；站起、离场、换装、返回以及与下一动作匹配的首尾衔接仍需分别生成和检查。旧“下一次 124 帧试跑”的计划已被上述实际 107 帧结果替代。

下载器默认 dry run；只有显式 `--download` 执行获批的五文件下载。它拒绝非官方 HTTPS 重定向、非固定版本、越出共享模型目录的路径、不同的现有正式文件和未识别的 partial；已完成文件必须通过预期大小和完整 SHA-256 校验。所有生成图或视频仍需额外实际验证，未把未知 ZIP 的工作流装进本机执行。
