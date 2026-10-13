-- Import the approved image unchanged. Empty layers are a scaffold, not separated art.
local source = assert(app.params["source"], "source is required")
local output = assert(app.params["output"], "output is required")
local file = io.open(output, "rb")
if file then file:close(); error("Refusing to overwrite an existing master") end

local sprite = Sprite{fromFile=source}
assert(sprite.width == 1122 and sprite.height == 1402, "Unexpected reference canvas")
assert(#sprite.frames == 1 and #sprite.layers == 1, "Expected one reference image")
sprite.layers[1].name = "REFERENCE_LOCKED"
sprite.layers[1].isEditable = false
for _, name in ipairs({
  "01_hair_back", "02_legs", "03_body", "04_face", "05_eyes",
  "06_hair_front", "07_hands", "08_props", "09_effects"
}) do
  sprite:newLayer().name = name
end
local canvas = sprite:newSlice(0, 0, sprite.width, sprite.height)
canvas.name = "canvas_anchor"
canvas.pivot = Point(math.floor(sprite.width / 2), sprite.height - 1)
canvas.data = "Fixed bottom-center canvas origin; not a measured foot-contact point."
sprite:saveAs(output)
sprite:close()

local restored = Sprite{fromFile=output}
assert(#restored.layers == 10 and #restored.frames == 1)
assert(restored.layers[1].name == "REFERENCE_LOCKED" and not restored.layers[1].isEditable)
assert(restored.slices[1].pivot == Point(561, 1401))
local reference = Sprite{fromFile=source}
local expected = Image(reference.width, reference.height, ColorMode.RGB)
expected:drawSprite(reference, 1)
local actual = Image(restored.width, restored.height, ColorMode.RGB)
actual:drawSprite(restored, 1)
assert(actual:isEqual(expected), "Master import changed the rendered reference")
print("PASS: master saved/reopened; locked reference, 9 empty layers, unchanged render")
