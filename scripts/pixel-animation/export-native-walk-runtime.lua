local root=assert(app.params["root"])
local id=assert(app.params["id"])
local cut=assert(tonumber(app.params["cut"]))
local left=assert(tonumber(app.params["left"]))-52
local right=assert(tonumber(app.params["right"]))+52
local w,h=right-left,1402-cut
local sprite=Sprite{fromFile=root.."/art/characters/xiaomian/walk-native-v1/"..id..".aseprite"}
local out=root.."/assets/characters/xiaomian/cream_knit_chibi_pixel_v1/walk"
local body=Image(1122,1402,ColorMode.RGB)
local c=sprite.layers[3]:cel(13)
body:drawImage(c.image,c.position)
body:saveAs(out.."/body_"..id..".png")
local loop=Image(w*8,h*4,ColorMode.RGB)
local transitions=Image(w*8,h*3,ColorMode.RGB)
for f=1,56 do
 local legs=Image(w,h,ColorMode.RGB)
 for layer=1,2 do
  local cel=sprite.layers[layer]:cel(f)
  legs:drawImage(cel.image,Point(cel.position.x-left,cel.position.y-cut))
 end
 local reconstructed=Image(1122,1402,ColorMode.RGB)
 reconstructed:drawImage(legs,Point(left,cut))
 reconstructed:drawImage(body,Point(0,0))
 local expected=Image(1122,1402,ColorMode.RGB)
 expected:drawSprite(sprite,f)
 assert(reconstructed:isEqual(expected),"Layered runtime export differs from Aseprite")
 local slot,atlas
 if f>=13 and f<=44 then slot=f-13;atlas=loop
 else slot=f<=12 and f-1 or f-45+12;atlas=transitions end
 atlas:drawImage(legs,Point((slot%8)*w,math.floor(slot/8)*h),255,BlendMode.SRC)
end
loop:saveAs(out.."/walk_"..id..".png")
transitions:saveAs(out.."/transitions_"..id..".png")
local stance=Image(1122,1402,ColorMode.RGB);stance:drawSprite(sprite,1)
stance:saveAs(out.."/stance_"..id..".png")
print("PASS "..id..": 56 layered runtime frames exactly reproduce native source")
