# AI Friends Next — Project Status & Roadmap

> Updated: 2026-08-31
>
> This document records the current agreed development state of **AI Friends Next / 赛博女友系统**. Some items may temporarily be ahead of the code currently visible on `main` if the corresponding local commit has not yet been pushed.

## 1. Current product direction

AI Friends Next is a native Windows desktop companion focused on making **小棉** feel like a persistent, warm desktop partner rather than a conventional chat application.

Current technical baseline:

- C++20 / Win32 native application
- D3D11 / D2D / WIC / DirectComposition rendering
- Floating and Desktop presentation modes
- Three-layer scene composition: `Background → Character → Foreground`
- Local Ollama conversation model
- Local Qwen3-TTS voice pipeline
- Compact Composer + floating Reply Bubble
- Local conversation persistence, long-term memory, proactive companion, reminder system, time/presence awareness

## 2. Stable / frozen foundations

### Windows presentation and display

Completed and treated as frozen unless a real regression appears:

- Desktop / Floating presentation lifecycle
- Desktop target monitor selection
- Floating placement restore and cross-monitor dragging
- DirectComposition attach/detach/rebind lifecycle
- Tray icon and Chat/Floating/Desktop/Exit commands
- Settings Alt+Tab semantics
- Floating/Desktop Alt+Tab exclusion
- Character hit testing and drag behavior

### Character visual baseline

Completed and frozen:

- Q-version / chibi Xiaomian visual baseline
- Six face expressions: Idle / Smile / Happy / Shy / Thinking / Surprised
- Desktop and Floating placement/scale baseline
- Runtime motion tuning for Idle / Thinking / Reacting
- Scene composition baseline
- Expression consistency baseline

Current character assets are under:

`assets/characters/xiaomian/chibi_v1/`

Current scene baseline is under:

`assets/scenes/companion_space_v1/`

### TTS V1

TTS V1 is frozen except for genuine bug fixes.

Current baseline includes:

- Qwen3-TTS 1.7B local voice
- Fast Talker / Fast Predictor / Streaming Codec path
- PCM playback pipeline
- Runtime seed / sampling / playback / segmentation tuning
- Existing public `Speak()` integration for normal replies, proactive messages and reminders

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

## 4. Memory system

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

## 5. Proactive companion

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
- More varied statement/question behavior
- Time-of-day context
- Duplicate suppression

### C1-C — Return-aware Proactive Companion

**Implemented / submitted for project continuation; user skipped dedicated acceptance test**

Behavior implemented:

- Uses C1-B `Away → Present` event
- 15-second grace period after return
- User interaction during grace cancels the opportunity
- Normal Chat has priority over proactive return greeting
- Single-consumer Return Event semantics
- `proactive.returnGreetingEnabled`
- Shared proactive cooldown / daily limit / quiet hours / voice settings
- Floating-only
- Reuses existing Proactive worker and anti-repeat behavior

This is not marked PASS because dedicated runtime acceptance was intentionally skipped.

## 6. Reminder system

### R1 — One-shot Reminder

**Core capability accepted / frozen**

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

**Development closed / frozen with known issue**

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

## 7. Runtime context awareness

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

## 8. Current development workflow

Default workflow:

`small Codex stage → light source self-check → user Build → user Run → user visual/device acceptance → targeted fix if needed`

Codex should normally only modify code. Build / Run / runtime acceptance remain user-controlled unless explicitly changed.

Avoid independent large audits and heavy regressions by default.

For future Codex prompts, explicitly state reasoning strength (`Low / Medium / High`).

## 9. Recommended next development direction

The system already has substantial backend intelligence. The largest current experiential gap is **character life / physical presence**.

### Priority 1 — V1 Character Life / Idle Animation

**Recommended next stage.**

Goal: make Xiaomian feel alive even when no conversation is happening, while keeping the existing PNG-based renderer.

Candidate V1 scope:

- Natural automatic blinking
- More organic breathing motion
- Very small body weight shift
- Low-frequency idle micro-motion
- Randomized timing so motion does not look mechanically looped
- Preserve current expression and motion state machine
- No Live2D dependency required

This should be implemented before adding more backend context fields.

### Priority 2 — I1 Click / Touch-style interaction

Possible interactions:

- Click / tap reaction
- Head / face / body hit regions
- Expression + micro-motion response
- Optional short Bubble response
- Avoid turning interaction into a large mini-game system

This is expected to provide a high perceived “desktop girlfriend” improvement for moderate complexity.

### Priority 3 — E1 Emotional continuity

Introduce a small short-term emotional state so Xiaomian does not reset emotionally after every reply.

Examples:

- relaxed
- cheerful
- shy / flustered
- concerned
- low-energy

The state should decay naturally and influence expression / wording without becoming a complex psychology simulator.

### Priority 4 — E2 Relationship continuity

Build a lightweight relationship layer above M2 facts:

- Familiarity
- Interaction style preference
- Stable naming / address tendency
- Relationship warmth progression

Avoid gamified affection meters in the visible UI unless explicitly wanted later.

### Priority 5 — S1 Scene time atmosphere

Reuse the current scene architecture to add subtle time-based ambience:

- Morning / daytime / evening / night lighting variants
- Small foreground effects
- No full scene redesign required

This can make C1-A time awareness visible in the scene rather than only in dialogue.

## 10. Secondary roadmap

Useful later, but not immediate priority:

### Visual / interaction

- V2 expression transition polish
- V3 richer character actions: wave, stretch, turn, sleepy motion, small happy hop
- I2 richer drag interaction
- Dynamic foreground ambience such as leaves / fireflies / rain
- Multiple selectable scenes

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

Defer for now:

- TTS V2 emotional voice redesign
- Audio-driven lip sync
- Live2D-style full rigging
- R3 recurring reminders / reminder management window

## 11. Next-session starting point

Unless priorities change, the next implementation discussion should start from:

> **V1 Character Life / Idle Animation — design the smallest PNG-based animation stage that adds visible life without destabilizing the frozen visual/motion baseline.**

Before coding, define the V1 motion set, timing/randomization model, how it composes with existing Idle / Thinking / Reacting states, and what should be runtime-tunable versus fixed in V1.
