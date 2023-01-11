loader.SetRenderingMode(2)
loader.SetMultithreadedCPUUpdate(0)
loader.SetEnablePaniniProjection(0)
loader.SetCounter(5)

local c = 0
if loader.GetSelectAPI ~= nil then
	c = loader.GetSelectAPI()
end
loader.SetScreenshotName("API" .. c .. "_" .. "GPUupdate")
loader.TakeScreenshotOnEdited()