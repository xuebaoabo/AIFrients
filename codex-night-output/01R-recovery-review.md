# AI Friends Next Recovery Review

Date: 2026-08-31

Result: **PASS**

This was a recovery/static-review pass over the real interrupted worktree. The
previous implementation was preserved and reviewed in place; C2/C3/C4/S1/S2/
M1/M2 were not reimplemented or redesigned.

## 1. Current actual implementation state

The current source contains the complete intended V1 integration:

- the native character definition selects the six supplied Q/chibi assets;
- the renderer preloads the complete expression map and uses one shared source
  foot anchor;
- Desktop composes the supplied Companion Space background, character, and an
  optional foreground using the established Center Cover transform;
- Floating remains character-only;
- a pure steady-clock motion sampler maps Activity to restrained transforms;
- the UI message loop redraws animation at 33 ms without adding a thread or a
  second business-state scheduler;
- recognized graphics-device loss performs one synchronous resource rebuild.

Static PNG metadata was re-read from the actual files. All six chibi files are
1024 x 1536, 8-bit RGBA PNGs. The scene background is a valid 1586 x 992, 8-bit
RGB PNG; its near-16:10 aspect is accepted by the scene geometry validation.
There is currently no Companion Space foreground file.

## 2. C2 status - PASS

`CharacterDefinition::CreateXiaomian()` maps the default Idle expression to
`assets/characters/xiaomian/chibi_v1/idle.png`. `LoadCharacterAssets()` loads
and validates that default asset before publishing the pack. Both Floating and
Desktop draw from the same renderer-owned bitmap map.

## 3. C3 status - PASS

The six enum values map to same-name files in one Q/chibi pack:

| Expression | Asset |
|---|---|
| Idle | `chibi_v1/idle.png` |
| Smile | `chibi_v1/smile.png` |
| Happy | `chibi_v1/happy.png` |
| Shy | `chibi_v1/shy.png` |
| Thinking | `chibi_v1/thinking.png` |
| Surprised | `chibi_v1/surprised.png` |

The Q resource set is committed only after Q Idle loads and validates. A
missing, corrupt, or wrong-sized non-Idle asset is bound to the already loaded
Q Idle bitmap. Q Idle failure remains fatal. No legacy portrait is referenced
as a fallback, so Q and photoreal expression images cannot mix or flash. PNGs
are decoded during asset load/recovery, not per frame or per expression switch.

## 4. C4 status - PASS

The declared image canvas is 1024 x 1536 with a common source anchor of
`(522, 1510)`. Drawing uses that source anchor rather than the old implicit
center/bottom assumption. Floating derives scale from the actual bitmap size;
Desktop applies configured logical-scene placement. Every expression shares
the same geometry and base placement, so switching expression does not change
the placement calculation. The 0.96 Floating scale factor reserves bounded
motion headroom.

## 5. S1 status - PASS

Desktop scene loading points to
`assets/scenes/companion_space_v1/background.png`. Missing or invalid ordinary
background data is logged and leaves a transparent scene while the character
continues to render. Foreground is loaded independently and is optional; its
current absence is safe. Floating routes directly to `CharacterRenderer` and
does not draw scene images. The existing logical 2560 x 1600 Center Cover
transform remains in use.

Out-of-memory and explicit graphics-device-loss failures are intentionally not
misreported as optional content failures; they propagate to the existing fatal
or graphics-recovery path.

## 6. S2 status - PASS

The Desktop draw callback executes in this order:

1. Background, if loaded.
2. Character.
3. Foreground, if loaded.

The scene destination and character placement are produced from the same
`SceneTransform`. `RenderContent()` establishes the DirectComposition update
offset, pushes a viewport clip, always pops it after a C++ draw exception, ends
the Direct2D draw, clears the target, ends the DirectComposition draw, and then
commits. The device context is renderer-owned and its translation transform is
set explicitly for every draw, so no caller transform leaks between frames.

## 7. M1 status - PASS

`CharacterMotion` supplies Idle breathing, Thinking sway/breathing, and a
one-shot Reacting lift/scale pulse. It uses `std::chrono::steady_clock` duration
input, `std::sin`, `std::cos`, and bounded `std::fmod` phase calculations. It
creates no thread and owns no timer. The 33 ms UI timer only requests redraws;
the existing 100 ms runtime timer remains responsible for business transitions.

Negative elapsed values are clamped to zero, non-finite converted seconds fall
back to zero, generated values are sanitized, offsets are clamped to +/-5%, and
scale is clamped to 0.8..1.2. Periodic motion uses modulo phase and Reacting
progress clamps to 1.0, so values cannot grow without bound. No static NaN or
infinity path was found.

## 8. M2 status - PASS

The mapping is:

- Idle Activity -> Idle motion;
- Thinking Activity -> Thinking motion;
- Reacting Activity -> Reacting motion.

Activity and expression are consumed independently by rendering: Activity
selects the motion sample while the loaded/current expression selects the
bitmap. Every `TransitionTo` call records one steady-clock timestamp, including
same-expression transitions, which resets elapsed/phase correctly. A neutral
Idle assistant expression still enters Reacting Activity. Starting a request,
receiving a completion, failure, debug override, and the reaction deadline all
cancel or replace the prior pending deadline consistently. The original stale
timer cancellation behavior is preserved.

## 9. Device Loss Recovery audit - PASS after minimal cleanup fix

1. Only `D2DERR_RECREATE_TARGET`, `DXGI_ERROR_DEVICE_REMOVED`,
   `DXGI_ERROR_DEVICE_RESET`, `DXGI_ERROR_DEVICE_HUNG`, and
   `DXGI_ERROR_DRIVER_INTERNAL_ERROR` create `GraphicsDeviceLostError`.
2. Other failing HRESULTs remain ordinary `std::runtime_error` failures and do
   not enter device-loss recovery.
3. `RenderCurrentPresentation()` catches one typed loss. Its recovery retry
   calls `RenderCurrentPresentationCore()` directly, not the catching wrapper;
   the in-progress guard adds a second recursion defense.
4. Recovery releases `SceneRenderer` bitmaps before shutting down
   `CharacterRenderer`, then calls renderer `Initialize()` before any bitmap
   reload.
5. `SceneRenderer::LoadAssets()` is called against the recreated Direct2D
   device context, rebuilding scene bitmaps.
6. `LoadCharacterAssets()` reloads and republishes the full Q bitmap map.
7. Recovery restores the preview expression when a preview is active;
   otherwise it restores `CharacterRuntime::GetExpression()`.
8. The retry reads `DesktopPresentation::IsActive()` and therefore restores
   the current Desktop or Floating render route without changing presentation
   ownership/window state.
9. `rendererInitialized_` is false during rebuild and becomes true only after
   the retry draw/commit succeeds. `rendererRecoveryInProgress_` is cleared on
   both success and failure.
10. On any recovery failure, scene resources and all partially recreated
    renderer resources are now shut down immediately; both state flags remain
    false and the original exception propagates. No half-initialized graphics
    object set is left available for later callbacks.

No large renderer refactor was introduced.

## 10. Fixes made in this recovery review

One focused Device Loss Recovery correction was made in
`CharacterApplication::RecreateRendererResources()`:

- moved `rendererInitialized_ = true` until after the recovery retry has drawn
  and committed successfully;
- added `SceneRenderer::Shutdown()` and `CharacterRenderer::Shutdown()` to the
  recovery failure path before state reset/rethrow.

No other feature or behavior was added.

## 11. Current modified files

Tracked source changes present in the worktree:

- `apps/character-host/CMakeLists.txt`
- `apps/character-host/src/app/CharacterApplication.cpp`
- `apps/character-host/src/app/CharacterApplication.h`
- `apps/character-host/src/character/CharacterDefinition.cpp`
- `apps/character-host/src/character/CharacterDefinition.h`
- `apps/character-host/src/character/CharacterRuntime.cpp`
- `apps/character-host/src/character/CharacterRuntime.h`
- `apps/character-host/src/platform/windows/CharacterWindow.cpp`
- `apps/character-host/src/renderer/CharacterRenderer.cpp`
- `apps/character-host/src/renderer/CharacterRenderer.h`
- `apps/character-host/src/renderer/SceneRenderer.cpp`
- `apps/character-host/src/renderer/SceneRenderer.h`

New implementation/assets/output present in the worktree:

- `apps/character-host/src/character/CharacterMotion.cpp`
- `apps/character-host/src/character/CharacterMotion.h`
- `assets/characters/xiaomian/chibi_v1/` (six PNGs)
- `assets/scenes/companion_space_v1/background.png`
- `codex-night-output/` (prior interrupted-run artifacts and this report)

## 12. Compilation risk

No definite static compile blocker was found. Header/source signatures match;
required standard headers are present; classes/functions remain in the existing
global namespace; enum switches cover all current values; chrono and math types
are compatible; member construction order is safe; `ComPtr` ownership and
shutdown order are coherent; null/size/finite guards cover render entry points;
and the new Motion `.cpp`/`.h` files are listed in the target.

The existing post-build `copy_directory` copies the complete repository
`assets` tree to `$<TARGET_FILE_DIR:AIFriendsCharacterHost>/assets`. Combined
with the top-level per-configuration runtime output directory and executable-
directory path resolution, this covers Debug and Release relative asset paths.

Because building was prohibited, compiler/linker confirmation remains an
explicit manual boundary rather than a known blocker.

## 13. Still requires manual verification

- actual configure/build/link when separately authorized;
- startup and visual mapping of all six expressions;
- non-Idle and Idle asset-failure package scenarios;
- Desktop/Floating switching, resize, monitor and DPI behavior;
- bottom-anchor stability and subjective motion amplitude/smoothness;
- background Cover behavior at representative aspect ratios;
- real GPU device removal/reset, successful recovery, and failed-recovery exit;
- long-running CPU/GPU/power, handle, and memory behavior.

Use `04-manual-acceptance-checklist.md` for the full runtime acceptance pass.
The supplied scene background remains below the logical 2560 x 1600 target and
will be upscaled; this is a known content-quality risk, not a static integration
blocker. The expression filename/content semantics noted in the prior reports
also remain content-owned.

## 14. TTS frozen-scope confirmation

No TTS, worker, Named Pipe IPC, PCM streaming/playback, runtime voice tuning,
segmentation, sampling, seed, Base Voice, CustomVoice, Fast Talker, Fast
Predictor, or Streaming Codec file was modified. ChatClient,
ConversationCoordinator, Ollama endpoint/model behavior, Xiaomian prompt, and
expression-inference rules were also not modified.

## 15. Prohibited execution confirmation

This recovery review did **not** execute configure, build, run, test, or
benchmark. It did not start `AIFriendsCharacterHost.exe`, the Python worker, or
Ollama. It used only read-only/static inspection plus the focused source/report
edits described above. No mutating Git command was executed.

Final `git diff --check`: PASS (line-ending conversion warnings only; no
whitespace errors).

## Recovery Review

**PASS**

The worktree can proceed to Independent Audit. Independent Audit was not
started by this review.
