# AI Friends Next — Project Status & Roadmap

> Updated: 2026-09-01
>
> This document records the current agreed development state of **AI Friends Next / 赛博女友系统** and should be treated as the project continuation baseline.

## 1. Current product direction

AI Friends Next is a native Windows desktop companion focused on making **小棉** feel like a persistent, warm desktop partner rather than a conventional chat application.

Current technical baseline:

- C++20 / Win32 native application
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
- Runtime Tuning V4 native Win32 control center

Current GitHub stable baseline at the time of this update:

`de0528ec04fa09232b1241d7960aeda069601567`

Commit:

`完成 Runtime UI V4 重构与视觉统一`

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
- TTS runtime controls integrated into Runtime Tuning V4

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

- Separate native `在线 API 用量` window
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

## 5. Runtime Tuning V4 UI

### UI-V4 — Runtime control center

**PASS / Frozen**

The previous monolithic tuning UI was reworked into independent pages:

- `DialogueTuningPage`
- `CharacterTuningPage`
- `TtsTuningPage`

`CharacterTuningWindow` now owns the shared shell, navigation, page header and common Save / Reload / Restore actions.

Current V4 visual baseline includes:

- Left-side navigation
- Card-based layout
- Shared teal visual language
- Reusable `RuntimeUiTheme`
- Styled Button / Edit / ComboBox / Checkbox / Toggle / Slider controls
- DPI-aware layout
- Dialogue page aligned to its accepted V4 design
- Character page aligned to its accepted V4 design
- TTS page aligned to its accepted V4 design
- Online API Usage window aligned to its accepted V4 design

Important regressions fixed during the V4 work:

- Cross-page control overlap caused by the old page-switching approach
- Runtime page ownership / switching rewritten around independent page objects
- Trackbar rendering issues
- Excess page-wide repaint / flicker during slider drag and edit focus changes
- Default focus rectangles on styled buttons
- TTS help-text clipping and layout crowding

Current decision:

- Keep the native C++ / Win32 Runtime UI.
- WPF was evaluated as a future Control Center option but is **not planned for migration now**.
- Reconsider WPF only if the management UI grows substantially in page count or complexity and native UI maintenance becomes a real development bottleneck.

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

The largest remaining experiential gap is **continuous character life / physical presence**.

The next development direction should therefore focus on making Xiaomian feel alive even when no conversation is happening, rather than immediately adding more backend utilities.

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
- Reuse of the existing approximately 33 ms animation tick

Goal:

Add subtle, low-frequency life motion on top of the existing `Idle / Thinking / Reacting` state-motion system without changing the semantic activity-state machine.

Implemented architecture:

`CharacterRuntime → CharacterMotion + CharacterLifeAnimator → composed CharacterMotionTransform → Renderer`

Important implementation constraints:

- No new `CharacterActivityState` values
- No new worker thread
- No new timer
- Reuse the existing approximately 30 FPS animation tick
- Preserve existing `CharacterMotion`
- Character Life is an additional stateful transform layer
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

This leaves a clean future path for:

`Base State Motion + Life Motion + Interaction Motion = Final Transform`

### V1-B — Life Runtime Tuning

**In Progress / Not accepted**

Expose only useful high-level controls, likely including:

- Life Enabled
- Breath Strength
- Breath Min / Max Period
- Idle micro-motion strength
- Idle Min / Max Interval

Do not expose every internal scheduling constant.

### V1-C — Blink Renderer Support

**Planned after V1-A / V1-B**

Blinking should not create a seventh expression.

Planned design:

- Matching closed-eye bitmap per existing expression
- Renderer keeps current open expression bitmap
- Matching closed-eye bitmap can be alpha blended using a `blinkAmount`
- Missing blink asset must leave the current open expression visible
- Missing blink asset must never fall back to Idle

Potential assets:

- `idle_blink_closed.png`
- `smile_blink_closed.png`
- `happy_blink_closed.png`
- `shy_blink_closed.png`
- `thinking_blink_closed.png`
- `surprised_blink_closed.png`

### V1-D — Blink Assets + Final Polish

**Planned**

Suggested blink timing:

- Normal blink interval approximately 3.2–7.0 seconds
- Blink duration approximately 180–220 ms
- Small internal probability of a double blink
- Blink paused during the initial Reacting pulse
- Blink allowed during Idle / Thinking and the held Reacting-expression period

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

## 13. Roadmap after Character Life

### Priority 2 — I1 Physical Interaction

Possible interactions:

- Head click → blink / tiny recoil / smile
- Repeated head click → shy or mild annoyance reaction
- Body click → small contextual reaction
- Preserve double-click-to-chat behavior

Favor immediate native reactions rather than LLM calls.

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

Do not prioritize these before Character Life and emotional continuity are stable.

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
- Full WPF Control Center migration

## 15. Next-session starting point

Unless priorities change, the next implementation discussion should start from:

> **V1-B — Life Runtime Tuning**
>
> Complete and runtime-accept the high-level Character Life configuration path before starting blink renderer support. Keep V1-A motion behavior as the frozen default baseline.
