loader.SetRenderingMode(2)
loader.SetMultithreadedCPUUpdate(0)
loader.SetEnablePaniniProjection(0)
loader.SetCounter(5)

local selectedAPIIndex = 0
if loader.GetSelectAPI ~= nil then
	selectedAPIIndex = loader.GetSelectAPI()
end
loader.SetScreenshotName("API" .. selectedAPIIndex .. "_" .. "GPUupdate")
loader.TakeScreenshotOnEdited()