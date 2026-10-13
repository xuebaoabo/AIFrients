local root=assert(app.params.root)
local id=assert(app.params.id)
local pack=root..'/output/character-resources/xiaomian_chibi_walk_image2_v2'
local pc=app.pixelColor
local W,H,N,MS=320,400,32,40
local ids={'front','front_left','left','back_left','back','back_right','right','front_right'}
local C={
 front={cut=304,split=160,v={0,1},pivot={119,220},wrist={90,269},poly={{120,218},{112,221},{97,231},{85,249},{80,268},{88,278},{99,277},{106,263},{115,255},{125,238}},other={pivot={198,218},wrist={226,264},poly={{193,215},{205,217},{220,230},{232,248},{240,259},{236,270},{227,276},{217,269},{212,255},{202,249},{192,231}}}},
 front_left={cut=310,split=170,v={-.7071,.7071},pivot={203,222},wrist={249,275},poly={{199,219},{212,225},{225,238},{247,251},{263,265},{260,276},{248,286},{237,280},{222,270},{213,255},{204,247},{198,235}}},
 left={cut=302,split=165,v={-1,0},pivot={151,199},wrist={119,271},poly={{151,191},{138,201},{132,217},{117,235},{111,250},{107,264},{108,274},{121,281},{133,276},{139,265},{151,257},{160,234},{164,211},{162,195}}},
 back_left={cut=303,split=176,v={-.7071,-.7071},pivot={119,216},wrist={80,266},poly={{116,208},{103,224},{87,236},{77,250},{70,258},{67,267},{78,278},{88,276},{96,267},{106,261},{118,242},{126,223}}},
 back={cut=303,split=160,v={0,-1},pivot={111,250},wrist={93,280},poly={{100,246},{86,253},{82,264},{79,277},{87,286},{98,291},{109,281},{116,266},{119,253}}},
 back_right={cut=295,split=158,v={.7071,-.7071},pivot={206,201},wrist={242,250},poly={{202,191},{211,203},{219,217},{235,229},{247,239},{254,249},{248,260},{238,263},{225,253},{214,246},{205,233},{199,215}}},
 right={cut=306,split=163,v={1,0},pivot={179,199},wrist={143,280},poly={{179,193},{166,201},{158,216},{148,229},{140,243},{130,254},{127,268},{132,282},{144,289},{154,283},{158,271},{171,266},{181,250},{187,228},{190,205}}},
 front_right={cut=304,split=166,v={.7071,.7071},pivot={142,221},wrist={105,272},poly={{144,216},{129,225},{117,236},{106,244},{98,259},{93,271},{103,282},{114,280},{121,266},{133,259},{144,243},{151,228}},other={pivot={218,222},wrist={252,268},poly={{217,217},{229,230},{245,240},{260,253},{265,265},{259,275},{247,278},{239,265},{226,260},{216,243}}}}
}
local c=assert(C[id])
local function clamp(x,a,b)return math.max(a,math.min(b,x))end
local function smooth(x)x=clamp(x,0,1);return x*x*(3-2*x)end
local function bounds(im,y0,y1,threshold)
 local l,r,t,b=W,-1,H,-1
 for y=y0,y1 do for x=0,im.width-1 do if pc.rgbaA(im:getPixel(x,y))>threshold then l=math.min(l,x);r=math.max(r,x);t=math.min(t,y);b=math.max(b,y) end end end
 assert(r>=l,'Empty rig part');return {x=l,y=t,w=r-l+1,h=b-t+1}
end
local function contains(poly,x,y)
 local inside=false;local j=#poly
 for i=1,#poly do local a,b=poly[i],poly[j]
  if ((a[2]>y)~=(b[2]>y)) and x<(b[1]-a[1])*(y-a[2])/(b[2]-a[2])+a[1] then inside=not inside end
  j=i
 end
 return inside
end
local base=Image{fromFile=pack..'/rig/'..id..'-base.png'}
local raw=Image{fromFile=pack..'/rig/cleanplates-raw.png'}
local index=1;for i,name in ipairs(ids) do if name==id then index=i end end
local x0=math.floor(((index-1)%4)*raw.width/4)
local y0=math.floor(math.floor((index-1)/4)*raw.height/2)
local cw=math.floor(((index-1)%4+1)*raw.width/4)-x0
local ch=math.floor((math.floor((index-1)/4)+1)*raw.height/2)-y0
local cell=Image(raw,Rectangle(x0,y0,cw,ch))
local box=bounds(cell,0,ch-1,40)
local head=bounds(cell,box.y+math.floor(box.h*.18),box.y+math.floor(box.h*.36),40)
local baseHead=bounds(base,87,155,40)
local resized=Image(cell,Rectangle(box.x,box.y,box.w,box.h));local scale=370/box.h
resized:resize(math.floor(box.w*scale+.5),370)
local body=Image(W,H,ColorMode.RGB)
body:drawImage(resized,Point(math.floor(baseHead.x+baseHead.w/2-(head.x+head.w/2-box.x)*scale+.5),20),255,BlendMode.SRC)
local uncutBody=body:clone()
for y=c.cut,H-1 do for x=0,W-1 do body:putPixel(x,y,0) end end
body:saveAs(pack..'/rig/'..id..'-body.png')
local function arm(config)
 local result=Image(W,H,ColorMode.RGB)
 local function core(x,y)
  if x<0 or x>=W or y<0 or y>=H then return false end
  local color=base:getPixel(x,y)
  return pc.rgbaA(color)>40 and pc.rgbaR(color)>170 and pc.rgbaG(color)>138 and pc.rgbaB(color)>110
 end
 for y=180,c.cut do for x=0,W-1 do if contains(config.poly,x+.5,y+.5) then
  local keep=core(x,y)
  if not keep then for yy=-2,2 do for xx=-2,2 do if core(x+xx,y+yy) then keep=true end end end end
  if keep then result:putPixel(x,y,base:getPixel(x,y)) end
 end end end
 return {image=result,pivot=config.pivot,wrist=config.wrist}
end
local near=arm(c)
local far
if c.other then far=arm(c.other)
else
 local mirrored=math.abs(c.v[1])<.9
 local im=Image(W,H,ColorMode.RGB)
 local offset=c.v[1]>0 and 5 or -5
 for y=0,H-1 do for x=0,W-1 do
  local sx=mirrored and W-1-x or x-offset
  if sx>=0 and sx<W then
   local color=near.image:getPixel(sx,y)
   if pc.rgbaA(color)>0 then im:putPixel(x,y,pc.rgba(math.floor(pc.rgbaR(color)*.96+.5),math.floor(pc.rgbaG(color)*.96+.5),math.floor(pc.rgbaB(color)*.96+.5),pc.rgbaA(color))) end
  end
 end end
 far={image=im,pivot={mirrored and W-1-near.pivot[1] or near.pivot[1]+offset,near.pivot[2]},wrist={mirrored and W-1-near.wrist[1] or near.wrist[1]+offset,near.wrist[2]}}
end
if id=='front_left' then
 local im=Image(W,H,ColorMode.RGB);im:drawImage(far.image,Point(22,0),255,BlendMode.SRC);far.image=im
 far.pivot[1]=far.pivot[1]+22;far.wrist[1]=far.wrist[1]+22
end
near.image:saveAs(pack..'/rig/'..id..'-arm-near.png');far.image:saveAs(pack..'/rig/'..id..'-arm-far.png')
local cut=c.cut-5
-- Reuse the approved straight-leg artwork. The new Image 2 contact poses are
-- useful motion references but their diagonal knees are unsuitable rest rigs.
local prior=Sprite{fromFile=root..'/art/characters/xiaomian/walk-native-v1/'..id..'.aseprite'}
local legs,footBox,legTop={},{},{}
for i=1,2 do
 local im=Image(1122,1402,ColorMode.RGB)
 local cel=prior.layers[i]:cel(1);im:drawImage(cel.image,cel.position)
 im:resize(W,H);legs[i]=im
 local box=bounds(im,0,H-1,40);legTop[i]=box.y
 footBox[i]=bounds(im,math.max(box.y,box.y+box.h-27),box.y+box.h-1,40)
 legs[i]:saveAs(pack..'/rig/'..id..'-leg-'..i..'.png')
end
prior:close()
local function skinCenter(im,y0,y1)
 local sum,count=0,0
 for y=math.max(0,y0),math.min(H-1,y1) do for x=0,W-1 do
  local color=im:getPixel(x,y);local r,g,b=pc.rgbaR(color),pc.rgbaG(color),pc.rgbaB(color)
  if pc.rgbaA(color)>100 and r>210 and r-g>15 and r-g>(g-b)*1.2 then sum=sum+x;count=count+1 end
 end end
 return count>0 and sum/count or nil
end
local newHip=skinCenter(uncutBody,c.cut+2,c.cut+25)
local hipA=skinCenter(legs[1],legTop[1],legTop[1]+24)
local hipB=skinCenter(legs[2],legTop[2],legTop[2]+24)
local shift=newHip and hipA and hipB and math.floor(clamp((hipA+hipB)/2-newHip,-26,26)+.5) or 0
local bodyBox=bounds(body,0,H-1,40)
-- Native pixels are enlarged to match the approved expression height. Keep
-- enough side padding for that uniform mapping and the slight torso lean.
shift=clamp(shift,11-bodyBox.x,W-12-(bodyBox.x+bodyBox.w-1))
local caps=Image(W,H,ColorMode.RGB)
for _,part in ipairs({near,far}) do
 for y=math.max(0,part.pivot[2]-11),math.min(H-1,part.pivot[2]+11) do
  for x=math.max(0,part.pivot[1]-11),math.min(W-1,part.pivot[1]+11) do
   if (x-part.pivot[1])^2+(y-part.pivot[2])^2<121 then caps:putPixel(x,y,body:getPixel(x,y)) end
  end
 end
end
local function foot(phase)
 local amplitude=math.abs(c.v[1])>.9 and 24 or (math.abs(c.v[1])>.1 and 10 or 8)
 phase=phase%1
 if phase<.6 then return amplitude-2*amplitude*phase/.6,0 end
 local t=(phase-.6)/.4
 return -amplitude+2*amplitude*smooth(t),math.sin(math.pi*t)*13
end
local function legPose(i,phase,weight,bob)
 local primary=c.v[1]>0 and 2 or 1
 local stride,lift=foot(phase+(i==primary and 0 or .5))
 stride=stride*weight;lift=lift*weight
 local lateral=math.abs(c.v[1])>.1 and math.abs(c.v[1])<.9 and 17 or 12
 local targetX=160+(i==1 and -lateral or lateral)*math.abs(c.v[2])+c.v[1]*stride
 local targetBottom=389+c.v[2]*stride-lift
 local b=footBox[i]
 local dx=targetX-(b.x+b.w/2)
 local dy=targetBottom-(b.y+b.h-1)
 local ankle=b.y+b.h-25
 local targetAnkle=ankle+dy
 local top=c.cut-3-bob
 local sourceTop=legTop[i]
 local out=Image(W,H,ColorMode.RGB)
 for y=math.max(0,math.floor(top)),H-1 do
  local sy,t
  if y<targetAnkle then t=(y-top)/(targetAnkle-top);sy=sourceTop+t*(ankle-sourceTop) else t=1;sy=y-dy end
  sy=math.floor(sy+.5)
  local knee=math.sin(math.pi*clamp(t,0,1))*lift*.14*c.v[1]
  if sy>=sourceTop and sy<H then for x=0,W-1 do
   local sx=math.floor(x-dx*t-knee+.5)
   if sx>=0 and sx<W then out:putPixel(x,y,legs[i]:getPixel(sx,sy)) end
  end end
 end
 return out
end
local function transformed(im,px,py,angle,sx,sy,dy)
 local out=Image(W,H,ColorMode.RGB)
 local co,si=math.cos(angle),math.sin(angle)
 for y=0,H-1 do for x=0,W-1 do
  local rx=x-px;local ry=y-py-dy
  local ax=math.floor(px+(rx*co+ry*si)/sx+.5)
  local ay=math.floor(py+(-rx*si+ry*co)/sy+.5)
  if ax>=0 and ax<W and ay>=0 and ay<H then out:putPixel(x,y,im:getPixel(ax,ay)) end
 end end
 return out
end
local function armPose(part,phase,weight,bob)
 local swing=math.cos(phase*math.pi*2)
 local vx=c.v[1]
 local sourceAngle=math.atan(part.wrist[1]-part.pivot[1],part.wrist[2]-part.pivot[2])
 local targetAngle
 local sx,sy=1,1
 if math.abs(vx)<.1 then
  targetAngle=sourceAngle+math.rad(3)*swing*weight
  local toward=(1-swing)*.5*weight
  sx=1+.10*toward;sy=1-.18*toward
 else targetAngle=-vx*math.rad(28)*swing*weight end
 return transformed(part.image,part.pivot[1],part.pivot[2],sourceAngle-targetAngle,sx,sy,-bob)
end
local native=Sprite(W,H,ColorMode.RGB)
local layer1=native.layers[1];layer1.name='01 Image2 far arm'
local layer2=native:newLayer();layer2.name='02 Image2 left leg'
local layer3=native:newLayer();layer3.name='03 Image2 right leg'
local layer4=native:newLayer();layer4.name='04 Image2 torso head hair with weight shift'
local frontArm=native:newLayer();frontArm.name='05 Far arm while moving toward viewer'
local layer5=native:newLayer();layer5.name='05 Image2 near arm'
local layer6=native:newLayer();layer6.name='06 Shoulder overlap'
local loop=Sprite(W,H,ColorMode.RGB)
local loopAtlas=Image(W*8,H*4,ColorMode.RGB)
local transitions=Image(W*8,H*3,ColorMode.RGB)
local contact=Image(W*8,H*2,ColorMode.RGB);contact:clear(pc.rgba(246,242,235,255))
local first,loopFirst,last
for f=1,56 do
 local phase,weight,stage,slot
 if f<=12 then phase=0;weight=smooth((f-1)/11);stage='enter';slot=f-1
 elseif f<=44 then phase=(f-13)/32;weight=1;stage='loop';slot=f-13
 else phase=0;weight=1-smooth((f-45)/11);stage='exit';slot=f-45 end
 local bob=(1-math.cos(phase*math.pi*4))*1.1*weight
 local tilt=math.sin(phase*math.pi*2)*.006*weight
 if f>1 then native:newEmptyFrame() end
 native.frames[f].duration=MS/1000
 local farImage=armPose(far,phase+.5,weight,bob)
 -- In the straight front view both sleeves and hands stay in front of the
 -- torso/hair plate. A depth swap here hides a whole arm for half the cycle.
 local farInFront=id=='front' or (c.v[2]>0 and math.cos((phase+.5)*math.pi*2)<0)
 native:newCel(farInFront and frontArm or layer1,f,farImage,Point(shift,0))
 native:newCel(layer2,f,legPose(1,phase,weight,bob),Point(0,0))
 native:newCel(layer3,f,legPose(2,phase,weight,bob),Point(0,0))
 native:newCel(layer4,f,transformed(body,160,c.cut,tilt,1,1,-bob),Point(shift,0))
 native:newCel(layer5,f,armPose(near,phase,weight,bob),Point(shift,0))
 native:newCel(layer6,f,transformed(caps,160,c.cut,tilt,1,1,-bob),Point(shift,0))
 local image=Image(W,H,ColorMode.RGB);image:drawSprite(native,f)
 if f==1 then first=image:clone();first:saveAs(pack..'/rig/'..id..'-neutral.png') end
 if f==13 then loopFirst=image:clone() end
 if f==45 then assert(image:isEqual(loopFirst),'Loop/exit mismatch') end
 if f==56 then last=image:clone() end
 if stage=='loop' then
  loopAtlas:drawImage(image,Point((slot%8)*W,math.floor(slot/8)*H),255,BlendMode.SRC)
  if slot>0 then loop:newEmptyFrame() end
  loop.frames[slot+1].duration=MS/1000;loop:newCel(loop.layers[1],slot+1,image,Point(0,0))
  image:saveAs(pack..'/frames/'..id..'/'..string.format('%02d',slot)..'.png')
  if slot%2==0 then contact:drawImage(image,Point(((slot/2)%8)*W,math.floor(slot/16)*H)) end
 else
  local dest=stage=='enter' and slot or slot+12
  transitions:drawImage(image,Point((dest%8)*W,math.floor(dest/8)*H),255,BlendMode.SRC)
  image:saveAs(pack..'/frames/'..id..'/'..stage..'-'..string.format('%02d',slot)..'.png')
 end
end
assert(first:isEqual(last),'Neutral endpoints differ')
local entry=Image(W,H,ColorMode.RGB);entry:drawSprite(native,12);assert(entry:isEqual(loopFirst),'Entry/loop mismatch')
native:newTag(1,12).name='enter_'..id
native:newTag(13,44).name='walk_'..id
native:newTag(45,56).name='exit_'..id
local anchor=native:newSlice(0,0,W,H);anchor.name='foot_anchor';anchor.pivot=Point(160,389)
native:saveAs(root..'/art/characters/xiaomian/walk-image2-v2/'..id..'.aseprite')
native:saveAs(pack..'/preview/episode_'..id..'.webp')
loop:saveAs(pack..'/preview/walk_'..id..'.webp')
loopAtlas:saveAs(pack..'/atlases/walk_'..id..'.png')
transitions:saveAs(pack..'/atlases/transitions_'..id..'.png')
contact:saveAs(pack..'/review/'..id..'-rig-frames.png')
print('PASS '..id..': Image2 art, 7 native layers, 32 loop frames, 24 matching transitions, hip registration '..shift)
