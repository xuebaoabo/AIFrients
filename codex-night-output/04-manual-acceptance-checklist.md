# AIFriendsNext Manual Acceptance Checklist

Use this checklist only after configure/build/run authorization is available.
Record OS build, GPU/driver, monitor layout, DPI, configuration path, and binary
revision with the results.

## Package and startup

- [ ] A clean package contains all six `assets/characters/xiaomian/chibi_v1`
  PNG files and `assets/scenes/companion_space_v1/background.png` beside the
  executable under `assets/`.
- [ ] `AIFriendsCharacterHost.exe` starts without a startup error and does not
  start duplicate character hosts.
- [ ] Debug output confirms no fallback from a Q expression to Q idle during a
  normal complete-asset startup.
- [ ] The old photoreal portrait never appears during startup or mode changes.

## Desktop presentation

- [ ] Startup enters Desktop mode and the companion background fills the client
  area with centered Center Cover behavior; there are no transparent bars.
- [ ] The full-body Q character appears near bottom-center with feet near the
  configured `(1280,1500)` anchor and no visible expression jump.
- [ ] Background remains behind the character. No bedroom foreground or bed
  pixels appear in the companion scene.
- [ ] At 16:10, 16:9, 21:9, portrait, and resized desktop bounds, background and
  character remain aligned under the same crop/scale transform.
- [ ] Character pixels and background do not draw outside the host viewport.

## Floating presentation

- [ ] `Ctrl+Alt+D` switches to Floating and renders only the transparent Q
  character, without the companion background.
- [ ] Floating remains near the primary work-area bottom-right, draggable, and
  fully visible at 100%, 125%, 150%, and 200% DPI.
- [ ] The 4% motion headroom prevents meaningful hair/feet clipping during the
  reaction pulse.
- [ ] Repeated Desktop <-> Floating switching (at least 25 cycles) does not
  change expression, leak a background into Floating, blank the surface, or
  leave the window parent/style in the wrong mode.
- [ ] `Ctrl+Alt+F` restores a usable Floating window after a forced recovery.

## Expressions and fallback

- [ ] Key `1` displays `idle.png`.
- [ ] Key `2` displays the exact supplied `smile.png`.
- [ ] Key `3` displays the exact supplied `happy.png`.
- [ ] Key `4` displays `shy.png`.
- [ ] Key `5` displays `thinking.png`.
- [ ] Key `6` displays the exact supplied `surprised.png`.
- [ ] Switching rapidly through all six states does not move the feet, resize
  the base placement, flash transparent, or decode files again.
- [ ] In a disposable package with one non-idle Q asset unavailable, only that
  expression uses Q idle and a clear diagnostic is emitted.
- [ ] In a disposable package with Q idle unavailable, startup fails clearly
  and never falls back to a legacy portrait.

## Activity and motion

- [ ] Idle motion is subtle, periodic, and bottom-anchored; feet do not drift.
- [ ] Starting a user request immediately selects Thinking and its slower sway.
- [ ] A successful response selects the inferred expression and plays one
  smooth reaction pulse, then returns to Idle Activity after about 6 seconds.
- [ ] A neutral response still pulses while using the Idle bitmap.
- [ ] Starting a second request before the six-second deadline cancels the old
  return-to-idle deadline; Thinking is not overwritten by a stale transition.
- [ ] A failed request returns directly to Idle expression and motion.
- [ ] Motion remains continuous across a resize and across presentation modes,
  without a large phase or placement jump.

## Resident integration

- [ ] The Chat window can submit to the configured Ollama endpoint/model and
  the character follows Thinking -> Reacting -> Idle.
- [ ] TTS continues to use the configured Qwen3-TTS worker/model, PCM streaming,
  playback tuning, segmentation, sampling, seed, and voice mode unchanged.
- [ ] TTS interrupt/new-message behavior remains correct while animation runs.
- [ ] Character Tuning live placement changes affect Desktop immediately and
  do not reinterpret scene coordinates in Floating.
- [ ] Expression preview overrides the bitmap; Resume restores the current
  runtime expression and Activity motion.
- [ ] Save, Reload, and Reset tuning still behave as documented.

## Graphics and reliability

- [ ] Monitor/DPI changes in Floating accept the suggested top-level window
  bounds; Desktop child bounds remain controlled by DesktopPresentation.
- [ ] Sleep/resume, display mode change, and GPU driver reset do not permanently
  blank or close the character; logs show at most one resource rebuild for one
  detected loss event.
- [ ] If resource recreation fails, the host exits through the controlled error
  path rather than spinning or leaving a half-rendered resident window.
- [ ] Explorer restart behavior is recorded. Current V1 does not actively
  monitor/rebind a recreated WorkerW parent, so failure here is a known risk.
- [ ] After 30 minutes idle in Desktop and Floating, record CPU, GPU, committed
  memory, handle count, and private bytes. Compare start/end values for drift.
- [ ] Record frame smoothness and idle power cost of the 33 ms full-surface
  redraw before approving any rendering optimization.

## Required result record

- [ ] Every failed item has repro steps, relevant debug log lines, mode, DPI,
  viewport size, expression, and Activity state.
- [ ] Visual issues include uncropped screenshots for both full Desktop and the
  Floating window.
- [ ] Acceptance explicitly distinguishes supplied asset-content issues from
  renderer mapping defects.

