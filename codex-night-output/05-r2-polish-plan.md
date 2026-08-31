# AIFriendsNext R2 Polish Plan

## Decision

Do not implement R2 effects in this change. V1 now has the required character,
scene, placement, expression, Activity motion, mode routing, and first-line
graphics recovery surfaces. Additional rendering architecture should be driven
by manual acceptance and measurements, not added speculatively.

## Release-content corrections

Priority: high, content-owned.

1. Replace the 1586 x 992 companion background with a true 2560 x 1600 source,
   preserving composition and color. The current source is valid but incurs
   about 1.61x upscale.
2. Resolve expression filename semantics with the content owner. Current exact
   same-name mapping follows the requested contract, but visual review reads
   `happy.png` as surprised, `smile.png` as strongest-happy, and
   `surprised.png` as a gentle smile.
3. Remove legacy root portraits from runtime packaging only after confirming
   no external tooling consumes them. They are no longer referenced by the
   native character definition.

Acceptance gate: exact asset manifest, approved contact sheet, native scene
resolution, and no runtime fallback diagnostics with a complete package.

## Measured rendering optimization

Priority: conditional on manual performance data.

V1 redraws the full composition surface at roughly 30 fps. That keeps motion
simple and the layer ordering unambiguous, but also redraws a static background.
Measure CPU/GPU/power first. If cost exceeds the product budget:

1. Split Background, Character, and Foreground into separate DirectComposition
   visuals/surfaces.
2. Redraw static scene layers only on load/resize/device recreation.
3. Animate only the character visual or update a character-sized dirty region.
4. Preserve the same logical scene transform and source foot anchor.

Do not introduce a shader pipeline merely to move/scale one bitmap. A custom
effect is justified only by a separately approved visual requirement.

Acceptance gate: before/after ETW or profiler capture, stable memory/handles,
equivalent screenshots at representative aspect ratios, and no regression in
foreground occlusion.

## Optional foreground polish

Priority: content-dependent.

Add `assets/scenes/companion_space_v1/foreground.png` only when an artist
provides a layer derived from the exact companion composition. It must use a
compatible 16:10 canvas, premultiplied-alpha-safe edges, and the same logical
scene mapping. Then consider configurable foreground opacity if the occlusion
is too strong.

Do not reuse the bedroom foreground. Do not add a general scene graph for one
optional bitmap.

Acceptance gate: pixel alignment under Center Cover at five aspect ratios,
clean alpha edges, and no character occlusion at the face/feet unless intended.

## Accessibility and motion tuning

Priority: medium after visual acceptance.

Expose a small runtime motion policy only if needed:

- enabled/reduced/off
- global amplitude multiplier
- optional animation cadence cap

Keep Activity-specific curves in code for V1. Avoid exposing raw phase,
translation, or easing controls in the already dense tuning panel.

Acceptance gate: reduced mode is visibly calmer, off mode is exactly identity,
and all modes retain six-second Activity/deadline semantics.

## Resident recovery follow-ups

Priority: based on field failures.

1. Monitor the Desktop shell parent and re-enter Desktop after Explorer
   recreates WorkerW/DefView.
2. Add bounded retry/backoff and diagnostic counters if device loss occurs
   repeatedly in the field.
3. Consider occlusion/minimized throttling so continuous Idle motion does not
   render when no user-visible surface can change.

Acceptance gate: scripted Explorer restart and display reset scenarios, no
orphaned child HWND, no retry loop, and a reliable force-restore path.

## Explicitly deferred

- Live2D or skeletal deformation
- mouth frames/lip sync
- bloom, blur, particles, or custom shaders
- generalized SceneManager/scene graph
- generalized AssetManager
- cross-fade expression transitions
- Tauri/WebView action-system port

Each item requires a concrete product goal, asset contract, and measurable
acceptance criteria before it should enter the native host.

