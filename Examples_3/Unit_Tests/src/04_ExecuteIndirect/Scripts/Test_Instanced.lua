loader.SetRenderingMode(0)
loader.SetMultithreadedCPUUpdate(1)
loader.SetEnablePaniniProjection(1)
loader.SetCounter(5)

local c = 0
if loader.GetSelectAPI ~= nil then
	c = loader.GetSelectAPI()
end
loader.SetScreenshotName("API" .. c .. "_" .. "Instanced")
loader.TakeScreenshotOnEdited()