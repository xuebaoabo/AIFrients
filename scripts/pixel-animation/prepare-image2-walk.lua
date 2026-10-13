local root=assert(app.params.root)
local id=assert(app.params.id)
local pack=root..'/output/character-resources/xiaomian_chibi_walk_image2_v2'
local sheet=Image{fromFile=pack..'/source/'..id..'-keys-8.png'}
local pc=app.pixelColor
local W,H=320,400
local cells,boxes={},{}
local function bounds(im,ya,yb)
 local l,r,t,b=im.width,-1,im.height,-1
 for y=ya,yb do for x=0,im.width-1 do
  if pc.rgbaA(im:getPixel(x,y))>=40 then
   l=math.min(l,x);r=math.max(r,x);t=math.min(t,y);b=math.max(b,y)
  end
 end end
 assert(r>=l,'Empty image cell')
 return {x=l,y=t,w=r-l+1,h=b-t+1}
end
local headCenter={}
for f=0,7 do
 local x0=math.floor((f%4)*sheet.width/4)
 local x1=math.floor(((f%4)+1)*sheet.width/4)
 local y0=math.floor(math.floor(f/4)*sheet.height/2)
 local y1=math.floor((math.floor(f/4)+1)*sheet.height/2)
 local cell=Image(sheet,Rectangle(x0,y0,x1-x0,y1-y0))
 local box=bounds(cell,0,cell.height-1)
 local head=bounds(cell,box.y+math.floor(box.h*.18),box.y+math.floor(box.h*.36))
 cells[f+1]=cell;boxes[f+1]=box;headCenter[f+1]=head.x+head.w/2
end
local first=boxes[1]
local feet=bounds(cells[1],first.y+math.floor(first.h*.85),first.y+first.h-1)
local referenceHead=(headCenter[1]-(feet.x+feet.w/2))*370/first.h+160
local contact=Image(4*W,2*H,ColorMode.RGB)
contact:clear(pc.rgba(246,242,235,255))
for f=0,7 do
 local box=boxes[f+1]
 local factor=370/box.h
 local cell=cells[f+1]
 local scaled=Image(cell,Rectangle(box.x,box.y,box.w,box.h))
 scaled:resize(math.floor(box.w*factor+.5),370)
 local left=math.floor(referenceHead-(headCenter[f+1]-box.x)*factor+.5)
 assert(left>=0 and left+scaled.width<=W,'Normalized character clips canvas')
 local out=Image(W,H,ColorMode.RGB)
 out:drawImage(scaled,Point(left,20),255,BlendMode.SRC)
 out:saveAs(pack..'/keys/'..id..'/'..string.format('%02d',f)..'.png')
 contact:drawImage(out,Point((f%4)*W,math.floor(f/4)*H))
end
contact:saveAs(pack..'/review/'..id..'-keys.png')
local neutral=Image{fromFile=root..'/output/character-resources/xiaomian_chibi_walk_native_v1/stances/'..id..'.png'}
neutral:resize(W,H)
neutral:saveAs(pack..'/keys/'..id..'/neutral.png')
print('Prepared eight full-body Image 2 keys: '..id)
