loader.SetRenderingMode(1)
loader.SetMultithreadedCPUUpdate(1)
loader.SetCounter(5)

local c = 0
if loader.GetSelectAPI ~= nil then
	c = loader.GetSelectAPI()
end
loader.SetScreenshotName("API" .. c .. "_" .. "ExcuteIndirect")
loader.TakeScreenshotOnEdited()