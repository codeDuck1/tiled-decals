loader.SetMaterialType(2)
loader.SetAnimateCamera(0)
loader.SetCounter(10)

local c = 0
if loader.GetSelectAPI ~= nil then
	c = loader.GetSelectAPI()
end
loader.SetScreenshotName("API" .. c .. "_" .. "Hair")
loader.TakeScreenshotOnEdited()