local sprite=Sprite{fromFile=assert(app.params["project"])}
local idle=Sprite{fromFile=assert(app.params["idle"])}
local target=assert(app.params["out"])
local expected=Image(idle.width,idle.height,ColorMode.RGB)
expected:drawSprite(idle,1)
local first=Image(sprite.width,sprite.height,ColorMode.RGB)
first:drawSprite(sprite,1)
assert(first:isEqual(expected),"Runtime idle differs from this animation's appearance")
for phase=1,12 do
 local image=Image(sprite.width,sprite.height,ColorMode.RGB)
 image:drawSprite(sprite,phase+1)
 image:saveAs(target..string.format("/phase_%02d.png",phase))
end
print("PASS: 12 native blink phases exported against the matching runtime idle")
