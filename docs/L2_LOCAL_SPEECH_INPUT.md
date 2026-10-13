# L2 · 本地录音、识别与自动轮流练习

## 2026-10-03 · 现有面板显示收音与语音组件状态

- 练习“语音状态”详情读取已有收音快照：阶段、最近错误、识别接口已核对／运行时已加载及关闭收音失败。没有完成检查时明确标记未确认，不把 API 可用或模型加载当成麦克风正常；已有组件错误继续使用原 `PracticeSpeechInput::Describe` 中文说明。此详情不新增探测、录音或模型加载。
- 同一 Error 状态下诊断改变，或收音快照字段改变，会刷新现有只读滚动详情；错误原文保留全文。TTS 缺件、模型检查与重试反馈也位于该现有面板；文字练习、已有朗读句子的手动词句核对及 Provider 依赖说明在详情中，不评估发音。实际 ASR 运行时与声音载荷是否可用仍待实机验收。
- Native Release 最终主程序／陪练测试构建通过；当前语音恢复专项 **177 检查**和完整陪练 **7707 检查**分别通过，重叠不相加。只使用替身和项目隔离目录，真实 Host、模型 API、麦克风和扬声器均未启动；八张最终原生图已实看，实际 HWND DPI96，144 仅目标布局。ASR 后端和 Frozen 首装流程没有修改。见[回执](../output/validation/practice-voice-recovery-20261003/receipt.json)。


## 2026-10-01 · Vulkan 显卡识别

- 使用同一固定 whisper.cpp 1.8.3 和 large-v3-turbo-q8_0 模型，新增 `AIFRIENDS_ASR_BACKEND=cpu|vulkan`，默认构建仍为 CPU；本机 Release 目录已部署独立 Vulkan 构建。显卡为 AMD Radeon 8060S，现有驱动提供 Vulkan 1.4。没有换模型、驱动或系统安装。
- 项目内编译工具使用官方 Khronos glslang 16.6.0（约 13.7 MB）及 Vulkan-Headers SDK 1.4.341.0（约 3.1 MB），固定下载地址和 SHA-256。`scripts/prepare-practice-vulkan-tools.ps1` 校验现有归档并准备工具；仅显式传 `-Download` 时下载。CLI 适配器只用于构建，保留依赖源码的固定提交和干净工作树。GPU 运行时只依赖系统 Vulkan loader。
- 只读后端探针确认实际模型使用 `Vulkan0`；GPU 构建拒绝静默回落 CPU。C ABI 主接口仍为 V1，新增的可选 `AIFriendsGetPracticeAsrBackend` 只返回后端名称，不输出音频或转写正文。
- 验证使用同一公开英语音频：4 秒样例三次为 1.85／0.494／0.485 秒，11 秒样例为 1.84／0.532／0.542 秒；首次模型加载约 1.64 秒。三次文本一致，4 秒结果也与 CPU 基线一致。预热后的 4 秒中位数从 CPU 的 15.04 秒降为 0.494 秒；首次推理包含 GPU 初始化开销。该结果不等于所有语言、设备及与 TTS 共用显卡时的全面实机结论。
- 当前 DLL：`build/bin/Release/runtime/asr/AIFriendsAsrRuntime.dll`；CPU 回退副本：`build/asr-benchmark/cpu-fast/AIFriendsAsrRuntime.dll`。性能报告为 `vulkan-verified.json` 和 `vulkan-long.json`，仍位于 `build/asr-benchmark/`。

隔离构建命令（先准备项目内工具）：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/prepare-practice-vulkan-tools.ps1 -Download
cmake -S apps/speech-runtime -B build-asr-vulkan -A x64 -DAIFRIENDS_WHISPER_SOURCE_DIR="$PWD/third_party/whisper.cpp" -DAIFRIENDS_ASR_BACKEND=vulkan -DVulkan_INCLUDE_DIR="$PWD/build/vulkan-toolchain/headers/Vulkan-Headers-vulkan-sdk-1.4.341.0/include" -DVulkan_LIBRARY="$PWD/build/vulkan-toolchain/lib/vulkan.lib" -DVulkan_GLSLC_EXECUTABLE="$PWD/build/vulkan-toolchain/bin/glslc.exe"
$env:PATH = "$PWD/build/vulkan-toolchain/bin;$env:PATH"
cmake --build build-asr-vulkan --config Release --target AIFriendsAsrRuntime --parallel 4
```

## 2026-10-01 · CPU 转写加速

- 本机已检查支持 AVX2、FMA、BMI2。识别构建新增 `AIFRIENDS_ASR_CPU_PROFILE=avx2`（默认）和 `portable` 选项；加速构建启用 AVX／AVX2／FMA／F16C，加载前检查 CPU 及操作系统寄存器支持。不支持的机器可构建 portable 版本。没有更换 large-v3-turbo-q8_0 模型、改变语言检测或改写转写正文，C ABI 保持 V1。
- 保留静态 CPU 后端、8 线程上限和现有离线依赖。对比了 Flash Attention，当前 CPU 样例上关闭更快，故继续关闭。没有安装 GPU SDK 或下载模型。已将最终加速 DLL 复制到 Release 主程序的 `runtime/asr` 目录。
- 自动断句的结束静音由 2400 ms 缩短为 1088 ms；保留句首缓冲、句尾保留和半双工的扬声器尾音隔离。较长的自然停顿仍需实机观察是否提前断句。
- 实测使用同一台机器、同一模型、同一公开 `samples/jfk.wav` 的前 4 秒，旧版两次为 109.84／112.12 秒，最终版本为 14.67／15.42 秒，中位数由 110.98 秒降至 15.04 秒（约 7.4 倍），两次转写文本一致。加载时间均约 1.4 秒。该结果只代表这段英语样例，不是实时性能或英俄／中文准确率的全面结论。
- 可复现脚本：`scripts/benchmark-practice-asr.py`。机器上的报告和旧版回退 DLL 在 `build/asr-benchmark/`；测试仅读取现有模型和公开音频，不开启麦克风、不播放声音、不上传录音。

以下 2026-09-16 记录中的“CPU 基线、加速关闭、未运行”描述保留为历史状态。

> 诊断补充 · 2026-09-16：已将四项本地语音识别检查接入“系统诊断”源码，界面检查共 17 项；T0-A 支持包仍保留原 13 项白名单。检查仅查看文件元信息和已观察到的运行状态，不开麦、不加载 DLL／模型、不执行转写。Codex 未构建、运行或测试；新增诊断待用户验收。用户已自行准备的源码、DLL、模型文件保持原样，当前文件是否齐备以重新运行诊断为准。

> 2026-09-16：**第二阶段源码接入完成；运行载荷未准备；未构建、未运行、未实机验收。** 本次先核对本地 `main` / HEAD 为 `24a420e`，完整保留第一阶段的已修改及未跟踪文件。没有执行 build/run/test/benchmark/configure、下载、安装、服务启停或 stage/commit/push。F1–F4、T0-A 仍为 **PASS / Frozen**。本文人工步骤仅供用户执行，不是执行记录。

## 已接入的最小链路

`默认麦克风 → 内存 PCM → Silero VAD → whisper.cpp 原话转写 → 同一 LanguagePracticeSession → 当前聊天 Provider → 原 Qwen3-TTS / PCM 播放器 → 实际播放结束 → 尾音间隔 → 下一轮收音`

- 保留第一阶段第 5 格小条、第 6 格展开面板、独立上下文、键盘草稿及英俄 TTS 接入。不开麦可打字并听回答；关闭朗读仍可使用语音输入。麦克风开关是用户意图，实际打开／加载／收音／转写分别显示。
- 首次进入的麦克风选项默认开启；用户点击“开始练习”后，小棉先开场。若朗读开启，只有请求 ID 匹配且已经发生真实 `PlaybackStarted` 的 `PlaybackCompleted` 才进入尾音等待。之后自动打开设备、断句、转写和发送，不需逐句点发送。
- 麦克风失败时显示“未就绪”并停止自动尝试；按钮仍可关麦。准备好文件／设备后，明确关闭再开启麦克风，或在暂停后继续，才重新尝试。
- ASR 是本机 Native DLL，未引入 HTTP 服务、CLI 临时 WAV、Python 环境或收费识别 API；现有 TTS Python 文件本轮没有新增改动。当前聊天 Provider 仍按第一阶段会话快照工作；若是 DeepSeek，**转写后的文本**和本练习上下文仍经原有聊天 API，产生其原有用量。音频不会发送给聊天 Provider。
- ASR 的 `translate=false`、`language="auto"`、`detect_language=false`（此参数设 true 会变成“仅检测语言”）、`no_context=true`，不提供 initial prompt、grammar、旧转写上下文或纠错指令。直接拼接识别输出，仅会话入口去掉首尾空白。纠错与中文解释由已有聊天模型在回复中完成，不回写或美化 ASR 原文。
- 自动语言检测保留英语／俄语练习中的中文求助；短句、夹杂语、口音和实际识别正确率仍须实机验证，不能从“模型支持语言”推导识别质量 PASS。

## 固定版本、来源和文件

| 内容 | 固定值 | 官方来源 |
| --- | --- | --- |
| whisper.cpp / 内含 ggml | **v1.8.3**，提交 `2eeeba56e9edd762b4b38467bab96c2517163158`，使用完整且干净的 Git checkout | [固定提交](https://github.com/ggml-org/whisper.cpp/tree/2eeeba56e9edd762b4b38467bab96c2517163158)、[版本说明](https://github.com/ggml-org/whisper.cpp/releases/tag/v1.8.3) |
| 识别模型 | 多语言 `ggml-large-v3-turbo-q8_0.bin`，**874188075 字节** | [固定模型版本](https://huggingface.co/ggerganov/whisper.cpp/blob/0b364b566045a405be7225ee1e415a073e04da77/ggml-large-v3-turbo-q8_0.bin) |
| Silero VAD | **v6.2.0** 的 GGML `ggml-silero-v6.2.0.bin`，**885098 字节** | [固定 VAD 版本](https://huggingface.co/ggml-org/whisper-vad/blob/9ffd54a1e1ee413ddf265af9913beaf518d1639b/ggml-silero-v6.2.0.bin) |
| 应用桥接模块 | `AIFriendsAsrRuntime.dll`，本项目 C ABI v1；由上述固定源码及 `apps/speech-runtime` 单独构建 | 本项目源码，不是上游的 `whisper.dll` |

whisper.cpp v1.8.3 官方变更明确包含 Silero v6.2.0。没有增加独立 ONNX Runtime 或其他 Silero Python 依赖。上游 ggml 版本随固定提交一并固定，不使用系统 ggml。

模型 SHA-256（桥接 DLL 首次加载时实际检查，不只比文件名）：

```text
ggml-large-v3-turbo-q8_0.bin
317eb69c11673c9de1e1f0d459b253999804ec71ac4c23c17ecf5fbe24e259a1

ggml-silero-v6.2.0.bin
2aa269b785eeb53a82983a20501ddf7c1d9c48e33ab63a41391ac6c9f7fb6987
```

这些值来自官方模型页面的 SHA-256 / Git LFS pointer，**不是 Xet hash**。下载应取得完整二进制，不能把几百字节的 LFS pointer 或错误网页改名充当模型。不匹配时停止本次语音输入，可继续键盘，不自动换模型。

本次只读检查时，`third_party/whisper.cpp`、仓库 `runtime/asr`、`build/bin/Debug/runtime/asr` 和 `build/bin/Release/runtime/asr` 都不存在。没有扫描用户其他目录或假定机器上已有载荷。

## 用户准备与放置

普通主项目的构建命令和依赖保持原状；主项目只编译录音／状态机及小型接口声明，**不添加 ASR 的 add_subdirectory、FetchContent、ExternalProject 或模型下载步骤**。可先只构建主程序验收键盘和缺失提示。

需要识别能力时，由用户自行准备：

1. whisper.cpp 固定提交的干净完整 Git checkout，建议放在仓库 `third_party/whisper.cpp`，或者任意明确的本地目录。保留 `.git` 供版本检查；不使用只含头文件的下载，也不在依赖源码目录内构建。
2. 用 Windows x64 MSVC 工具链，在独立 `build-asr` 目录编译本项目桥接 DLL。配置阶段只读检查本地 Git 提交及工作树；不匹配即失败，没有联网补齐分支或 submodule 的流程。
3. 从上表官方来源手动准备两份模型。无需 whisper-server、whisper-cli、ffmpeg、SDL 或 Python 包。
4. 将桥接 DLL 和模型放到**实际运行的 `AIFriendsCharacterHost.exe` 旁边**的如下位置。Debug、Release、安装版是不同目录，不会互相隐式寻找或复制。

```text
<CharacterHost.exe 所在目录>/
  runtime/asr/
    AIFriendsAsrRuntime.dll
    models/
      ggml-large-v3-turbo-q8_0.bin
      ggml-silero-v6.2.0.bin
    licenses/
      whisper.cpp-LICENSE
```

例如当前 Debug 输出使用：

```text
C:/Projects/Personal/AIFriendsNext/build/bin/Debug/runtime/asr/AIFriendsAsrRuntime.dll
C:/Projects/Personal/AIFriendsNext/build/bin/Debug/runtime/asr/models/ggml-large-v3-turbo-q8_0.bin
C:/Projects/Personal/AIFriendsNext/build/bin/Debug/runtime/asr/models/ggml-silero-v6.2.0.bin
```

以下命令**仅提供给用户，Codex 没有执行**。在仓库根目录、依赖已由用户准备好后，单独构建：

```powershell
cmake -S apps/speech-runtime -B build-asr -A x64 -DAIFRIENDS_WHISPER_SOURCE_DIR=C:/Projects/Personal/AIFriendsNext/third_party/whisper.cpp
cmake --build build-asr --config Release --target AIFriendsAsrRuntime
```

产物为 `build-asr/bin/Release/AIFriendsAsrRuntime.dll`。手动复制到上述目标目录，再手动放置模型；源依赖的 `LICENSE` 可保存为 `licenses/whisper.cpp-LICENSE`。本轮不扩展或更改现有安装器／TTS 载荷脚本，ASR 尚未进入自动安装包。

该首轮 DLL 固定使用 **CPU**，whisper / ggml 静态链接，关闭 GPU、OpenMP、原生 CPU 专属指令、外部系统 ggml 及下载功能。无需给 TTS 环境安装 CUDA／Python 包。此选择提供独立、可复现的基线；**大模型首次校验／加载和 CPU 转写可能较慢，不能承诺实时速度**。若实机延迟不合适，再明确决定 CPU 指令集／GPU 后端；本轮没有静默安装 SDK 或更换模型。

## 录音、断句与半双工边界

| 环节 | 源码口径 |
| --- | --- |
| 录音设备 | Windows 默认麦克风，WinMM `waveIn`，16 kHz / 单声道 / PCM16，内存中转换 float32。设备打开和 `waveInStart` 都成功才显示收音 |
| 驱动缓冲 | 48 × 512 samples，约 1.536 秒上限；全部占满视作可能丢音，停止本轮并提示，不悄悄发送残句 |
| VAD | 固定 Silero；每 256 ms 评估最多 1.024 秒滚动窗口。v1.8.3 API 每次重置 LSTM，故提供重叠上下文，只消费最新 8 个概率，避免重复计时 |
| 起始确认 | 连续 3 个 32 ms 帧概率 ≥ 0.5；保留 512 ms 句首缓冲。有效语音累计至少 160 ms；能量电平仅用于显示，不冒充 Silero |
| 句尾 | 概率降至 0.35 以下累计约 **2.4 秒**才结束；中间恢复语音则重新计时。没有开口时可一直等待，静音不发送 |
| 单轮上限 | **60 秒**，到上限先处理该段并在字幕说明；提交保留 320 ms 尾部，较短有效语音仅补零到 1 秒分析窗 |
| 识别中 | 停止设备；本地生成的结果只以本轮 token 交给 UI，不自动落盘、不写日志 |
| 生成／播放中 | 收音关闭；共享 TTS 有准备中的请求也禁止开麦，不仅检查“已经有声音” |
| 完成后 | 仅匹配的实际播放完成可开始 **1.2 秒**尾音等待，随后由当前状态决定是否再收音。已取消或失败的播放不视作完成 |
| 失败处理 | 模型缺失／损坏／ABI 不符、麦克风失败、3 秒不返还音频、录音过载、VAD／ASR 失败均停止本轮；键盘仍可用，明确重试后再尝试，不自动无限重试 |
| 关闭设备失败 | 检查 reset / close 的结果；若驱动不确认关闭则单独提示、阻止自动再开麦，不冒充已停止，不继续识别；仅明确重试关闭或应用退出再处理 |

2.4 秒断句与 1.2 秒尾音是首轮参数，不是实机校准结果。较长房间混响、外放音量、噪声、蓝牙延迟、用户长时间想词都需要实际验收。没有实现全双工插话或声学回声消除，也没有用文本相似度删除“疑似小棉”来掩盖回录。

## 取消、草稿与旧事件

- 录音设备有独立互斥锁。UI 取消先推进输入代次、清空未交付结果，再同步 `waveInStop/reset/close`；无需等待 VAD、模型推理或载入完成。打开设备前在同一设备锁内再核对代次，防止“取消后才打开设备”的竞争。
- 一次识别工作持有不可变 token。加载前后、录音循环、转写前后和 UI 接收均核对；ASR 的 abort callback 在推理计算中检查代次。旧结果最多被丢弃，不能追加一次或多次消息，也不能改写新草稿。
- 输入框取得焦点、切换键盘、关麦、暂停、隐藏、结束、退出都会取消输入。键盘文本与语音文字走相同 `Submit` 和历史；录音代码没有写键盘草稿的接口。
- 系统挂起同样暂停，唤醒不自动恢复麦克风。
- “回到语音”保留未发送草稿；仅在麦克风意图开启、未暂停、无错误阻塞、无聊天请求、无任何 TTS 请求、尾音等待结束时重新录音。
- TTS 请求 ID 在取消前清空。旧 PlaybackCompleted 不直接驱动开麦，未知／过期 PlaybackStarted 也必须是播放器当前请求才可能暂停练习；不能开启下一段收音。
- 朗读失败／取消后暂停自动轮流，等待明确继续；用户关闭朗读是独立操作，可在尾音等待后继续语音输入。TTS 尚未就绪时可继续打字，或关朗读后再用语音输入，不将无声状态当作播放完成。
- 已有提醒／日常朗读在开始前暂停练习并让出共享播放器，不重做提醒功能。暂停中返回的聊天结果留在会话内，继续时才考虑朗读。
- ASR 模型在成功加载后留在当前进程内供后续轮次复用，应用退出释放；结束练习立即停止收音，但不卸载常驻模型。初次校验／模型加载没有强制终止线程，取消后绝不开麦，等当前加载阶段自然返回再清理。原聊天 HTTP 请求仍沿用第一阶段超时和迟到结果隔离。

## 数据边界与改动位置

- PCM 仅存在于驱动缓冲、滚动窗口及最多一分钟的内存段中；没有 WAV/录音文件、上传、音频日志或诊断支持包字段。whisper / ggml 日志回调置为不输出，关闭 print/realtime/debug；错误 UI 只使用本地固定说明。
- 转写结果直接进入原独立练习会话；不调用日常聊天提交、个人记忆提取、提醒／备忘录／待办操作。英文／俄文／中文原文没有额外中间存储。
- `PracticeSpeechInput`：设备、取消、Silero 端点、后台识别及有界内存。
- `LanguagePracticeSession`：自动轮流、同一文字入口、播放事件／尾音条件与草稿隔离。
- `apps/speech-runtime` 与 `shared/protocol/PracticeAsrApi.h`：独立离线构建、固定版本、模型校验、C ABI、本地转写。
- `LanguagePracticeWindow` / `FloatingToolVisuals`：启用真实麦克风选择／重试，显示真实输入电平和状态；沿用第一阶段排版和资源。
- `TtsCoordinator.h`：只增加 UI 线程读取当前请求的查询，用于半双工。TTS Python 环境、F1–F4 业务及 T0-A schema／支持包保持原状。

## 系统诊断中的语音识别检查

沿用现有 Native 逐项采集、控制中心本地管道和 WPF 诊断列表；原 13 项顺序、ID、业务检查保留，在末尾追加四项。进度总数由 Native 返回，现有 WPF 动态显示 17 项，无需新的协议或管理页面。

| 检查项 / 固定 ID | 展示和检查范围 |
| --- | --- |
| 语音识别模块 / `asr_module` | 显示当前主程序实际寻找的 DLL 完整路径；区分缺失、不可读、空文件和文件可读。显示所需 whisper.cpp / 桥接接口版本，以及本进程是否已经在真实加载中验证接口、完成引擎版本核对；诊断本身不加载 DLL |
| 语音转写模型 / `asr_model` | 固定模型的实际目标路径、可读性、当前字节数与要求的 874188075 字节；下载不完整或只有 pointer 文件时不标作已准备 |
| Silero 语音检测模型 / `asr_vad` | 固定 Silero 文件目标路径、可读性、当前字节数与要求的 885098 字节 |
| 语音识别运行状态 / `asr_runtime` | 已加载／未加载，正在加载、打开设备、实际收音、检测到语音、转写或停止；练习暂停／键盘输入、独立麦克风与朗读意图；最近一次失败原因使用固定错误枚举，驱动未确认关闭单独报错 |

诊断不读取模型正文或重算大文件 SHA-256，避免在 UI 线程进行数百 MB 的检查。大小符合只表示这次文件元信息检查符合；完整 SHA-256 仍由用户开始实际语音练习时的既有加载流程核对。若进程内已有已加载模型，只报告该副本当时通过校验，不宣称磁盘文件此刻仍与它一致。麦克风开关开启、文件齐全或引擎加载成功均不等价于实机识别／防回录 PASS。

放好文件后点控制中心“重新运行诊断”更新文件结果。最近一次真实加载或设备失败不会被只读诊断伪装成恢复成功；需要在练习里明确关闭再开启麦克风，才进行新的尝试。诊断不会重试输入、改变开关、清空草稿、触发下载或改变 Provider。

运行观测只包含枚举和布尔值，跨线程通过短时锁复制，不读取 worker 持有的模型指针、录音或转写文字。完整路径只用于当前控制中心显示；新增四项及其状态、路径都不进入 T0-A 支持包，原 `diagnostics.json` 仍只导出 13 个固定 ID 和受限状态。支持包唯一必要适配是让原白名单数量断言绑定固定的 13 项常量，而非扩展后的界面总数，未更改导出字段。

本次未改变识别 DLL 的 C ABI；已有配套 DLL 无需因这项诊断改动重新构建。用户构建主程序和控制中心后可检查：首次未加载状态、缺失／不完整文件提示、正确 Release／Debug 目标路径、17 项进度、练习中的真实状态及诊断不会开启麦克风；导出支持包仍为原白名单。

## 由用户执行的验收

| 场景 | 需要看到的实际行为 |
| --- | --- |
| DLL／任一模型缺失，模型 hash 不符 | 不打开麦克风、不自动下载；清楚提示；键盘往返和现有朗读仍可用 |
| 系统诊断 | 共 17 项，新增四项给出文件位置与实际观察状态；点击诊断不打开麦克风、不加载模型、不改变练习；仅文件检查正常不作为语音实机 PASS |
| 第一次模型载入 | 有真实“校验／加载”状态，完成后设备成功才显示“正在听”；不把文件存在当作模型已接通 |
| 英／俄连续至少 5 轮 | 开始一次后自动收音、断句、转写、聊天、朗读、再收音；每轮原文只出现一次 |
| 中间想词 0.5／1／2 秒 | 短暂停顿不提前提交；句尾约 2.4 秒后自然接话。按实际说话习惯决定是否调整参数 |
| 中文“慢一点”“再说一遍”“这句话什么意思” | 在英语和俄语会话都可识别求助，解释后仍是同一话题；ASR 不主动翻译原话 |
| 外放完整回答及重播 | 播放期间设备停止；实际结束及尾音间隔后才重开；字幕中不出现小棉自己的回答作为“你” |
| 讲话中、正在断句、ASR 中切键盘／暂停／结束 | 设备及时关闭；旧结果不发送；编辑草稿完整保留；旧播放事件不重开麦克风 |
| 暂停后很快继续／结束后快速开始 | 延迟完成的前一轮不能进入新轮，不重复提交；设备不会在后台偷偷重开 |
| 关麦但开朗读；开麦但关朗读 | 两个开关独立；文字／语音使用同一个上下文；未发送键盘草稿始终不被 ASR 清空 |
| 设备权限拒绝、占用、USB 拔出、极慢处理 | 明确失败且停止本轮，键盘可用；不会无限推理或用虚构转写代替 |
| 聊天失败、TTS 失败、真实提醒到时 | 输入不失控重开；已有提醒仍正常；恢复需要的明确操作与提示一致 |
| 静音／噪声、很短的中文求助、60 秒长句 | 静音不发送，短帮助不被强制翻译；长句有明确上限说明；测实际误触发与漏字 |
| 结束后检查数据／支持包 | 个人记忆与现实工具未新增练习内容；没有录音文件或转写日志；T0-A 仍符合白名单 |
| 延迟与资源 | 分别记录冷载入、ASR、LLM、TTS 与尾音等待；确认 CPU 基线是否满足可接受等待，不将源码接入记成性能 PASS |

只有用户准备载荷并实际完成以上检查，才能分别记录“语音链路真实接通”“连续对话实机通过”“防回录通过”。目前三者均未宣告通过。
