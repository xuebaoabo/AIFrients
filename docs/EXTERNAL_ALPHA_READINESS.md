# External Alpha Readiness — 外置模型与首次有声体验

> 模型外置接入源码修改完成，等待用户 Build / 载荷准备 / Release 安装与实机验收。
> 不是 External Alpha PASS，不进入 E1；代码路径说明不是实机验收结论。

## 分发与所有权

现有主路径仍为 CMake install staging → AIFriendsNextPackager → 单文件 Setup。随包运行依赖必须完整，用户另外下载完整模型；缺少通用模型权重不再阻止正式打包。

| 随包资源（产品拥有） | 外置资源（用户拥有） |
| --- | --- |
| Native、assets、完整自包含 WPF/.NET | 完整 Qwen3-TTS 模型目录 |
| workers/tts、私有 Python 标准库/DLL/第三方包 | 根目录配置、生成配置、文本 tokenizer 文件 |
| fast_talker.py、fast_code_predictor.py、streaming_codec.py | model.safetensors 或索引及全部权重分片 |
| 小棉 clone_2.wav、reference.txt、许可材料 | speech_tokenizer 配置、预处理配置及权重 |

私有环境位于 InstallRoot/runtime/python；算法在 runtime/tts/benchmark，声线在 runtime/tts/voices/xiaomian。安装包不含 runtime/tts/models。外部模型仅由 voice.modelDir 引用和读取，不复制、递归导出或删除；新选择必须在 InstallRoot 和应用数据树以外，Native 后台检查解析后的路径。已有有效保存路径及 onboarding 保持兼容。模型移动或磁盘离线时保留保存路径并提供重新选择入口。

prepare-tts-payload.ps1 不再接受 -ModelDirectory，只重建固定的 build/external-alpha/tts-payload。它拒绝输入与 staging 重叠、链接祖先/重解析点以及不可移植的依赖路径，重建时去掉上一版 staging 的模型残留，不清理原始输入。原 Python/venv/算法/声线仅被读取。Manifest v2 明确 modelDistribution 为 external-user-owned，记录全部随包文件长度、SHA-256、依赖版本和实际统计。

Installer 脚本在 configure 前与 CMake install 后检查必需运行文件、许可、manifest、SHA-256、条目上限和实际总大小。旧 manifest/模型 staging 被拒绝；CMake 只安装明确的 Python、算法、声线、许可及清单路径。未放宽缺文件检查，未改变现有包格式、Installer、Uninstaller 或全局保存体系。

## 普通用户下载与设置

推荐 [Qwen/Qwen3-TTS-12Hz-1.7B-Base 官方模型页面](https://huggingface.co/Qwen/Qwen3-TTS-12Hz-1.7B-Base)。First Run 和 WPF 声音页均提供下载说明、打开官方页面、选择文件夹、检查并加载和真实试听。

下载完整模型，不能只保存一个权重或 Git LFS 指针文件。选择直接包含 config.json、generation_config.json、tokenizer_config.json、vocab.json、merges.txt、preprocessor_config.json、model.safetensors（或 model.safetensors.index.json 与全部分片）、speech_tokenizer 的那一级。不要选择其父目录或 speech_tokenizer 子目录。该子目录需要其模型配置、预处理配置及权重；保持官方其他配套文件完整。

模型可以放在用户自选磁盘，需足够空间；放在软件安装与应用数据目录之外，配置后不要随意移动。应用提供运行环境和默认参数，普通用户无需跟随 Python 环境安装教程。模型下载不等于 GPU 兼容。本轮没有自动下载器、模型市场或后端切换。

本机 .cache/huggingface/download 的根目录及 speech_tokenizer 文件元数据均记录下载 revision **fd4b254389122332181a7c3db7f27e918eec64e3**。这是已观察到的本机来源记录；已验收运行所用权重与该快照的完整一致性仍**待确认**，本轮未读取全部权重做哈希，不能凭同名、元数据或结构检查宣称真实性认证。

## Native、草稿与真实试听

WPF 只显示文件夹对话框并通过已有 tuning values/action 提交路径，不扫描文件、不写业务 JSON、不启动 Python。Native 复用 voice.modelDir；voice.modelsRoot 只用于原有发现，明确选定的外部目录不受发现列表限制，不触发兄弟目录扫描。绝对 Unicode 路径由现有 RuntimeTuningStore UTF-8 JSON 保存，旧相对路径继续相对 InstallRoot 解析，不依赖工作目录。

Native 后台只检查所选目录的必要元数据、分片索引和有限大小的 safetensors 头部/长度，验证索引所引用分片、不完整/LFS 占位或截断权重，拒绝脚本自动映射。结构通过后才交给现有 Worker 异步加载；Worker 启动前再次检查，使用本地目录、safetensors 和禁用远程代码的加载参数。HF/Transformers 离线限制仅设置在 Worker 进程内，覆盖依赖内部加载，不修改系统环境或全局 Python，也不静默下载/换缓存模型。

页面分别展示草稿路径、当前运行完整路径、已保存路径，以及“文件结构检查通过”“模型正在加载”“模型加载成功”和试听结果。草稿选错或加载失败不会保存新路径；可修正后再检查加载，或用全局撤销恢复保存值。加载失败保留协调器已有旧模型回退。回退 Ready 不会被当作新模型加载成功。普通声音预设保留模型路径；全局恢复默认仍重置模型选择，确认文字提示仅清除路径、不删模型。撤销/恢复默认沿用原来的显式模型应用语义。

新安装模型路径为空，Host/First Run/管理页可正常启动，显示“尚未配置语音模型”。缺少私有 Python 时不会静默使用开发机 C:\AI；正式目标机必须使用完整随包运行环境。

本地 CMake 构建会探测 `C:/AI/Qwen3-TTS/.venv/Scripts/python.exe`，把路径写入 EXE 旁的 `tts-python.development.txt`，因此普通 `cmake --build` 后可直接用原来的 `Start-Process` 命令启动。其他开发环境可通过 CMake 的 `AIFRIENDS_DEVELOPMENT_TTS_PYTHON` FILEPATH 缓存项指定绝对路径，设为空可禁用。重新配置时始终更新该文件，包括写入空值，避免沿用旧配置。运行时优先级为显式 `AI_FRIENDS_TTS_PYTHON`、随包 Python、本地开发路径文件；显式环境变量无效时仍报错。开发路径文件使用 UTF-8 和绝对路径，不修改全局环境或用户语音设置，不通过 install 规则安装，打包校验也禁止包含该文件。

First Run 使用默认 1.7B Base 小棉声线；WPF 保留已有 Base/CustomVoice 及高级参数能力。真实试听仍走 TtsCoordinator → TtsWorkerClient → PcmPlayer，固定短句不调用 LLM，不写对话、记忆、提醒或主动陪伴。只有有效非零 PCM 被 WinMM 成功提交后，才开放“我听到了”；更换目录、重新加载、新试听、返回/取消及失败使旧确认失效，请求 ID 过滤晚到事件。完成时复核所选模型与实际 Ready 模型一致且已确认听到，随后打开 Composer，不自动发在线测试请求。选择静音或退出稍后继续不能代替完整有声首装验收。

普通回复、Reminder、Proactive 的 Speak 调用、Companion Pause、采样/seed、分段、codec chunk、prebuffer、播放速率/pitch、PCM 队列和缓存策略未做调优。

## 用户之后执行的准备与构建命令

先提供三份算法的真实许可/权属/分发授权材料（可合并为一份），以及小棉参考音频和参考文本的来源与可分发材料。下面两个尖括号参数必须替换成真实材料路径；脚本不会制造授权文件。

在 C:\Projects\Personal\AIFriendsNext 执行：

~~~powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\prepare-tts-payload.ps1 -PythonRoot 'C:\Users\13959\AppData\Local\Programs\Python\Python312' -SitePackages 'C:\AI\Qwen3-TTS\.venv\Lib\site-packages' -BenchmarkDirectory 'C:\AI\Qwen3-TTS\benchmark' -VoiceWav 'C:\AI\Qwen3-TTS\benchmark\clone_2.wav' -BenchmarkLicensePath '<已批准的 parity 算法许可文件>' -VoiceLicensePath '<已批准的小棉参考音频和文本许可文件>'

powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\build-installer.ps1
~~~

第二条命令包含 Release configure、五个分发目标 Build、自包含 WPF publish、CMake install、校验及打包，输出 build/installer/AIFriendsNext-Setup-<CMake版本>.exe。无需通用模型输入。命令成功不代表安装或发声验收。每个候选包记录源码提交、CMake 产品版本、manifest 与 Setup SHA-256、执行者和准备日期；不把运行环境或构建产物加入 Git。

## 人工验收（最多七项）

1. 干净目标机安装：无项目、开发环境变量、外部 Python 或预装 .NET；随包运行环境/算法/声线/许可完整，无通用模型文件，新装显示尚未配置而非 Host 致命错误。
2. 下载完整官方模型，选择包含中文和空格、且不在 modelsRoot 下的路径；正确目录可结构检查并加载，父目录/子目录、缺件、LFS 占位、缺分片与截断权重有明确失败出口，UI 保持可操作。
3. 真实试听：生成前不能确认听到，有效 PCM 后才可确认；换模型/重新加载后需重听。停止、返回、关闭、重试及晚到事件不串会话，取消不能完成 onboarding，完成后 Composer 无自动在线请求。
4. WPF 重新选择：核对草稿/运行/保存路径，错误或不兼容模型不能覆盖已保存可用路径；检查旧模型回退、修正重试、保存/撤销，普通声音预设与无关设置保存不丢模型路径。
5. 随机内容正常聊天真实朗读；重启应用及电脑沿用已保存路径。移动/断开模型磁盘后保留原路径，可重新定位，离线缺件不会联网下载或换缓存模型。
6. 保留此前静音、Companion Pause、Reminder/Proactive 语义；默认重置提示清楚，外部模型在导出、数据重置、更新、卸载后不被复制/删除，聊天与凭据边界保持既有行为。
7. 记录目标 GPU/驱动、冷加载、真实输出、Release 安装/更新/卸载及失败恢复证据；记录脚本报告的最终文件数/总字节数/主要组成及 Setup 能否实际分发和启动。

## 剩余问题与验证边界

- parity 算法、小棉参考音频/文本的真实授权材料仍需补齐；模型外置不补足这些材料。
- 本轮未准备载荷或生成 manifest/Setup，实际随包文件数、体积、哈希与分发可行性待用户执行确认。上一轮仅静态观察到 site-packages 约 4.96 GB；未删减这些依赖，不宣称外置后包一定小于 2 GB。现有 65,536 条目限制保留；超大自解压 EXE 的 Windows 启动/分发限制仍需实测，若受限需另行确认分发方案。
- 冻结依赖仍为 Python 3.12.10、qwen_tts 0.1.1、transformers 4.57.3、torch 2.12.0+rocm7.14.0；未升级。cuda:0 只是当前设备字符串，不能证明 NVIDIA CUDA 兼容。NVIDIA/其他 GPU、最低显存/驱动与干净机便携性尚无本轮实机证据。
- 本轮仅阅读相关源码/本机小型元数据、修改文件和 git diff --check；未 configure / build / publish / run / test / benchmark，未启动 Python/Worker/推理/GPU 探测，未下载、准备载荷、打包、安装/卸载、pip install、commit / push。

用户已明确希望解决语音生成延迟、停顿和卡顿；本轮不实施，待模型外置接入验收后定向处理。
