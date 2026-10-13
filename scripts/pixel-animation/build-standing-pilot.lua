-- Native Aseprite authoring for the standing/blink pilot.
-- Only eye windows change. All other source pixels and all cel positions are fixed.
local sourcePath = assert(app.params["source"], "source is required")
local out = assert(app.params["out"], "out is required")
local projectPath = app.params["project"]
local source = Image{fromFile=sourcePath}
assert(source.width == 1122 and source.height == 1402)
local rgba, red, green, blue, alpha = app.pixelColor.rgba, app.pixelColor.rgbaR,
  app.pixelColor.rgbaG, app.pixelColor.rgbaB, app.pixelColor.rgbaA
local function clamp(v, lo, hi) return math.max(lo, math.min(hi, v)) end
local function mix(a,b,t) return a+(b-a)*t end
local function colorMix(a,b,t)
  return rgba(math.floor(mix(red(a),red(b),t)+0.5), math.floor(mix(green(a),green(b),t)+0.5),
    math.floor(mix(blue(a),blue(b),t)+0.5), alpha(a))
end
local function curve(points,x)
  if x<=points[1][1] then return points[1][2] end
  for i=2,#points do
    if x<=points[i][1] then
      local a,b=points[i-1],points[i]
      local t=(x-a[1])/(b[1]-a[1])
      local before=points[math.max(1,i-2)][2]
      local after=points[math.min(#points,i+1)][2]
      return 0.5*((2*a[2])+(-before+b[2])*t+(2*before-5*a[2]+4*b[2]-after)*t*t+(-before+3*a[2]-3*b[2]+after)*t*t*t)
    end
  end
  return points[#points][2]
end
local eyes = {
  {name="LEFT_EYE", x=378,y=438,w=140,h=127,
   top={{385,484},{395,472},{412,458},{433,447},{453,447},{473,452},{493,464},{505,480},{513,494},{517,506}},
   bottom={{385,509},{395,522},{412,539},{433,548},{453,552},{473,551},{493,547},{506,539},{513,527},{517,515}},
   upper={{389,487},{402,472},{421,461},{444,453},{466,455},{488,465},{503,482}},
   lower={{389,512},{402,531},{421,544},{444,548},{466,545},{488,534},{503,518}},
   closed={{389,505},{402,511},{421,517},{444,519},{466,514},{488,505},{503,494}},
   innerSkin=source:getPixel(515,500), outerSkin=source:getPixel(430,555),
   lashSide=-1, edge=389},
  {name="RIGHT_EYE",x=590,y=400,w=140,h=135,
   top={{598,436},{609,423},{628,413},{650,409},{674,411},{697,420},{716,438},{722,452}},
   bottom={{598,489},{609,508},{628,523},{650,527},{674,522},{697,506},{716,483},{722,460}},
   upper={{601,448},{613,435},{631,426},{652,421},{673,423},{695,432},{711,447}},
   lower={{601,482},{613,502},{631,515},{652,519},{673,511},{695,494},{711,473}},
   closed={{601,476},{613,482},{631,486},{652,486},{673,480},{695,469},{711,457}},
   innerSkin=source:getPixel(590,499), outerSkin=source:getPixel(710,495),
   lashSide=1, edge=711}
}
local function originalPatch(e) return Image(source,Rectangle(e.x,e.y,e.w,e.h)) end
local function makePatch(e,phase)
  local patch=originalPatch(e)
  if phase==0 then return patch end
  local p=phase/12
  for x=math.ceil(e.top[1][1]),math.floor(e.top[#e.top][1]) do
    local top,bottom=curve(e.top,x),curve(e.bottom,x)
    local u=clamp((x-e.upper[1][1])/(e.upper[#e.upper][1]-e.upper[1][1]),0,1)
    local inward=e.lashSide==-1 and u or 1-u
    local skin=colorMix(e.outerSkin,e.innerSkin,0.3+0.7*inward)
    local shut=curve(e.closed,x)
    local lid=mix(curve(e.upper,x),shut,p)
    local lower=mix(curve(e.lower,x),shut,p^4)
    for y=math.floor(top),math.ceil(bottom) do
      local original=source:getPixel(x,y)
      local boundary=math.min(y-top,bottom-y)
      local edgeBlend=clamp(boundary/3,0,1)
      local aperture=(x>=e.upper[1][1] and x<=e.upper[#e.upper][1] and y>lid+4 and y<lower-1 and phase<12)
      local painted=original
      if not aperture then
        -- Skin sampled from this same face; preserve the source alpha at every pixel.
        local skinAt=rgba(red(skin),green(skin),blue(skin),alpha(original))
        painted=colorMix(original,skinAt,edgeBlend)
      end
      if x>=e.upper[1][1] and x<=e.upper[#e.upper][1] then
        local thickness=mix(5.5,3,p)
        local d=math.abs(y-lid)
        if d<thickness then
          local ink=rgba(114,75,59,alpha(original))
          painted=colorMix(painted,ink,clamp((thickness-d)/1.5,0,1))
        elseif y>lid-thickness-3 and y<lid-thickness then
          local shade=rgba(215,155,130,alpha(original))
          painted=colorMix(painted,shade,0.30*edgeBlend)
        end
      end
      patch:putPixel(x-e.x,y-e.y,painted)
    end
  end
  -- Small outer lashes follow the lid, keeping their origin on the same eye.
  for branch=0,1 do
    local x0=e.edge+e.lashSide*(4+branch*5)
    local y0=mix(curve(e.upper,e.edge),curve(e.closed,e.edge),p)+branch*5
    for t=0,7 do
      local x=math.floor(x0+e.lashSide*t*0.7)
      local y=math.floor(y0-t*0.45)
      for dy=-1,1 do
        if x>=e.x and x<e.x+e.w and y+dy>=e.y and y+dy<e.y+e.h then
          local a=alpha(source:getPixel(x,y+dy))
          patch:putPixel(x-e.x,y+dy-e.y,rgba(114,75,59,a))
        end
      end
    end
  end
  return patch
end

local patches={{},{}}
local base=source:clone()
for i,e in ipairs(eyes) do
  for y=e.y,e.y+e.h-1 do for x=e.x,e.x+e.w-1 do base:putPixel(x,y,0) end end
  for phase=0,12 do patches[i][phase]=makePatch(e,phase) end
end
base:saveAs(out.."/body-fixed.png")
local atlas=Image(280*13,135,ColorMode.RGB)
for phase=0,12 do
  for i,e in ipairs(eyes) do
    atlas:drawImage(patches[i][phase],Point(phase*280+(i-1)*140,0),255,BlendMode.SRC)
  end
end
atlas:saveAs(out.."/eyes.png")

local function render(phase)
  local image=base:clone()
  for i,e in ipairs(eyes) do image:drawImage(patches[i][phase],Point(e.x,e.y),255,BlendMode.SRC) end
  return image
end
assert(render(0):isEqual(source),"Eye separation changed the open pose")
for _,phase in ipairs({0,3,6,9,12}) do
  Image(render(phase),Rectangle(360,360,390,260)):saveAs(out.."/face-"..phase..".png")
end
render(12):saveAs(out.."/closed.png")

if projectPath then
  local sprite=Sprite(source.width,source.height,ColorMode.RGB)
  local reference=sprite.layers[1]
  reference.name="REFERENCE_LOCKED"
  sprite:newCel(reference,1,source,Point(0,0))
  reference.isVisible=false
  reference.isEditable=false
  reference.isContinuous=true
  local body=sprite:newLayer()
  body.name="01_BODY_FIXED"
  body.isContinuous=true
  sprite:newCel(body,1,base,Point(0,0))
  local layers={sprite:newLayer(),sprite:newLayer()}
  for i,e in ipairs(eyes) do
    layers[i].name="0"..(i+1).."_"..e.name
    layers[i].isContinuous=false
    sprite:newCel(layers[i],1,patches[i][0],Point(e.x,e.y))
  end
  local timeline={}
  local function add(phase,ms)
    timeline[#timeline+1]={phase=phase,ms=ms}
  end
  local function blink()
    for phase=1,11 do add(phase,10) end
    add(12,70)
    for phase=11,1,-1 do add(phase,16) end
  end
  -- 36 seconds of held standing, with uneven intervals and one double blink.
  local starts={2800,7600,13100,18900,19750,26700,34400}
  local cursor=0
  local blinkTags={}
  for index,start in ipairs(starts) do
    add(0,start-cursor)
    local first=#timeline+1
    blink()
    blinkTags[#blinkTags+1]={first=first,last=#timeline,name="blink_"..index}
    cursor=start+356
  end
  add(0,36000-cursor)
  for f,item in ipairs(timeline) do
    if f>1 then sprite:newFrame() end
    sprite.frames[f].duration=item.ms/1000
    for i,e in ipairs(eyes) do
      sprite:newCel(layers[i],f,patches[i][item.phase],Point(e.x,e.y))
    end
  end
  body.isEditable=false
  sprite:newTag(1,#timeline).name="standing_companion_36s"
  -- Include the following open-eye hold so each reusable tag returns to standing.
  for _,t in ipairs(blinkTags) do sprite:newTag(t.first,t.last+1).name=t.name end
  local anchor=sprite:newSlice(0,0,source.width,source.height)
  anchor.name="canvas_anchor"
  anchor.pivot=Point(561,1401)
  anchor.data="Fixed canvas origin; keep all cel coordinates unchanged."
  local foot=sprite:newSlice(0,0,source.width,source.height)
  foot.name="foot_anchor"
  foot.pivot=Point(561,1366)
  foot.data="Shared runtime foot anchor for cream_knit_chibi_pixel_v1."
  sprite:saveAs(projectPath)
  local fixedId=body:cel(1).image.id
  local linked=true
  for f=2,#timeline do if body:cel(f).image.id~=fixedId then linked=false end end
  local manifest=assert(io.open(out.."/timeline.json","w"))
  manifest:write('{"canvas":{"width":1122,"height":1402},"pivot":{"x":561,"y":1366},"canvasOrigin":{"x":561,"y":1401},"cycleMs":36000,"blinkMs":356,"phases":13,"bodyCelsLinked":'..tostring(linked)..',"eyes":[')
  for i,e in ipairs(eyes) do
    if i>1 then manifest:write(',') end
    manifest:write(string.format('{"name":"%s","x":%d,"y":%d,"w":%d,"h":%d,"atlasOffsetX":%d}',e.name,e.x,e.y,e.w,e.h,(i-1)*140))
  end
  manifest:write('],"frames":[')
  local total=0
  for f,item in ipairs(timeline) do
    if f>1 then manifest:write(',') end
    manifest:write(string.format('{"phase":%d,"duration":%d}',item.phase,item.ms))
    total=total+item.ms
  end
  manifest:write(']}')
  manifest:close()
  assert(total==36000)
  print("PASS: "..#timeline.." frames, "..total.." ms; shared fixed body: "..tostring(linked))
end
print("Eye plates exported; open pose exactly matches the reference")
