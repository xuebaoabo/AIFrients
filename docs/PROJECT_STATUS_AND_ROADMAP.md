# AI Friends Next — Project Status & Roadmap

> 当前状态 · 2026-09-16（Floating 大小）：核实原“角色大小”仅绑定 Desktop 缩放；现已在“角色与外观”增加独立 **悬浮角色大小 0.5×–2×**，默认 1× 保持原尺寸，实时预览与保存／重载／默认值接入现有流程。Desktop 原参数改名“桌面角色大小”，两种模式各自保存；自定义 Floating 尺寸同步窗口视口、屏幕工作区及 DPI 处理。**仅源码完成，未构建／运行／测试，待用户验收。** 保留陪练、诊断及已有全部改动，F1–F4、T0-A 保持 **PASS / Frozen**。范围和验收见 [FLOATING_CHARACTER_SCALE.md](FLOATING_CHARACTER_SCALE.md)，以下为历史记录。

> 当前状态 · 2026-09-16（陪练诊断）：系统诊断新增识别模块、转写模型、Silero 模型和运行状态四项，共 **17 项**；显示当前程序实际目标路径、文件可读性／大小、已实际验证的接口／加载状态及固定失败原因。纯只读检查，不启动模型或麦克风，不执行识别，不将文件准备误记为实机 PASS。T0-A 支持包仍是原 **13 项白名单**，F1–F4、T0-A 保持 **PASS / Frozen**；既有陪练和用户准备的依赖文件保留。**本轮源码完成，未构建／运行／测试，待用户验收**。说明见 [L2_LOCAL_SPEECH_INPUT.md](L2_LOCAL_SPEECH_INPUT.md#系统诊断中的语音识别检查)，以下为历史记录。

> 当前状态 · 2026-09-16（陪练第二阶段）：先核对本地 `main` / HEAD 仍为 `24a420e`，保留第一阶段全部已修改及未跟踪文件。用户确认本地 whisper.cpp 后，固定 **v1.8.3 + Silero v6.2.0 + ggml-large-v3-turbo-q8_0**；真实录音、仅本地原话转写、自动轮流、2.4 秒断句、实际播放结束后的 1.2 秒尾音等待及过期事件隔离已接入源码。**当前缺少识别 DLL、模型和依赖源码，未构建／运行／实机接通，不能记为 PASS。** 普通主项目构建不联网、不依赖 ASR 载荷；额外 DLL 使用独立离线构建，未更改 TTS Python 环境。F1–F4、T0-A 保持 **PASS / Frozen**。未执行 build/run/test/benchmark、下载、安装、服务启停或 stage/commit/push。准备清单、固定来源和验收见 [L2_LOCAL_SPEECH_INPUT.md](L2_LOCAL_SPEECH_INPUT.md)，第一阶段设计见 [L1_LANGUAGE_PRACTICE.md](L1_LANGUAGE_PRACTICE.md)。以下为历史记录。

> 当前状态 · 2026-09-16：用户确认 **F1–F4、T0-A 全部 PASS / Frozen**。本轮只读核实本地 main／origin/main 与 GitHub 最新 main 均为 `24a420e5acc340b48235f9940b7c40b4b800efc2`（T0-A验收通过），初始工作区干净。新增 L1 英语／俄语陪练阶段 1：小语音条、按需展开、独立临时上下文、键盘／草稿、中文帮助及现有 TTS 的多语言请求接入已完成源码，**未构建、运行或验收**。用户另有指定识别方案，待提供名称／接口；**麦克风、识别、自动轮流语音未接通**，不可记为 PASS。仅修改代码及必要文档，未下载模型、安装依赖、启停服务或 stage/commit/push。详情和人工验收见 [L1_LANGUAGE_PRACTICE.md](L1_LANGUAGE_PRACTICE.md)。以下旧状态保留为历史。

> 当前状态 · 2026-09-15：用户确认 F1–F4 均已实机验收，全部 **PASS / Frozen**。本轮仅补 P0-F 尚缺的 **T0-A 本地产品事件与诊断支持包**，状态为 **源码完成 / 待用户验收**；不将源码接入记为运行验收通过。核对时 `main`、HEAD、本地 `origin/main` 引用均为 `bc6d356c9b68a709403fd6c9a383542d3757bf82`，工作区初始干净；未 fetch、切换分支、合并、回退、清理或提交。F1–F4 仅加入本轮必要事件旁路，不改变既有业务、外观及数据删除边界。事件口径、工程上限、支持包白名单、未定义统计及人工验收见 [T0_A_LOCAL_EVENTS_AND_SUPPORT.md](T0_A_LOCAL_EVENTS_AND_SUPPORT.md)。本轮未执行 build/run/test/benchmark/configure/publish、安装、模型下载、GUI 自动化或服务启停，未读取真实用户数据。以下条目中的“待验收”等旧状态均保留为历史记录，以本条为当前状态。

> F3 update · 2026-09-14：基础专注条、25 分钟计时与临时安静条件已接入源码；本轮补充 72 DIP 轻量圆球、点击展开、完全隐藏、横条/圆球拖动及进程内位置保留，切换形态不重置计时。保留手动聊天、原有提醒、语音/字幕、F1/F2 数据及工作区已有聊天/模型配置改动。未执行构建、运行或测试，等待用户实机验收；未扩展统计、循环休息、自定义时长、待办绑定或提醒快捷卡。当前范围见 [F3_FLOATING_FOCUS.md](F3_FLOATING_FOCUS.md)，以下为历史记录。

> 纸页对照修正 · 2026-09-14：按用户原图局部继续校准两页圆形标记、间距和字号；取消转换按钮第二行小字，辅助编辑操作移到页脚，并修正用户报告的字号 C4244。按用户澄清将“记一下”改名“备忘录”，保留独立待办页。未重新构建、运行或测试，待用户新截图验收。最新视觉参数见 [F1_FLOATING_MEMOS.md](F1_FLOATING_MEMOS.md) 开头与 [素材说明](../assets/ui/floating/README.md)。

> F2 update · 2026-09-14：用户认可当前 F1 视觉并授权继续。待办小页、新增/编辑/删除、完成/恢复、备忘录转待办及来源 ID 防重复已完成源码接入；沿用当前纸页，独立保存待办与草稿，补齐双草稿退出及导出/重置。未执行构建、运行或测试，待用户实机验收；不进入专注或提醒快捷卡。当前范围见 [F2_FLOATING_TODOS.md](F2_FLOATING_TODOS.md)，以下 F1 条目为历史记录。

> F1 视觉返工 · 2026-09-14：用户第二张运行截图仍未达到原图目标；已继续将无文字纸页素材接入实际窗口，统一素材裁剪与轮廓阴影，调整为 432 × 524 DIP 纸页和更大字体，取消绿色整块选中底并修正卡片比例。业务与草稿流程沿用前轮；本轮未构建、运行或测试，等待下一张真实截图，尚未完成视觉验收。详见 [F1_FLOATING_MEMOS.md](F1_FLOATING_MEMOS.md)。

> F1 update · 2026-09-14: Floating 右键轻量菜单、备忘录小书页 CRUD、本地持久化、进程内草稿保护及导出/重置接入已完成源码实现，待用户 Build / Run / 实机验收。保留既有左键交互、多外观、行走、语音连续播放和字幕路径。待办、专注及新的提醒快捷卡入口禁用；本轮不进入下一阶段。范围、数据边界与人工验收步骤见 [F1_FLOATING_MEMOS.md](F1_FLOATING_MEMOS.md)。以下原更新时间与稳定提交记录为历史记录。

> Updated: 2026-09-06
>
> This document records the current agreed development state of **AI Friends Next / 赛博女友系统** and should be treated as the project continuation baseline.

## 1. Current product direction

AI Friends Next is a native Windows desktop companion focused on making **小棉** feel like a persistent, warm desktop partner rather than a conventional chat application.

Current technical baseline:

- C++20 / Win32 Native CharacterHost with an on-demand .NET 10 / WPF Control Center
- D3D11 / D2D / WIC / DirectComposition rendering
- Floating and Desktop presentation modes
- Three-layer scene composition: `Background → Character → Foreground`
- Dialogue provider selection: local Ollama or DeepSeek API
- DeepSeek API key stored with Windows Credential Manager
- Local Qwen3-TTS voice pipeline
- Compact Composer + floating Reply Bubble
- Local conversation persistence and long-term memory
- Reminder system
- Proactive companion behavior
- Local time and presence / return awareness
- Online API usage monitoring with token, cache, latency, source and estimated-cost statistics
- Independent WPF Control Center (UI-C2), retaining Native ownership of all runtime business logic
- P0-S1 Privacy & Companion Boundaries V1: PASS / Frozen (user Build / Run / runtime accepted)
- External Alpha external-model integration: Source modified / awaiting user Build, runtime payload preparation, Release installation and hardware acceptance

Historical GitHub stable baseline recorded by the 2026-09-06 update (the current baseline is at the top of this document):

`7b26a5a2dcb73d501fa893babf141eb5ae39f55e`

Commit:

`feat: 新增 WPF 控制中心 / Add WPF control center`

The current working-tree WPF startup, compatibility, cached-page and refresh/flicker fixes are part of the accepted baseline. Preserve them when continuing development. Current source and `docs/UI_C2_CONTROL_CENTER.md` supersede historical Win32 management-UI descriptions.

## 2. Stable / frozen foundations

### Windows presentation and display

Completed and treated as frozen unless a real regression appears:

- Desktop / Floating presentation lifecycle
- Desktop target monitor selection
- Floating placement restore and cross-monitor dragging
- DirectComposition attach / detach / rebind lifecycle
- Tray icon and Chat / Floating / Desktop / Online API Usage / Exit commands
- Settings Alt+Tab semantics
- Floating / Desktop Alt+Tab exclusion
- Character hit testing and drag behavior

### Character visual baseline

Completed and frozen:

- Q-version / chibi Xiaomian visual baseline
- Six face expressions: Idle / Smile / Happy / Shy / Thinking / Surprised
- Desktop and Floating placement / scale baseline
- Runtime motion tuning for Idle / Thinking / Reacting
- Scene composition baseline
- Expression consistency baseline

Current character assets are under:

`assets/characters/xiaomian/chibi_v1/`

Current scene baseline is under:

`assets/scenes/companion_space_v1/`

### TTS V1

**PASS / Frozen except genuine bugs**

Current baseline includes:

- Qwen3-TTS 1.7B local voice
- Fast Talker / Fast Predictor / Streaming Codec path
- PCM playback pipeline
- Runtime seed / sampling / playback / segmentation tuning
- Existing public `Speak()` integration for normal replies, proactive messages and reminders
- TTS runtime controls available on the WPF Control Center 声音 page, using the existing Native operations

Known long-text throughput limitations are accepted for now. Do not restart TTS tuning as part of unrelated feature work.

## 3. Conversation and interaction status

### CUI-1 — Compact Composer + Reply Bubble

**PASS / Frozen**

- Removed traditional visible chat history UI
- Compact multi-line Composer
- Enter send / Shift+Enter newline / IME guards
- Floating Reply Bubble with bounded wrapping and timeout
- Bubble positioning follows actual character geometry

### CUI-2 — Interaction polish

**PASS / Frozen**

- Double-click Xiaomian opens Composer
- Bubble click opens Composer
- Tray Chat entry
- Draft preservation
- Desktop interaction semantics preserved

## 4. Dialogue providers

### D1-A — DeepSeek Provider V1

**PASS / Frozen**

Implemented and runtime-accepted:

- `ChatProvider::{Ollama, DeepSeek}`
- Local Ollama remains available but is no longer a startup requirement
- DeepSeek API support through WinHTTP
- DeepSeek endpoint kept inside the chat layer
- Built-in DeepSeek model selection
- Windows Credential Manager storage for the DeepSeek API key
- API key is not persisted in `runtime_tuning.json`
- Existing configured key is not repopulated into the edit box
- Empty save keeps the existing key
- New non-empty key replaces the stored key
- Key can be explicitly cleared
- Provider changes apply to subsequent Conversation / Memory / Reminder / Proactive LLM calls
- No automatic provider fallback

Current default compatibility behavior keeps existing Ollama configuration semantics intact.

### D1-B — Online API Usage Monitor V1

**PASS / Frozen**

Implemented and runtime-accepted:

- WPF Control Center `用量与费用` page (the former native usage window has been removed)
- DeepSeek usage parsed from actual API response fields
- Prompt / cache hit / cache miss / completion / total token tracking
- Source classification: Conversation / LongTermMemory / Reminder / Proactive / Other
- Success / failure, HTTP status and latency metadata
- Estimated DeepSeek cost using the pricing profile stored with each record
- Today and month aggregation based on Windows local date
- Monthly source distribution
- Recent-call list
- Manual DeepSeek account-balance refresh
- JSONL persistence under LocalAppData
- Usage history survives application restart
- Ollama calls do not create Online API usage records
- Usage storage contains metadata only and does not persist prompt / reply / memory / reminder text, API keys, authorization headers or raw request / response bodies

## 5. WPF Control Center and companion boundaries

### UI-C2 — Full WPF Control Center Migration

**Completed / Runtime Accepted**

`AIFriendsCharacterHost.exe` owns Character, Presentation, Chat, TTS, Memory, Reminder, Proactive and the Control Center Named Pipe server. `AIFriendsControlCenter.exe` owns only the management UI, starts on demand and exits when closed. Character rendering, Composer, Reply Bubble, Tray and FirstRun remain Native.

The seven accepted management pages are:

| Page | Current capabilities |
| --- | --- |
| 常规 | AI/voice/proactive presets, presentation, topmost and startup |
| 对话与陪伴 | Provider/models/credential management, existing Proactive and Reminder settings |
| 声音 | Existing Native voice tuning, model apply and preview |
| 角色与外观 | Placement, display, life/motion/roam and expression preview |
| 数据与备份 | Existing export, clear, reset and local-data management |
| 用量与费用 | Local usage summaries, five sources, recent calls and manual balance lookup |
| 系统诊断 | Existing Native diagnostics and progress |

WPF uses .NET 10, C# 14, WPF UI 4.3.0 and AIFriendsTheme. Preserve page-instance caching, responsive cards/scrolling, accepted startup/refresh behavior and the shared SettingsSession/global Save, Undo, Reload and Defaults semantics. The former native management windows are removed; do not restore them. IPC remains Named Pipe protocolVersion 1 with 64 KiB frames. See `docs/UI_C2_CONTROL_CENTER.md` for the accepted migration baseline.

### P0-S1 — Privacy & Companion Boundaries V1

**PASS / Frozen**

- Added an eighth page, `隐私与边界` (`--page privacy`), next to data management. It shows local data categories, current Native provider, online context/credential boundaries and current non-upload behavior. Navigation reuses the existing `data` and `ai` pages. Existing Proactive fields and general presets stay in place.
- This page is outside SettingsSession and hides SaveBar. Pause 1 hour, 2 hours, today, tonight and resume are immediate commands. Visible-page queries refresh Native state; WPF only formats the returned UTC timestamp for display.
- `boundaries.get`, `boundaries.pause` and `boundaries.resume` use the existing pipe and UI-thread command dispatch. Pause accepts only `oneHour|twoHours|today|tonight`. Responses contain provider, pauseActive, pauseUntil (UTC ISO timestamp, empty when cleared), proactiveEnabled, returnGreetingEnabled and persisted; no credentials or conversation/memory/reminder text.
- `ProactiveCompanionState` now contains `companionPauseUntilFileTime`. State-store v1 strictly accepts the original version/localDate/dailyCount/lastShownAt fields and loads with no pause. v2 strictly adds companionPauseUntil; saves write v2 with the existing UTC ISO/FILETIME conversion and atomic replacement. RuntimeTuningConfig and Online API Usage schemas are unchanged.
- Native computes duration from the application time, today to the next local midnight and tonight to the next local date at 08:00. Local-calendar conversion preserves wall-clock semantics across DST. Duration is limited to 1–1440 minutes; an unspecified temporary pause means 120 minutes.
- Common direct requests are parsed locally: `先别打扰我`, `我想安静一下`, `晚点再聊`, `先让我自己待会儿`, `今天别找我`, `今天想一个人待着`, `今晚别找我`, `今晚让我安静一下`, `一个小时别找我`, `接下来三小时别主动找我`, `先别打扰我两个小时`, `半小时别找我`, `30 分钟别找我`, and explicit resume phrases. Whole-message matching avoids locally executing quoted, negated or mixed requests.
- Only request-like boundary candidates that cannot be resolved locally call existing `CompleteAuxiliary` with `Other` usage source. Exact members, allowed actions/kinds, integer limits and bounded output are validated. Invalid JSON, unknown/extra fields, out-of-range durations or parser failure leave pause unchanged. Ordinary non-candidate chat adds no boundary API request.
- Parsing runs inside the existing ConversationCoordinator request worker before chat configuration validation. Completion carries the optional operation back to a small CharacterApplication callback on the existing UI completion path, before the normal-chat success check. A reliably parsed pause therefore still applies when the main chat fails. A short transient fact block lets successful normal chat acknowledge the accepted boundary naturally. No new worker owns or writes proactive state.
- CharacterApplication applies pause/resume in memory before saving. Persistence failure keeps the in-process boundary, logs locally and reports persisted=false to WPF. Applying a command also advances the existing interaction epoch, invalidating older proactive generations.
- The shared `IsProactiveEligible` has one high-priority pause gate for Idle, Return Greeting and final generation display. Expired timestamps are treated as inactive without a new Native timer or repeated writes. Reminder delivery/bubble/voice, user chat, normal reply TTS and character behavior retain their existing paths.
- Xiaomian's normal prompt adds concise rules for respecting quiet, no blame/pressure/guilt/exclusivity and truthful capability claims. Proactive-specific instructions remain unchanged. M2 adds only a transient-boundary exclusion while retaining durable-preference extraction and the existing extraction path. Native FirstRun reuses the AI page body for the short DeepSeek/context/Credential Manager notice.

The user subsequently completed Build / Run / runtime acceptance and explicitly froze P0-S1. Preserve its Companion Pause, Reminder and normal chat/TTS boundaries unless a genuine regression appears.

User Debug Build command (from the existing configured project root):

```powershell
cmake --build build --config Debug --target AIFriendsCharacterHost AIFriendsControlCenter
```

The accepted P0-S1 runtime pass covered the boundary implementation represented by the local `487860b` commit. The observed remote `origin/main` remains `7b26a5a`; do not infer that the remote already contains P0-S1.

### External Alpha Readiness — complete local voice delivery

**模型外置接入源码修改完成，等待用户 Build / 载荷准备 / Release 安装与实机验收**

The Release path requires a prepared application-private Python 3.12 runtime, the frozen Qwen3-TTS dependency snapshot, three dynamically imported parity algorithms, Xiaomian reference audio/text and distributable license/provenance files. The universal model, its tokenizer and configuration files are external and user-owned. Users download the complete official Qwen/Qwen3-TTS-12Hz-1.7B-Base directory and select it in First Run or WPF. Native checks the exact folder asynchronously, loads local resources, retains draft/effective/saved distinctions and persists the existing voice.modelDir only after a new selection loads successfully. Preparation rebuilds only its owned staging, writes a v2 SHA-256 manifest and rejects old bundled-model residue. Package format, Packager, rollback, uninstall and user-data architecture remain unchanged.

Native FirstRun now uses the existing coordinator/worker/player chain for a fixed real-TTS preview. Worker Ready is not treated as audible success: a request-scoped playback-start event backed by a successful WinMM PCM submission is required before user confirmation. Cancellation, retry, late-event suppression and playback failure remain inside the existing Native ownership boundary. Normal reply, Reminder and Proactive speech retain the same public `Speak()` path; Companion Pause semantics are unchanged.

See [External Alpha Readiness](EXTERNAL_ALPHA_READINESS.md) for sources, commands, blockers and the ordered manual acceptance route. This source state is not an External Alpha PASS.

用户已明确希望解决语音生成延迟、停顿和卡顿；本轮不实施，待模型外置接入验收后定向处理。No E1 entry is implied.

## 6. Memory system

### M1 — Recent conversation persistence

**PASS / Frozen**

- UTF-8 JSONL persistence
- Up to 20 recent User / Assistant messages
- Atomic save
- Stable Assistant Final only
- Corrupt history is nonfatal

### M2 — Long-term memory

**PASS / Frozen**

- Independent long-term memory store
- Structured categories and importance
- Add / replace / delete / none operations
- Stable IDs
- Max 40 memories
- Asynchronous extractor
- Current memories injected as compact factual context into normal chat
- M2 remains independent from M1

## 7. Proactive companion

### P1 — Proactive Companion

**PASS / Frozen**

Supports:

- Idle-based proactive messages
- Cooldown
- Daily limit
- Quiet hours
- User presence gating
- Fullscreen / presentation suppression
- Floating-only display
- Persistent proactive daily state

### P2 — Proactive Companion Polish

**PASS / Frozen**

Added:

- Optional proactive voice
- Recent proactive anti-repeat cache
- More varied statement / question behavior
- Time-of-day context
- Duplicate suppression

### C1-C — Return-aware Proactive Companion

**Implemented; dedicated runtime acceptance intentionally skipped**

Behavior implemented:

- Uses C1-B `Away → Present` event
- 15-second grace period after return
- User interaction during grace cancels the opportunity
- Normal Chat has priority over proactive return greeting
- Single-consumer Return Event semantics
- `proactive.returnGreetingEnabled`
- Shared proactive cooldown / daily limit / quiet hours / voice settings
- Floating-only
- Reuses the existing Proactive worker and anti-repeat behavior

Do not automatically reopen this stage unless a real regression appears.

## 8. Reminder system

### R1 — One-shot Reminder

**Core capability accepted / Frozen**

Supports:

- Relative minute reminders
- Today / tomorrow clock time
- Tomorrow dayparts
- Local persistence
- Cross-restart pending reminders
- Desktop / Floating delivery
- Optional reminder voice
- M1 context continuation

### R2 — Reminder Management

**Development closed / Frozen with known issue**

Implemented management capabilities include:

- List pending reminders
- Cancel all
- Cancel latest
- Cancel specific reminder
- Same-text reminders with independent stable IDs
- Ambiguous-target protection
- Reschedule
- Deterministic local List / Cancel All fast paths
- Structured local operation results so LLM cannot claim success when local mutation failed
- Internal extractor JSON isolation
- Reminder delivery text no longer forces the `提醒你` prefix

Known issue intentionally deferred:

- **Past-time reminder rejection is not fully reliable in actual use.**

The user explicitly chose not to continue spending development time on this issue. Do not reopen it unless it becomes materially disruptive.

## 9. Runtime context awareness

### C1-A — Local Time Context

**PASS / Frozen**

Normal Chat receives ephemeral factual context:

- Local date `YYYY-MM-DD`
- Weekday
- Local time `HH:MM`
- Daypart

The context is not persisted to M1 or M2 and does not create additional LLM requests.

### C1-B — Presence / Return Awareness

**PASS / Frozen**

- Uses Windows `GetLastInputInfo()` only
- 5-minute Away threshold
- 15-second background poll
- `Unknown / Present / Away` state machine
- Startup does not create a false Return event
- Detects `Away → Present`
- 5-minute Recent Return window
- Normal Chat can consume a Return event once
- Context remains process-local and ephemeral

### C1-D — Companion Runtime Snapshot

**Deferred / Not started**

A unified runtime snapshot was considered, but intentionally postponed. Do not start this automatically in the next development session.

## 10. Current development workflow

Default workflow:

`small Codex stage → light source self-check → user Build → user Run → user visual/device acceptance → targeted fix if needed`

Codex should normally only modify code. Build / Run / runtime acceptance remain user-controlled unless explicitly changed.

Avoid independent large audits and heavyweight regression work by default.

For future Codex prompts:

- Explicitly state reasoning strength: `Low / Medium / High`
- State reasoning strength once before the prompt and once inside the prompt
- Explicitly state: `Codex 只修改代码；不要执行 build/run/test/benchmark`

## 11. Current highest-priority product gap

The system already has substantial backend intelligence, configuration, dialogue-provider flexibility and management UI.

The character-life baseline now has two presentation-specific roles:

- **Desktop** presents Xiaomian as a fixed part of the scene and uses **Scene Ambient Life**.
- **Floating** presents Xiaomian as an action-oriented desktop companion. Its Idle foundation is stable and neutral; its sense of life comes from Blink, explicit activity-state motion and future character actions / Roam.

The multi-frame Idle Blink, Floating Character Action System foundation and R0-A Floating root-movement primitive are runtime-accepted and frozen. R0-B's same-monitor Floating Idle auto-roam Root behavior, scheduling and cancellation are also runtime-accepted. Its original front-facing Walk visual was rejected because the apparent forward/backward gait did not match horizontal Root movement. R0-C replaced only that visual layer with direction-aware side-walk clips and its current 2D baseline is accepted and frozen. R0-D runtime tuning is also accepted and frozen after the user completed practical pacing adjustment. Roam remains Floating world / root movement and stays separate from ambient breathing, state motion and character visual animation.

## 12. V1 — Character Life

### V1-A — Character Life Motion Core

**PASS / Frozen**

Completed and runtime-accepted:

- Stateful `CharacterLifeAnimator`
- Continuous subtle Breathing
- Soft Sway and Soft Settle
- Stateful Idle micro-event scheduler
- Idle / Thinking / Reacting activity gating
- Base Motion + Life Motion transform composition
- Original implementation reused the then-current approximately 33 ms animation tick

Historical implementation result:

V1-A and V1-B were implemented and runtime-accepted as a general Character Life baseline. Their supported behavior and tuning remain intact, but their product scope is now formally redefined as **Desktop Scene Ambient Life**. This is a scope correction, not a claim that the earlier work was never implemented or accepted.

Goal under the current design:

Add subtle, low-frequency ambient motion on top of the existing Desktop `Idle / Thinking / Reacting` state-motion system without changing the semantic activity-state machine. Floating does not apply this layer.

Implemented architecture:

`Presentation Mode + CharacterRuntime → motion policy → resolved CharacterMotionTransform → Renderer`

Presentation motion policy:

- Desktop Base Motion = existing `CharacterMotion::Sample(...)`.
- Desktop Life Motion = existing `CharacterLifeAnimator::Sample(...)`.
- Desktop composition remains X = base + life, Y = base + life, Scale = base × life, followed by `CharacterMotion::Sanitize(...)`.
- Floating Idle Base Motion = Neutral and Life Motion = Neutral.
- Floating Thinking / Reacting Base Motion = existing `CharacterMotion::Sample(...)`; Life Motion = Neutral.
- Leaving Desktop resets `CharacterLifeAnimator`, cancelling its current event, breathing cycle and idle deadline. Returning to Desktop starts ambient life from a clean state.

Important implementation constraints:

- No new `CharacterActivityState` values
- No new worker thread
- No new timer
- Reuse the shared animation tick; A1-A later raised its sampling rate to approximately 60 FPS without changing motion timing
- Preserve existing `CharacterMotion`
- Character Life is an additional stateful transform layer for Desktop only
- Randomization happens at event boundaries, never frame-by-frame
- Disabled / neutral Life must reproduce the existing motion behavior exactly

V1-A motion set:

#### Breathing

- Continuous but extremely subtle
- Primarily scale-based; avoid obvious vertical bobbing
- Suggested neutral-cycle period: approximately 4.2–5.8 seconds
- Suggested additional scale: approximately 0.10–0.18%
- New randomized parameters are chosen only when returning to a neutral cycle boundary

#### Soft Sway

- Neutral → very slight left/right weight shift → short hold → neutral
- Suggested duration: approximately 2–4 seconds
- Random direction and small strength
- Apparent movement should remain very small and non-distracting

#### Soft Settle

- Tiny downward settle + tiny scale change + smooth neutral return
- Suggested duration: approximately 1–2 seconds
- No jump or bounce behavior

#### Idle micro-event scheduler

- Only one idle micro-event at a time
- Suggested idle interval: approximately 9–18 seconds
- Randomly choose among supported micro-events
- Event parameters are scheduled once per event, not recomputed randomly every frame

### Activity-state gating

#### Idle

- Full subtle breathing
- Idle micro-events enabled

#### Thinking

- Breathing reduced to approximately 40–50%
- Idle micro-events disabled
- Existing Thinking `CharacterMotion` remains authoritative

#### Reacting — active pulse

- Existing Reacting pulse has priority
- Life breathing suppressed to approximately 0–20%
- Idle micro-events disabled

#### Reacting — expression hold after pulse

- Breathing may recover to approximately 50–70%
- Idle micro-events remain disabled

#### Return to Idle

- Breathing returns normally
- Delay idle micro-event scheduling by approximately 3–6 seconds so a reaction does not immediately transition into another random movement

### Transform composition

Recommended composition boundary:

- X: `base + life`
- Y: `base + life`
- Scale: `base × life`
- Final result passes through `CharacterMotion::Sanitize(...)`

This keeps a clean future boundary between Desktop ambient motion and Floating world / root movement. Future Roam must not be added as Character Life or Blink motion.

### V1-B — Life Runtime Tuning

**PASS / Frozen**

Completed and runtime-accepted:

- Life Enabled
- Breath Strength
- Breath Min / Max Period
- Idle micro-motion strength
- Idle Min / Max Interval
- Runtime live apply
- Save / Reload / Restore through Runtime Tuning V4

These controls remain available and now primarily tune Desktop Scene Ambient Life. `Life Enabled=true` does not override the Floating presentation policy. Do not expose every internal scheduling constant.

### V1-R1 — Presentation-Aware Motion Policy + Blink Visual Stabilization

**Presentation Motion Policy accepted; two-state Blink visual rejected**

Preserved result:

- Desktop remains **Scene Ambient Life**.
- Floating remains an **action-oriented companion**.
- Floating Idle resolves Base Motion and Life Motion to Neutral.
- Floating Thinking / Reacting retain their explicit Base Motion.
- The user runtime-confirmed that Floating no longer breathes continuously.

The discrete Open / Closed full-bitmap Blink still produced visible twitching and flashing while Floating Ambient Life was disabled. This rules out `CharacterLifeAnimator` as the root cause of the Blink defect.

Blink approaches formally rejected:

- Full-character alpha cross-fade
- Open / Closed full-character bitmap swap
- Region-scoped Blink overlay / local patch

These are historical implementations, not planned paths.

### A1-A — Character Animation Clip Foundation + Multi-frame Idle Blink

**PASS / Frozen**

The user runtime-confirmed that the multi-frame Idle Blink looks correct in both Desktop and Floating presentations.

Formal direction:

- Blink is the first multi-frame `CharacterAnimationClip`.
- Animation Clip is visual state, never a motion contribution.
- `CharacterBlinkAnimator` schedules normal and double Blink clip starts; it does not select visual frames.
- The clip timeline maps absolute elapsed time to one ordered visual frame.
- Renderer selects one active full-character bitmap and draws it once at opacity 1.0.
- The shared character animation sampling interval is approximately 16 ms / 60 FPS.
- Existing time-driven Character Motion and Desktop Ambient Life parameters are unchanged.

The first registered clip is `Idle + Blink` only. Its 210 ms sequence is:

`idle → 03 → 04 → 06 → 01 → 02 → 05 → 01 → 06 → 04 → 03 → idle`

All ordinary frames last 16 ms, the closed apex `05` lasts 32 ms, and the final Idle frame lasts 18 ms. Repeated assets reuse cached bitmaps. If any required frame fails to load or does not match the common 1024 × 1536 canvas, the entire clip is unavailable and normal Idle remains visible.

Non-Idle expressions do not use the Idle Blink clip. An expression change during playback immediately cancels the visual clip on the next render and displays the real current expression. Desktop / Floating presentation changes do not cancel a compatible Idle clip because visual animation remains independent from resolved motion.

The frozen Character Visual Animation baseline is:

- Multi-frame full-character `CharacterAnimationClip`
- Exactly one active character bitmap per render frame
- Fixed opacity 1.0 with no cross-fade or overlay
- Approximately 16 ms / 60 FPS shared animation sampling
- Absolute elapsed time to clip-frame resolution

### A1-B — Floating Character Action System Foundation

**PASS / Frozen**

The user completed Build, Run and runtime acceptance, confirming normal Desktop / Floating behavior with no Blink, Thinking or Reacting regression.

Responsibilities:

- Floating-only explicit action lifecycle: no action, start, active playback, automatic completion, cancel and reset
- `CharacterRuntime` remains responsible only for semantic Idle / Thinking / Reacting state
- Thinking and Reacting immediately cancel a lower-priority Floating action
- Entering Desktop resets any Floating action; returning to Floating starts from a clean no-action state
- Full-character visual arbitration is centralized at the application render-composition boundary
- Visual ownership priority is Action Clip → Ambient Blink Clip → current Expression
- An active Action Clip suppresses / cancels Ambient Blink rather than combining two full-character clips
- Action visual playback reuses the same `CharacterAnimationClip` and absolute-time frame resolution as Blink
- Renderer remains unaware of schedulers and draws one selected bitmap at opacity 1.0

A1-B adds no random action scheduling, no concrete action asset, no visible Wave / Stretch / Walk behavior and no action motion contribution. Floating Idle remains Neutral.

Roam boundary for the next stage:

- Roam owns Floating world / root position.
- Walk or other body animation remains a separate Character Visual Clip.
- `CharacterAnimationClip` never changes X/Y or root position.

### R0-A — Floating Root Movement Foundation

**PASS / Frozen**

The user completed Build, Run and runtime acceptance and confirmed there was no regression in existing behavior.

Formal movement layers:

1. Floating World / Root Movement changes the actual Floating Win32 window top-left in virtual-screen pixel coordinates.
2. Character State Motion remains the character-local `CharacterMotionTransform` used by Thinking / Reacting.
3. Character Visual Animation remains the bitmap-only `CharacterAnimationClip` path used by Blink and future body actions.

R0-A adds:

- A separate `CharacterRoamController` owned by `CharacterApplication`, not by Runtime, Renderer, Presentation or ActionController
- Begin, absolute-time Sample, completion, Cancel, Reset and real-window baseline synchronization
- Double-precision logical screen position with integer rounding only when applying `SetWindowPosition`
- Speed-derived movement duration with finite / positive validation and bounded duration
- Target clamping to the movement-start monitor `rcWork`, accounting for the complete unchanged Floating window size
- Safe work-area fallback when the Floating window is larger than the available work area
- The existing approximately 16 ms Animation Tick as the only movement sampling point
- Programmatic-window-move guarding so its own `WM_MOVE` callback does not cancel Roam
- Manual drag and external/system position changes taking priority through immediate Cancel + real-RECT synchronization
- Thinking / Reacting, Desktop entry, presentation/display refresh and shutdown cancellation boundaries
- In-process final-position capture through the existing `FloatingPresentation` saved-rectangle logic
- Existing PositionChanged-driven Reply Bubble following; no second Bubble movement path

R0-A deliberately adds no automatic target selection, random scheduler, visible movement, Walk clip, cross-monitor Roam, pathfinding, root-position UI or tuning controls.

Single-monitor boundary:

- A movement selects its monitor from the real Floating window rectangle when movement begins.
- That monitor's work area remains the movement boundary for the complete primitive.
- Cross-monitor target selection is deferred.

R0-B Walk synchronization is coordinated above both controllers:

- `CharacterRoamController` resolves real window/root position.
- `CharacterActionController` resolves the Walk visual clip.
- Neither controller is merged into the other, and `CharacterAnimationClip` never modifies screen position.

### R0-B — Visible Roam V1

**Root behavior / scheduling / cancellation: PASS / Runtime accepted**

**Original front-facing Walk visual: Rejected for Roam**

Runtime-accepted behavior retained unchanged:

- Floating Idle auto-roam with an 8–15 second initial wait and randomized 12–28 second waits after each completed opportunity
- Grounded horizontal-only movement: target Y preserves the current valid Floating window top, so the first automatic Roam does not vertically snap the character to a new floor
- Target X stays inside the current monitor `rcWork` with a 24 DIP horizontal margin
- Preferred movement distance is 220–520 DIP, with a normal 180 DIP minimum and a reduced safe minimum only when monitor space is constrained
- Same-monitor Root HWND movement through the R0-A primitive, using `SWP_NOACTIVATE | SWP_NOZORDER`
- The original R0-B baseline randomized 100–125 DIP/s once when a Roam began; R0-D changes only this speed source to a runtime-tuned range with a 75–95 DIP/s default
- Root movement and Walk action start and stop together at the `CharacterApplication` Floating behavior-composition boundary
- Manual drag, external Floating position changes, Thinking, Reacting, non-Idle visual semantics, visible Reply Bubble, visible Composer and presentation changes cancel Root movement and Walk together
- Manual movement commits the real Floating RECT and waits a fresh randomized 10–20 seconds before another automatic Roam opportunity
- Floating-to-Desktop cancels movement, Walk and scheduling; Desktop never auto-roams; Desktop-to-Floating synchronizes the real RECT and starts a new initial wait

Rejected visual history:

- `xiaomian_walk_01.png` through `xiaomian_walk_10.png` are retained as legacy assets but are rejected for automatic Roam.
- The original runtime clip used `xiaomian_walk_02.png` through `xiaomian_walk_10.png` as nine front-facing frames at 80 ms each.
- Runtime acceptance found a visual mismatch: Xiaomian appeared to step forward/backward while the Root HWND moved horizontally, producing a sideways-sliding result.
- This rejection applies only to the original Walk visual. It does not invalidate the accepted Root movement, target selection, scheduling, synchronization or cancellation architecture.

### Explicit V1 exclusions

Do not add during V1 unless scope is deliberately changed:

- New Character activity states
- Expression semantic changes
- AssistantExpressionInference changes
- Dialogue / Memory / Reminder / Proactive changes
- TTS changes
- New threads or timers
- Live2D / skeletal rigging
- Independent head / hand / hair transforms
- Click / touch interaction
- Wave / stretch / jump actions
- Scheduler-state persistence

## 13. Roadmap after Roam Runtime Tuning

### R0-C — Direction-aware Walk Visual

**PASS / Frozen**

R0-C replaces only the rejected R0-B Walk visual while preserving the accepted Root / scheduler behavior:

- `WalkRight` is an eight-frame loop using `xiaomian_walk_right_01.png` through `xiaomian_walk_right_08.png` in ascending order.
- `WalkLeft` is an independent eight-frame loop using `xiaomian_walk_left_01.png` through `xiaomian_walk_left_08.png` in ascending order. These files are pixel-level horizontal mirrors of the corresponding Right assets.
- The initial R0-C build used 80 ms per frame and a 640 ms cycle. Direction was correct, but the user found the Walk pacing too fast; R0-D changes the built-in default to 120 ms per frame and a 960 ms cycle. Playback remains absolute-elapsed-time modulo the clip timeline.
- Direction is selected once, before Root movement begins: `targetX > startX` selects `WalkRight`; `targetX < startX` selects `WalkLeft`. Equal or effectively negligible horizontal distance does not begin Roam.
- The selected direction remains fixed for that complete movement. No frame-by-frame direction reevaluation or turn animation is introduced.
- Right and Left clips independently reuse the common WIC decode, bitmap cache and 1024 × 1536 character-canvas validation path. A failure in one direction does not disable a valid clip for the other direction.
- If the clip matching the planned direction is unavailable, the Roam opportunity does not begin. There is no opposite-direction, Idle, legacy-Walk or runtime-mirror fallback.
- Root movement and the selected loop action receive the same `now` start time. Completion or cancellation stops both; visual ownership immediately returns to the current Idle expression.
- Walk suppression gives the existing Blink scheduler a clean post-Walk random interval when Idle visual ownership resumes.
- No Renderer flip, negative scale, source-rectangle reversal, shader mirror, Renderer direction state, new timer, new thread or new activity state is added.
- The R0-B delays, distance selection, speed, work-area margin, same-monitor boundary, target Y, linear absolute-time interpolation and cancellation rules remain unchanged.

R0-C result: Xiaomian's body-facing direction now agrees with the actual horizontal Root movement direction. The current 2D baseline is accepted and frozen. Walk is still not equivalent to commercial skeletal-animation quality, but it is acceptable for the current product version and further asset micro-tuning is not a productive use of development time.

### R0-D — Roam Runtime Tuning

**PASS / Frozen**

Initial runtime feedback after R0-C:

- The Right / Left body-facing mismatch was resolved.
- Walk animation still felt too fast at 80 ms per frame.
- Root movement still felt too fast at 100–125 DIP/s.

R0-D pacing baseline and scope:

- Built-in Walk frame duration changes from 80 ms to 120 ms, producing a 960 ms eight-frame cycle.
- Built-in Roam speed changes from 100–125 DIP/s to 75–95 DIP/s.
- `RoamRuntimeConfig` exposes only `walkFrameDurationMs`, `speedMinDipPerSecond` and `speedMaxDipPerSecond`.
- Runtime Tuning → Character adds one compact `漫游` card containing `Walk Frame [value] ms` and `Roam Speed [min] – [max] DIP/s`.
- Values persist under the optional `roam` object in `config/runtime_tuning.json`; older files without the object retain compatibility through built-in defaults.
- Roam tuning no longer imposes artificial Walk-frame or speed ranges. Walk duration accepts any positive integer millisecond value; speed Min / Max accept any finite positive DIP/s values while still requiring Min `<=` Max.
- Invalid UI edits retain the previous valid value or speed pair and restore it through the existing focus-loss behavior. Invalid persisted values are repaired by validity validation: non-positive Walk duration and non-finite or non-positive speeds use their built-in defaults, while an invalid Min / Max relationship restores the default 75 / 95 pair.
- The former 50–250 ms and 20–250 DIP/s tuning limits were removed because tactile pacing parameters should not restrict the user's experimentation range; only mathematical and runtime validity constraints remain.
- Walk duration and speed edits update runtime config immediately, but the active Roam keeps its immutable Walk timeline and speed. The next Roam snapshots the latest values.
- Right and Left share one Walk-frame-duration value. Direction selection, independent directional asset validation and the no-mirror Renderer contract remain unchanged.
- New Walk timelines reuse registered frame references and already loaded Renderer bitmaps. Runtime edits do not read or decode PNG files and do not rebuild Renderer resources.
- Speed remains stored and displayed as DIP/s, then converts through the current window DPI before the Roam plan samples one px/s value at its event boundary.
- R0-B intervals, distances, margins, same-monitor targeting, target Y, movement interpolation and cancellation boundaries remain unchanged.

Runtime acceptance result:

- The user completed practical runtime tuning and found that a Walk Frame value of approximately 300–350 ms, paired with a slower Root speed, materially improves the subjective walking result.
- The accepted screenshot showed a Roam Speed preference of approximately 40–60 DIP/s.
- These values are the user's current Runtime Preference. They are not new mandatory Built-In Defaults; the existing built-in defaults remain unchanged.
- Walk Frame and Roam Speed retain no artificial tuning bounds. Validation enforces only a positive Walk duration, finite positive speeds and Min `<=` Max.

R0-D result: Walk and Root-movement pacing can be adjusted from Runtime Tuning without recompiling the application, and the stage is accepted and frozen.

### Character runtime direction after R0

- 3D Character Runtime is **Deferred / Future Option**.
- The current implementation continues on the 2D PNG + `CharacterAnimationClip` + `CharacterActionController` + `CharacterRoamController` route.
- Do not reopen 3D, Live2D or skeletal-runtime work as part of Physical Interaction.

### Priority 2 — I1 Physical Interaction

#### I1-A — Head Touch Reaction Foundation

**PASS / Frozen**

Current first-stage scope:

- Floating presentation only; Desktop interaction remains unchanged.
- A valid head-region single click immediately produces a small deterministic local transform reaction and temporary Smile expression.
- Head geometry is character-defined as a normalized rectangle relative to the actual rendered Character Destination Rect.
- Drag does not trigger touch. Double-click still opens Composer, cancels an in-flight touch and suppresses its final Mouse Up from starting another touch.
- Active full-character actions and Thinking / Reacting semantic activity have priority over touch.
- A successful touch during Roam cancels Root movement and Walk together, captures the real Floating placement and uses the normal subsequent auto-roam schedule.
- Touch suppresses Blink and relies on the existing Blink scheduler's clean reschedule behavior when touch ends.
- Interaction is a separate short-lived visual / motion layer; no `CharacterActivityState` value, timer, thread, LLM, TTS, Memory, Reminder or Proactive call is added.

Runtime acceptance result:

- PASS: Double Click continues to open Composer.
- PASS: Drag is correctly distinguished from a Head Touch click.
- PASS: Thinking / Reacting retain priority over Head Touch.
- PASS: the 400 ms Head Touch motion and temporary Smile override behave correctly.
- PASS: the expression override naturally clears after approximately 1200 ms and restores the current Runtime expression.
- PASS: Blink resumes through its existing clean scheduling path after Touch.
- PASS: Auto Roam is scheduled from Interaction completion and resumes normally after the 12–28 second subsequent interval.
- PASS: Head Touch remains entirely local and does not call LLM, TTS, Memory, Reminder or Proactive paths.

The accepted I1-A foundation is frozen unless a genuine regression appears.

#### I1-B — Repeated Head Touch Continuity

**In development / awaiting user Build, Run and runtime acceptance**

Goal and scope:

- Keep a process-local streak of successful Floating Head Touch interactions.
- A successful Touch within 8 seconds of the previous successful Touch increments the streak; a longer interval restarts it at 1.
- The streak is capped at 5 and is neither persisted nor exposed through Runtime Tuning.
- Streak 1–2 uses the existing Smile expression for 1200 ms.
- Streak 3–5 uses the existing Shy expression for 1500 ms.
- Both tiers reuse the frozen I1-A 400 ms Head Touch motion without new assets.
- A new valid Touch may restart the lifecycle before the previous override completes; its motion and expression duration begin from the new successful Touch time.
- Double Click rolls back the immediately preceding first-click Touch contribution before opening Composer, without delaying ordinary single-click feedback.
- Drag, invalid pointer sequences, Desktop and semantic suppression do not increment the streak.
- Thinking / Reacting and higher-priority Actions cancel the visual override while preserving short-term successful-Touch history.
- Natural completion retains the I1-A one-shot Blink recovery and `ScheduleNextAutoRoam(completionNow)` behavior.
- The streak is short-term interaction continuity only: no annoyance, anger, Body Touch, Relationship, Mood, Memory, LLM or TTS behavior is added.

Later I1 stages may consider annoyance escalation or Body interaction. Preserve double-click-to-chat behavior and favor immediate native reactions rather than LLM calls.

### Priority 3 — E1 Emotional Continuity

Introduce a small short-term emotional state so Xiaomian does not reset emotionally after every reply.

Possible states:

- Relaxed
- Cheerful
- Shy / Flustered
- Concerned
- LowEnergy

State should decay naturally over minutes / hours and bias expression, wording, proactive behavior and idle presentation without becoming a large psychology simulator.

### Priority 4 — E2 Relationship Continuity

Build a lightweight relationship layer above M2 facts:

- Familiarity
- Warmth
- Interaction-style tendency
- Stable naming / address tendency

Avoid visible gamified affection meters unless explicitly wanted later.

### Priority 5 — Character Behavior Layer

Longer-term behavior architecture:

`Context → Character decides behavior → Motion / Expression / Dialogue / Voice`

Most decisions should be **Do Nothing**.

Potential inputs:

- Local time
- Presence
- Mood
- Relationship
- Time since interaction
- Current activity

Potential outputs:

- Do Nothing
- Blink
- Look Around
- Soft Sway
- Sleepy Idle
- Happy Idle
- React
- Speak

This is distinct from the deferred C1-D Runtime Snapshot and should not automatically trigger that work.

### Priority 6 — Scene Atmosphere

Use the existing three-layer scene system for subtle time-based atmosphere:

- Morning
- Daytime
- Evening
- Late night

Possible later foreground ambience:

- Leaves
- Fireflies
- Rain

### Priority 7 — Richer character actions

Later possibilities:

- Wave
- Stretch
- Turn
- Sleepy motion
- Small happy hop

Schedule concrete actions through the Floating Character Action System; do not add them back as persistent ambient motion.

## 14. Secondary / deferred roadmap

Useful later, but not immediate priority:

### Intelligence / continuity

- E3 topic / session continuity
- M3 user-facing long-term memory management
- M4 important shared-event memory
- P3 broader proactive situations
- P4 unified proactive decision layer once proactive triggers become numerous

### Optional system awareness

Only with clear privacy controls:

- Coarse foreground application category awareness
- Battery / charging state
- Coarse system usage state

Do not read screen contents, key contents, clipboard, browser history, camera or microphone simply to increase “awareness”.

### Tool / assistant capabilities

Later possibilities:

- Weather
- Calendar
- Mail
- Application launch / simple desktop actions

These should come after Xiaomian's companion experience is stronger.

### Long-term / high-cost features

Deferred for now:

- TTS V2 emotional voice redesign
- Audio-driven lip sync
- Live2D-style full rigging
- R3 recurring reminders / reminder management window

## 15. Next-session starting point

Unless priorities change, the next implementation discussion should start from:

> **External Alpha local voice payload preparation and Release acceptance**
>
> First provide the missing parity-algorithm and Xiaomian voice distribution/provenance files, then let the user run the documented preparation and installer commands. Validate the resulting package on a clean target environment through FirstRun real TTS, normal chat speech, restart, failure/retry, mute, Companion Pause/Reminder preservation and update/uninstall boundaries. Do not start E1/E2/M4 before this phase is accepted.
