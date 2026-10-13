local root=assert(app.params.root)
local pack=root..'/output/character-resources/xiaomian_chibi_walk_image2_v2'
local ids={'front','front_left','left','back_left','back','back_right','right','front_right'}
local sources={}
for _,id in ipairs(ids) do sources[id]=Sprite{fromFile=root..'/art/characters/xiaomian/walk-image2-v2/'..id..'.aseprite'} end
local montage=Sprite(1120,700,ColorMode.RGB)
local contact=Image(1280,1600,ColorMode.RGB);contact:clear(app.pixelColor.rgba(246,242,235,255))
for f=0,31 do
 if f>0 then montage:newEmptyFrame() end
 montage.frames[f+1].duration=.04
 local frame=Image(1120,700,ColorMode.RGB);frame:clear(app.pixelColor.rgba(246,242,235,255))
 for d,id in ipairs(ids) do
  local native=Image(320,400,ColorMode.RGB);native:drawSprite(sources[id],f+13)
  if f==0 or f==16 then
   contact:drawImage(native,Point(((d-1)%2)*640+(f==0 and 0 or 320),math.floor((d-1)/2)*400))
  end
  native:resize(280,350)
  frame:drawImage(native,Point(((d-1)%4)*280,math.floor((d-1)/4)*350))
 end
 montage:newCel(montage.layers[1],f+1,frame,Point(0,0))
end
montage:saveAs(pack..'/preview/eight-directions.webp')
contact:saveAs(pack..'/review/eight-directions-contacts.png')
print('Exported whole-body Image2 eight-direction gallery')
