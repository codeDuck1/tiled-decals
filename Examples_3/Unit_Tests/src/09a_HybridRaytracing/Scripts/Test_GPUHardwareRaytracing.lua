loader.SetShadowMode(1)
loader.SetCounter(10)

local selectedAPIIndex = 0
if loader.GetSelectAPI ~= nil then
	selectedAPIIndex = loader.GetSelectAPI()
end
loader.SetScreenshotName("API" .. selectedAPIIndex .. "_" .. "GPUHardwareRaytracing")
loader.TakeScreenshotOnEdited()