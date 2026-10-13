local root=assert(app.params["root"])
local id=assert(app.params["id"])
local cut=assert(tonumber(app.params["cut"]))
local left=assert(tonumber(app.params["left"]))-12
local right=assert(tonumber(app.params["right"]))+12
local split=assert(tonumber(app.params["split"]))
local profile=app.params["profile"]=="true"
local pack=root.."/output/character-resources/xiaomian_chibi_walk_native_v1"
local source=Image{fromFile=pack.."/masters/"..id..".png"}
local vectors={front={0,1},front_left={-0.7071067811865475,0.7071067811865475},
 left={-1,0},back_left={-0.7071067811865475,-0.7071067811865475},back={0,-1},
 back_right={0.7071067811865475,-0.7071067811865475},right={1,0},
 front_right={0.7071067811865475,0.7071067811865475}}
local v=assert(vectors[id],"Unknown direction")
local W,H,COUNT,ENTER,EXIT,MS=1122,1402,32,12,12,40
local TW,TH,COLS=352,440,8
local AMP,LIFT,STANCE=24,30,0.60
local pc=app.pixelColor
local function clamp(t,a,b)return math.max(a,math.min(b,t))end
local function smooth(t)return t*t*(3-2*t)end
local plateLeft,plateRight=left-40,right+40
local PW,PH=plateRight-plateLeft,H-cut
local body=source:clone()
for y=cut,H-1 do for x=left,right-1 do body:putPixel(x,y,0) end end
local seam={}
if not profile then
 local low,high=split-48,split+48
 local previous,parents={},{}
 for x=low,high do previous[x]=0 end
 for y=cut,H-1 do
  local current={};parents[y]={}
  for x=low,high do
   local c=source:getPixel(x,y)
   local light=(pc.rgbaR(c)+pc.rgbaG(c)+pc.rgbaB(c))/(3*255)
   local cost=(pc.rgbaA(c)/255)*(0.35+0.65*light)+0.00015*(x-split)^2
   local best,bestX=math.huge,x
   for px=math.max(low,x-2),math.min(high,x+2) do
    local value=previous[px]+0.018*math.abs(x-px)
    if value<best then best,bestX=value,px end
   end
   current[x]=best+cost;parents[y][x]=bestX
  end
  previous=current
 end
 local bestX=split
 for x=low,high do if previous[x]<previous[bestX] then bestX=x end end
 for y=H-1,cut,-1 do seam[y-cut]=bestX;bestX=parents[y][bestX] end
end
local raw={Image(PW,PH,ColorMode.RGB),Image(PW,PH,ColorMode.RGB)}
for y=cut,H-1 do for x=left,right-1 do
 local c=source:getPixel(x,y)
 if profile then
  raw[2]:putPixel(x-plateLeft,y-cut,c)
  raw[1]:putPixel(x-plateLeft,y-cut,pc.rgba(math.floor(pc.rgbaR(c)*0.94+0.5),
   math.floor(pc.rgbaG(c)*0.94+0.5),math.floor(pc.rgbaB(c)*0.94+0.5),pc.rgbaA(c)))
 else raw[x<seam[y-cut] and 1 or 2]:putPixel(x-plateLeft,y-cut,c) end
end end
-- Restore the occluded inside contour of oblique-view shoes before animation.
-- A hard vertical split is fine while feet touch but exposes a sliced edge when
-- the legs separate. Reuse this same leg's outside texture, once, for the repair.
if not profile and id~="front" and id~="back" then
 local original={raw[1]:clone(),raw[2]:clone()}
 local function blend(a,b,t)
  local aa,ab=pc.rgbaA(a)*(1-t),pc.rgbaA(b)*t
  local total=aa+ab
  if total==0 then return 0 end
  return pc.rgba(math.floor((pc.rgbaR(a)*aa+pc.rgbaR(b)*ab)/total+0.5),
   math.floor((pc.rgbaG(a)*aa+pc.rgbaG(b)*ab)/total+0.5),
   math.floor((pc.rgbaB(a)*aa+pc.rgbaB(b)*ab)/total+0.5),math.floor(total+0.5))
 end
 for y=0,PH-1 do
  local boundary=seam[y]
  local ca=original[1]:getPixel(boundary-1-plateLeft,y)
  local cb=original[2]:getPixel(boundary-plateLeft,y)
  local touching=pc.rgbaA(ca)>96 and pc.rgbaA(cb)>96
   and (pc.rgbaR(ca)+pc.rgbaG(ca)+pc.rgbaB(ca))>480
   and (pc.rgbaR(cb)+pc.rgbaG(cb)+pc.rgbaB(cb))>480
  if touching then
   for x=boundary-12,boundary+17 do
    local sx=left+boundary+18-x
    local color=original[1]:getPixel(sx-plateLeft,y)
    local old=original[1]:getPixel(x-plateLeft,y)
    raw[1]:putPixel(x-plateLeft,y,blend(old,color,smooth(clamp((x-boundary+12)/12,0,1))))
   end
   for x=boundary-18,boundary+11 do
    local sx=right+boundary-18-x
    local color=original[2]:getPixel(sx-plateLeft,y)
    local old=original[2]:getPixel(x-plateLeft,y)
    raw[2]:putPixel(x-plateLeft,y,blend(old,color,smooth(clamp((boundary+11-x)/12,0,1))))
   end
  end
 end
end
local rigid=math.floor((1366-cut)*0.52)
local function foot(phase)
 phase=phase%1
 if phase<STANCE then return AMP-2*AMP*phase/STANCE,0 end
 local t=(phase-STANCE)/(1-STANCE)
 return -AMP+2*AMP*smooth(t),math.sin(math.pi*t)*LIFT
end
local function leg(index,phase,weight)
 local stride,lift=foot(phase+(index-1)*0.5)
 local dx=v[1]*stride*weight
 local dy=(v[2]*stride-lift)*weight
 if profile and index==1 then dx=dx-v[1]*12;dy=dy-4 end
 local bend=v[1]*lift*0.20*weight
 local targetRigid=rigid+dy
 assert(targetRigid>60)
 local image=Image(PW,PH,ColorMode.RGB)
 for y=0,PH-1 do
  local sy,t
  if y<targetRigid then t=y/targetRigid;sy=t*rigid
  else sy=y-dy;t=1 end
  sy=math.floor(sy+0.5)
  local shift=dx*t+bend*math.sin(math.pi*t)
  if sy>=0 and sy<PH then
   for x=0,PW-1 do
    local sx=math.floor(x-shift+0.5)
    if sx>=0 and sx<PW then
     local c=raw[index]:getPixel(sx,sy)
     if pc.rgbaA(c)>0 then image:putPixel(x,y,c) end
    end
   end
  end
 end
 return image,{x=dx,y=dy,lift=lift*weight,phase=(phase+(index-1)*0.5)%1}
end
local sprite=Sprite(W,H,ColorMode.RGB)
local far=sprite.layers[1];far.name="01_leg_far"
local near=sprite:newLayer();near.name="02_leg_near"
local upper=sprite:newLayer();upper.name="03_body_locked"
upper.isContinuous=true
sprite:newCel(upper,1,body,Point(0,0))
local canvas=sprite:newSlice(0,0,W,H);canvas.name="foot_anchor";canvas.pivot=Point(561,1366)
local loopAtlas=Image(COLS*TW,4*TH,ColorMode.RGB)
local transitionAtlas=Image(COLS*TW,3*TH,ColorMode.RGB)
local preview=Sprite(TW,TH,ColorMode.RGB)
preview.layers[1].name="flattened_preview"
local contact=Image(4*TW,TH,ColorMode.RGB)
contact:clear(pc.rgba(245,240,231,255))
local motionFile=assert(io.open(pack.."/motion/"..id..".json","w"))
motionFile:write('{"direction":"'..id..'","canvas":[1122,1402],"anchor":[561,1366],"cell":[352,440],"columns":8,"frameMs":40,"loopFrames":32,"enterFrames":12,"exitFrames":12,"strideCanvasPx":80,"stanceFraction":0.6,"legTop":'..cut..',"frames":[')
local firstPose,lastPose,loopFirst
for frame=1,ENTER+COUNT+EXIT do
 local phase,weight,stage,localIndex
 if frame<=ENTER then
  phase=0;weight=smooth((frame-1)/(ENTER-1));stage="enter";localIndex=frame-1
 elseif frame<=ENTER+COUNT then
  phase=(frame-ENTER-1)/COUNT;weight=1;stage="loop";localIndex=frame-ENTER-1
 else
  phase=0;weight=1-smooth((frame-ENTER-COUNT-1)/(EXIT-1));stage="exit";localIndex=frame-ENTER-COUNT-1
 end
 if frame>1 then sprite:newFrame() end
 sprite.frames[frame].duration=MS/1000
 local a,fa=leg(1,phase,weight)
 local b,fb=leg(2,phase,weight)
 sprite:newCel(far,frame,a,Point(plateLeft,cut))
 sprite:newCel(near,frame,b,Point(plateLeft,cut))
 local composed=Image(W,H,ColorMode.RGB)
 composed:drawSprite(sprite,frame)
 if frame==1 then firstPose=composed:clone();firstPose:saveAs(pack.."/stances/"..id..".png") end
 if frame==ENTER+COUNT+EXIT then lastPose=composed:clone() end
 if frame==ENTER+1 then loopFirst=composed:clone() end
 if frame==ENTER+COUNT+1 then assert(composed:isEqual(loopFirst),"Loop-to-exit endpoint differs") end
 if frame==ENTER then
  local nextA=leg(1,0,1);local nextB=leg(2,0,1)
  assert(nextA:isEqual(a) and nextB:isEqual(b),"Entry does not reach the loop start")
 end
 local small=composed:clone();small:resize(TW,TH)
 if stage=="loop" then
  loopAtlas:drawImage(small,Point((localIndex%COLS)*TW,math.floor(localIndex/COLS)*TH),255,BlendMode.SRC)
  if localIndex>0 then preview:newEmptyFrame() end
  preview.frames[localIndex+1].duration=MS/1000
  preview:newCel(preview.layers[1],localIndex+1,small,Point(0,0))
  if localIndex%8==0 then contact:drawImage(small,Point((localIndex/8)*TW,0)) end
 else
  local slot=stage=="enter" and localIndex or ENTER+localIndex
  transitionAtlas:drawImage(small,Point((slot%COLS)*TW,math.floor(slot/COLS)*TH),255,BlendMode.SRC)
 end
 if frame>1 then motionFile:write(',') end
 motionFile:write(string.format('{"stage":"%s","index":%d,"feet":[{"x":%.5f,"y":%.5f,"phase":%.5f,"lift":%.5f},{"x":%.5f,"y":%.5f,"phase":%.5f,"lift":%.5f}]}',stage,localIndex,fa.x,fa.y,fa.phase,fa.lift,fb.x,fb.y,fb.phase,fb.lift))
end
assert(firstPose:isEqual(lastPose),"Entry/exit neutral pose changed")
assert(upper:cel(1).image.id==upper:cel(#sprite.frames).image.id,"Body cels are not linked")
upper.isEditable=false
sprite:newTag(1,ENTER).name="enter_"..id
sprite:newTag(ENTER+1,ENTER+COUNT).name="walk_"..id
sprite:newTag(ENTER+COUNT+1,ENTER+COUNT+EXIT).name="exit_"..id
sprite:saveAs(root.."/art/characters/xiaomian/walk-native-v1/"..id..".aseprite")
loopAtlas:saveAs(pack.."/atlases/walk_"..id..".png")
transitionAtlas:saveAs(pack.."/atlases/transitions_"..id..".png")
contact:saveAs(pack.."/review/"..id.."-contact.png")
preview:saveAs(pack.."/preview/walk_"..id..".webp")
motionFile:write(']}');motionFile:close()
print("PASS "..id..": 32 loop + 12 entry + 12 exit frames, locked body, matching endpoints")
sprite:close();preview:close()
