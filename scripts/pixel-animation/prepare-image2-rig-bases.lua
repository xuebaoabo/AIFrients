local root=assert(app.params.root)
local pack=root..'/output/character-resources/xiaomian_chibi_walk_image2_v2'
local ids={'front','front_left','left','back_left','back','back_right','right','front_right'}
local chosen={1,2,2,2,1,2,2,3}
local atlas=Image(1280,800,ColorMode.RGB)
local contact=Image(1280,800,ColorMode.RGB);contact:clear(app.pixelColor.rgba(246,242,235,255))
for i,id in ipairs(ids) do
 local im=Image{fromFile=pack..'/keys/'..id..'/'..string.format('%02d',chosen[i])..'.png'}
 im:saveAs(pack..'/rig/'..id..'-base.png')
 atlas:drawImage(im,Point(((i-1)%4)*320,math.floor((i-1)/4)*400),255,BlendMode.SRC)
 contact:drawImage(im,Point(((i-1)%4)*320,math.floor((i-1)/4)*400))
end
atlas:saveAs(pack..'/rig/bases.png')
contact:saveAs(pack..'/review/rig-bases.png')
