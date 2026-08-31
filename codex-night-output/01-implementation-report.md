# AIFriendsNext Implementation Report

Date: 2026-08-31

## Outcome

The native host now selects the Q/chibi character pack in both presentation
modes, composes the supplied companion background in Desktop mode, applies a
stable measured foot anchor, and drives restrained Activity-based bitmap motion
from a steady clock. Existing Chat/Ollama/TTS behavior and ownership remain
unchanged.

## Milestone status

| Milestone | Status | Implementation |
|---|---|---|
| C2 Q Idle | Complete in source | Default expression resolves to `chibi_v1/idle.png`; both Floating and Desktop consume the same preloaded bitmap map. |
| C3 expressions | Complete in source | Six enum values map to same-name Q assets. Non-idle load failure uses Q idle; Q idle failure is fatal. |
| C4 placement | Complete in source | `CharacterImageGeometry` declares 1024 x 1536 and source anchor `(522,1510)`. Desktop retains scene tuning; Floating retains contain-fit/bottom placement with 4% motion headroom. |
| S1 background | Complete in source | Desktop loads `companion_space_v1/background.png`; missing/invalid background leaves a transparent scene with the character. |
| S2 composition | Complete in source | Draw order is Background -> Character -> optional Foreground, with one Center Cover transform and explicit viewport clipping. |
| M1 motion | Complete in source | New pure `CharacterMotion` sampler provides Idle breathe, Thinking sway, and one-shot Reacting lift/pulse. |
| M2 Activity binding | Complete in source | Runtime records activity start time; every successful assistant completion enters Reacting, including an Idle expression; a separate 33 ms UI-thread timer redraws motion. |
| R1 resident integration | Complete in source, manual acceptance pending | Presentation routing, resize, mode switch, expression preview, child-window DPI guard, Begin/EndDraw pairing, and one-attempt device resource recreation are integrated. |
| R2 polish | Deferred | See `05-r2-polish-plan.md`. |

## Character loading and fallback

Character loading remains transactional at the pack level:

1. Validate character geometry and expression uniqueness.
2. Load and validate Q idle as 1024 x 1536.
3. Load each remaining Q expression once.
4. If a non-idle file is absent, corrupt, or has the wrong canvas, log the
   issue and bind that enum to the already loaded Q idle bitmap.
5. Publish the new bitmap map only after the pass completes.

There is deliberately no fallback to the legacy root portraits. If Q idle is
not usable, startup fails with the existing staged startup error path instead
of creating a mixed-style resident character.

## Placement and transform composition

`CharacterRenderPlacement` remains a destination-space placement with X, Y,
and base scale. `CharacterImageGeometry` adds the source-space canvas and foot
anchor. Drawing composes values in this order:

1. Resolve base placement for Floating or Desktop.
2. Apply normalized motion offsets to the base rendered canvas.
3. Apply the motion scale multiplier about the source foot anchor.
4. Draw the complete RGBA canvas; do not crop per expression.

Desktop tuning defaults remain `(1280, 1500, 0.55)`. With the measured alpha
bounds this yields a strong visible footprint of about 332 x 823 logical scene
pixels and a 100-pixel scene bottom margin. Floating uses the existing 215 x
260 DIP window and auto-fit behavior, reduced to 96% so the reaction pulse does
not clip meaningful alpha.

## Scene composition

The scene has a fixed logical extent of 2560 x 1600. Center Cover computes one
scale and centered X/Y offsets from the actual render viewport. That transform
is used for both the logical scene rectangle and character placement.

Background and foreground load independently. The current companion pack has
only a background. If a future `foreground.png` with a compatible 16:10 aspect
is added beside it, the existing layer order will draw it after the character.
No bedroom layer is mixed into this scene.

The supplied 1586 x 992 background is accepted because its aspect differs from
16:10 by less than 1%. It is scaled into the logical scene rectangle. This is a
functional V1 compatibility choice, not a claim that the source is native
2560 x 1600.

## Activity and motion

`CharacterRuntime` remains the authority for Activity and expression. It now
also stores `activityStartedAt_`, updated on every transition even if the bitmap
does not change. Deadline and phase time use `std::chrono::steady_clock`.

| Activity | Expression behavior | Motion |
|---|---|---|
| Idle | Current debug expression or normal Idle | 3.2 s bottom-anchored breathe with very small sway/lift. |
| Thinking | Thinking bitmap while a request is active | 4.0 s restrained horizontal sway and breathe. |
| Reacting | Inferred Idle/Smile/Happy/Shy/Surprised bitmap | 0.9 s smooth lift/scale pulse; Activity returns to Idle after 6 s. |

Starting a new request, receiving a new completion, failure recovery, debug
override, or shutdown cancels the prior pending idle deadline. Generated motion
is sanitized to finite offsets within +/-5% and scale within 0.8..1.2. Base
placement also rejects non-finite coordinates and non-positive scale.

The existing 100 ms runtime timer still processes chat completions and reaction
deadlines. A separate 33 ms animation timer only samples and renders motion,
avoiding higher-frequency chat/runtime polling.

## Graphics reliability

The renderer now keeps Direct2D and DirectComposition draw sessions paired even
if a draw callback throws. All drawing is clipped to the physical viewport.

Recognized `D2DERR_RECREATE_TARGET` and DXGI removed/reset/hung/internal-device
errors raise a typed error. `CharacterApplication` responds by releasing scene
and renderer resources, recreating devices/surfaces, reloading all character
and scene bitmaps, restoring the runtime or preview expression, and committing
one retry. Failure of that retry follows the existing controlled shutdown path.

`WM_DPICHANGED` no longer applies a screen-coordinate suggested rectangle while
the character HWND is a Desktop child. DesktopPresentation remains the owner of
child coordinates; Floating retains the normal suggested-rectangle behavior.

## Files changed

- `apps/character-host/CMakeLists.txt`
- `apps/character-host/src/app/CharacterApplication.{h,cpp}`
- `apps/character-host/src/character/CharacterDefinition.{h,cpp}`
- `apps/character-host/src/character/CharacterMotion.{h,cpp}` (new)
- `apps/character-host/src/character/CharacterRuntime.{h,cpp}`
- `apps/character-host/src/platform/windows/CharacterWindow.cpp`
- `apps/character-host/src/renderer/CharacterRenderer.{h,cpp}`
- `apps/character-host/src/renderer/SceneRenderer.{h,cpp}`

The supplied asset files were inspected but not modified. CMake already copies
the complete `assets` directory beside `AIFriendsCharacterHost`, so only the new
motion source files required an explicit CMake source-list update.

## Verification boundary

Static source and asset checks were performed. Per task constraints, no
configure, build, executable run, test, benchmark, Python TTS worker, or Ollama
process was started. Runtime and visual acceptance therefore remain unchecked;
use `04-manual-acceptance-checklist.md` when execution is authorized.

