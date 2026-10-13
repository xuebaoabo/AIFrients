local image=Image{fromFile=assert(app.params["source"])}
assert(image.width==1536 and image.height==1024)
local folder=assert(app.params["out"])
for row=0,1 do for col=0,3 do
 local tile=Image(image,Rectangle(col*384,row*512,384,512))
 tile:saveAs(folder.."/cell-"..(row*4+col)..".png")
end end
print("Eight static direction cells extracted without resampling")
