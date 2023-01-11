loader.SetMSAA(1) -- 2 Samples
loader.MSAAOnEdited()
loader.SetCounter(2)

local c = 0
if loader.GetSelectAPI ~= nil then
	c = loader.GetSelectAPI()
end
loader.SetScreenshotName("API" .. c .. "_" .. "MSAA2")
loader.TakeScreenshotOnEdited()