loader.SetMaterialType(0)
loader.SetAnimateCamera(1)
loader.SetSkybox(0)
loader.SetEnvironmentLighting(0)
loader.SetCounter(10)

local c = 0
if loader.GetSelectAPI ~= nil then
	c = loader.GetSelectAPI()
end
loader.SetScreenshotName("API" .. c .. "_" .. "Metal")
loader.TakeScreenshotOnEdited()