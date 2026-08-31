# AIFriendsNext Preflight Audit

Date: 2026-08-31

## Scope and constraints

This audit covers the native C++20 character host, the supplied `chibi_v1`
character pack, the supplied `companion_space_v1` background, presentation
routing, activity state, and lightweight bitmap motion.

The following commands and processes were intentionally not used:

- CMake configure or generation
- build or link
- `AIFriendsCharacterHost.exe`
- Python TTS worker
- Ollama
- run, test, or benchmark commands
- mutating Git commands

Git inspection was read-only. The starting revision was `9a99922` on `main`.
Before implementation, tracked source was clean and the two supplied asset
directories plus `codex-night-output` were untracked.

## Existing ownership and render path

`CharacterApplication` is the correct composition root. It owns the character
definition/runtime, presentation controller, native windows, renderer, scene
renderer, chat coordinator, TTS coordinator, and tuning state. No second owner
or scene manager is needed for this work.

The existing graphics path is appropriate for V1:

1. WIC decodes PNG files to premultiplied BGRA.
2. Direct2D draws into a DirectComposition surface backed by DXGI.
3. `CharacterRenderer` owns devices, the composition target, the surface, and
   preloaded expression bitmaps.
4. `SceneRenderer` composes Background -> Character -> optional Foreground on
   that surface.
5. `PresentationController` routes Floating to character-only rendering and
   Desktop to scene rendering.

The existing Desktop logical coordinate space is 2560 x 1600. Its Center Cover
transform and character placement transform already use the same scale and
offset, so they should be retained.

## Pre-implementation gaps

| Area | Finding | Decision |
|---|---|---|
| C2/C3 | All six expressions still referenced the legacy root portraits. | Point every expression at the same-name file under `chibi_v1`. |
| C3 fallback | One missing expression aborted the entire character load. | Require Q idle; map a missing/corrupt non-idle Q file to Q idle and log once. Never mix legacy art. |
| C4 placement | Rendering assumed canvas center/bottom rather than a measured foot point. | Use one source anchor `(522, 1510)` for all six aligned canvases. |
| S1 | Scene paths still targeted `bedroom_night`. | Target `companion_space_v1`. |
| S1 fallback | Foreground was mandatory, so a background-only scene could not load. | Load background and optional foreground independently. |
| S1 dimensions | Supplied background is not the stated native size. | Keep a 2560 x 1600 logical scene and accept near-16:10 source images. |
| M1/M2 | Activity changed expressions but did not produce motion or redraws. | Add a pure steady-clock motion sampler and a separate 33 ms animation timer. |
| R1 | Placement accepted NaN; Desktop DPI handling used screen coordinates for a child window; device loss closed the host. | Validate/sanitize transforms, guard the child DPI branch, and rebuild graphics resources once on recognized device-loss HRESULTs. |

## Asset audit

### Character pack

All six `assets/characters/xiaomian/chibi_v1/*.png` files are valid, fully
decodable, non-interlaced 8-bit RGBA PNG files with a 1024 x 1536 canvas.

At alpha >= 128, the combined strong silhouette stays inside approximately
`x=219..823`, `y=15..1509`. Bottom-region centers vary by less than one source
pixel. A shared source anchor of `(522, 1510)` is therefore stable across every
expression and avoids per-expression cropping or offsets.

The same-name mapping requested by this task is retained:

| Expression | Asset |
|---|---|
| Idle | `chibi_v1/idle.png` |
| Smile | `chibi_v1/smile.png` |
| Happy | `chibi_v1/happy.png` |
| Shy | `chibi_v1/shy.png` |
| Thinking | `chibi_v1/thinking.png` |
| Surprised | `chibi_v1/surprised.png` |

Visual review found a naming/content mismatch: `happy.png` reads surprised,
`smile.png` reads strongest-happy, and `surprised.png` reads like a gentle
smile. The code does not silently reinterpret these names. Asset correction or
renaming is a content decision for R2.

The six root `assets/characters/xiaomian/*.png` files are byte-for-byte copies
of the legacy photoreal portraits. They have incompatible geometry and are not
a safe fallback for the chibi pack.

### Scene background

`assets/scenes/companion_space_v1/background.png` is a valid, opaque RGB8 PNG,
but its measured size is **1586 x 992**, not 2560 x 1600. Its aspect ratio is
1.598790, only 0.0756% away from 16:10. V1 maps it to the 2560 x 1600 logical
scene rectangle, then applies the established Center Cover viewport transform.
This preserves all tuning coordinates but upscales the source by about 1.61x.
Native-resolution replacement remains a quality item.

There is no `companion_space_v1/foreground.png`. Foreground is therefore an
optional layer and the bedroom foreground must not be reused.

## Legacy comparison

The useful legacy behavior is already present in Next: six expressions,
Thinking while a request is active, inferred assistant expression, a six-second
reaction hold, steady-clock deadlines, and cancellation of stale idle
transitions. The legacy seven-emotion/five-action system, mouth frames, CSS
animations, Tauri window host, and placeholder embedded Desktop mode are not
part of this native renderer contract and should not be ported.

## Non-goals

- Live2D
- shaders or custom effects
- a general scene graph or asset manager
- lip sync or mouth-frame animation
- tray/autostart porting
- changes to Chat, Ollama, TTS IPC, PCM streaming, sampling, or runtime tuning
  outside character placement

