local root=assert(app.params["root"])
local pack=root.."/output/character-resources/xiaomian_chibi_walk_native_v1"
local sources={
 {id="front",file=root.."/assets/characters/xiaomian/cream_knit_chibi_pixel_v1/idle.png",original=true},
 {id="front_left",file=pack.."/source/cell-7.png"},
 {id="left",file=pack.."/source/cell-2.png",profile=true},
 {id="back_left",file=pack.."/source/cell-3.png"},
 {id="back",file=pack.."/source/back-raw.png"},
 {id="back_right",file=pack.."/source/back_right-raw.png"},
 {id="right",file=pack.."/source/right-raw.png",profile=true},
 {id="front_right",file=pack.."/source/front_right-raw.png"}
}
local pc=app.pixelColor
-- Reviewed against the sweater hem in each normalized master, not per-frame fits.
local cuts={front=1058,front_left=1074,left=1094,back_left=1090,
 back=1080,back_right=1076,right=1065,front_right=1058}
local function bounds(image,y0,y1,threshold)
 local x0,x1,top,bottom=image.width,-1,image.height,-1
 for y=y0,y1 do for x=0,image.width-1 do
  if pc.rgbaA(image:getPixel(x,y))>=threshold then
   x0=math.min(x0,x);x1=math.max(x1,x);top=math.min(top,y);bottom=math.max(bottom,y)
  end
 end end
 assert(x1>=x0,"No visible sprite")
 return {x=x0,y=top,w=x1-x0+1,h=bottom-top+1}
end
local function legTop(image)
 local bestStart,bestLength=nil,0
 local start=nil
 for y=950,1210 do
  local count=0
  for x=390,730 do
   local c=image:getPixel(x,y)
   local r,g,b=pc.rgbaR(c),pc.rgbaG(c),pc.rgbaB(c)
   if pc.rgbaA(c)>=128 and r>=224 and g<244 and r-g>=14 and r-g>(g-b)*1.25 then count=count+1 end
  end
  if count>=18 then
   if not start then start=y end
  else
   if start and y-start>bestLength then bestStart,bestLength=start,y-start end
   start=nil
  end
 end
 if start and 1211-start>bestLength then bestStart,bestLength=start,1211-start end
 assert(bestStart and bestLength>=35,"Could not locate a stable bare-leg region")
 return bestStart-3,bestLength
end
local contact=Image(1120,700,ColorMode.RGB)
contact:clear(pc.rgba(245,240,231,255))
local file=assert(io.open(pack.."/masters.json","w"))
file:write('{"canvas":[1122,1402],"anchor":[561,1366],"directions":[')
for index,item in ipairs(sources) do
 local input=Image{fromFile=item.file}
 local box=bounds(input,0,input.height-1,32)
 local pose
 local sx,sy=1,1
 if item.original then pose=input:clone()
 else
  local feet=bounds(input,box.y+math.floor(box.h*0.83),box.y+box.h-1,64)
  local footCenter=feet.x+feet.w/2-box.x
  sy=1353/box.h
  sx=math.min(sy,549/footCenter,549/(box.w-footCenter))
  assert(sx/sy>0.90,"Master is too wide for the shared canvas")
  local cropped=Image(input,Rectangle(box.x,box.y,box.w,box.h))
  local width=math.floor(box.w*sx+0.5)
  cropped:resize(width,1353)
  pose=Image(1122,1402,ColorMode.RGB)
  local left=math.floor(561-footCenter*width/box.w+0.5)
  pose:drawImage(cropped,Point(left,13),255,BlendMode.SRC)
 end
 local detected,length=legTop(pose)
 local cut=cuts[item.id]
 local legs=bounds(pose,1210,1390,64)
 print(item.id.." detected skin "..detected.." feet "..legs.x..".."..(legs.x+legs.w))
 assert(legs.x>=300 and legs.x+legs.w<=820,"Foot window contains unrelated artwork")
 local split=math.floor(legs.x+legs.w/2)
 if not item.profile then
  local bestScore=math.huge
  for x=split-22,split+22 do
   local score=0
   for y=cut+8,1358 do score=score+pc.rgbaA(pose:getPixel(x,y)) end
   if score<bestScore then split=x;bestScore=score end
  end
 end
 pose:saveAs(pack.."/masters/"..item.id..".png")
 local small=pose:clone();small:resize(280,350)
 contact:drawImage(small,Point(((index-1)%4)*280,math.floor((index-1)/4)*350))
 if index>1 then file:write(',') end
 file:write(string.format('{"id":"%s","profile":%s,"legTop":%d,"legLeft":%d,"legRight":%d,"splitX":%d,"skinRun":%d,"scaleX":%.8f,"scaleY":%.8f}',
  item.id,tostring(item.profile or false),cut,legs.x,legs.x+legs.w,split,length,sx,sy))
 print(item.id..": legTop="..cut..", bounds="..legs.x..".."..(legs.x+legs.w)..", split="..split..", skin run="..length)
end
file:write(']}');file:close()
contact:saveAs(pack.."/master-contact.png")
