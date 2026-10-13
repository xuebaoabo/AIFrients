-- Render at full canvas first, then resize once. Scaling individual layers creates
-- one-pixel gaps where fractional eye-window coordinates are rounded differently.
local source=Sprite{fromFile=assert(app.params["project"])}
local out=assert(app.params["out"])
local preview=Sprite(280,350,ColorMode.RGB)
preview.layers[1].name="flattened_preview"
for f,frame in ipairs(source.frames) do
  local image=Image(source.width,source.height,ColorMode.RGB)
  image:drawSprite(source,f)
  image:resize(280,350)
  if f>1 then preview:newEmptyFrame() end
  preview.frames[f].duration=frame.duration
  preview:newCel(preview.layers[1],f,image,Point(0,0))
  if f==1 then image:saveAs(out.."/standing-preview.png") end
end
preview:saveAs(out.."/standing-preview.webp")
print("PASS: flattened, fixed-canvas WebP preview exported at 280x350")
