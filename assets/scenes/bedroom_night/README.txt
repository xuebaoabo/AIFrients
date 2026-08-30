Bedroom Night Scene V1 prototype assets
Canvas: 2560 x 1600

Runtime assets:
- background.png : opaque scene background
- foreground.png : transparent occlusion layer

Debug-only:
- foreground_debug.png
- placement_guide.png

Temporary Phase 1 character placement suggestion:
- scene anchor X: 1580
- scene anchor Y: 1220

Draw order:
1. background.png
2. CharacterRenderer
3. foreground.png

Important:
These are V1 prototype assets intended to verify the three-layer renderer,
shared SceneTransform, character placement, and foreground occlusion.
The foreground is extracted from the exact same background pixels, so it
will stay aligned during compositing.
