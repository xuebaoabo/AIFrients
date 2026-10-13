local root=assert(app.params["root"])
local pack=root.."/output/character-resources/xiaomian_chibi_walk_native_v1"
local ids={"front","front_left","left","back_left","back","back_right","right","front_right"}
local sources,stances={},{ }
for _,id in ipairs(ids) do
 sources[id]=Sprite{fromFile=root.."/art/characters/xiaomian/walk-native-v1/"..id..".aseprite"}
 stances[id]=Image{fromFile=pack.."/stances/"..id..".png"}
end
local function frameImage(id,frame,width,height)
 local image=Image(1122,1402,ColorMode.RGB)
 image:drawSprite(sources[id],frame)
 image:resize(width,height)
 return image
end
local gallery=Sprite(1120,700,ColorMode.RGB)
for f=1,32 do
 if f>1 then gallery:newEmptyFrame() end
 gallery.frames[f].duration=0.04
 local image=Image(1120,700,ColorMode.RGB)
 image:clear(app.pixelColor.rgba(246,240,230,255))
 for index,id in ipairs(ids) do
  image:drawImage(frameImage(id,f+12,280,350),Point(((index-1)%4)*280,math.floor((index-1)/4)*350))
 end
 gallery:newCel(gallery.layers[1],f,image,Point(0,0))
end
gallery:saveAs(pack.."/preview/eight-directions.webp")
gallery:close()
for d,id in ipairs(ids) do
 local episode=Sprite(352,440,ColorMode.RGB)
 local nextFrame=0
 local function append(image,ms)
  nextFrame=nextFrame+1
  if nextFrame>1 then episode:newEmptyFrame() end
  episode.frames[nextFrame].duration=ms/1000
  episode:newCel(episode.layers[1],nextFrame,image,Point(0,0))
 end
 local function stance(index,ms)
  local image=stances[ids[index]]:clone();image:resize(352,440);append(image,ms)
 end
 local turn={1}
 if d<=5 then for yaw=2,d do turn[#turn+1]=yaw end
 else for yaw=8,d,-1 do turn[#turn+1]=yaw end end
 stance(1,500)
 for k=2,#turn do stance(turn[k],80) end
 for f=1,12 do append(frameImage(id,f,352,440),40) end
 for cycle=1,2 do for f=13,44 do append(frameImage(id,f,352,440),40) end end
 for f=45,56 do append(frameImage(id,f,352,440),40) end
 for k=#turn-1,1,-1 do stance(turn[k],80) end
 stance(1,800)
 episode:saveAs(pack.."/preview/episode_"..id..".webp")
 episode:close()
 print("Episode preview exported: "..id)
end
for _,sprite in pairs(sources) do sprite:close() end
