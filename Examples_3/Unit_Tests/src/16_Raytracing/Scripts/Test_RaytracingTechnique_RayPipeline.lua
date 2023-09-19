loader.SetRaytracingTechnique(1) -- Raytracing using ray pipeline technique
loader.SetCounter(10)

local selectedAPIIndex = 0
if loader.GetSelectAPI ~= nil then
	selectedAPIIndex = loader.GetSelectAPI()
end
loader.SetScreenshotName("API" .. selectedAPIIndex .. "_" .. "RayPipeline")
loader.TakeScreenshotOnEdited()
