local sprite=Sprite{fromFile=assert(app.params["source"])}
local before=Image(sprite.width,sprite.height,ColorMode.RGB)
before:drawSprite(sprite,1)
local anchor=nil
for _,slice in ipairs(sprite.slices) do
 if slice.name=="foot_anchor" then anchor=slice; break end
end
if not anchor then anchor=sprite:newSlice(0,0,sprite.width,sprite.height) end
anchor.name="foot_anchor"
anchor.pivot=Point(561,1366)
anchor.data="CharacterImageGeometry for cream_knit_chibi_pixel_v1. World placement uses this anchor across expressions and motion."
sprite:saveAs(assert(app.params["output"]))
sprite:close()
local saved=Sprite{fromFile=app.params["output"]}
local after=Image(saved.width,saved.height,ColorMode.RGB)
after:drawSprite(saved,1)
assert(before:isEqual(after),"Anchor metadata changed the image")
assert(#saved.frames==169 and #saved.layers==4)
local found=false
for _,slice in ipairs(saved.slices) do
 if slice.name=="foot_anchor" then found=slice.pivot==Point(561,1366) end
end
assert(found)
print("PASS: product foot anchor saved/reopened; source pixels and timeline preserved")
