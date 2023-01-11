loader.SetMSAA(2) -- 4 Samples
loader.MSAAOnEdited()
loader.SetCounter(2)

local c = 0
if loader.GetSelectAPI ~= nil then
	c = loader.GetSelectAPI()
end
loader.SetScreenshotName("API" .. c .. "_" .. "MSAA4")
loader.TakeScreenshotOnEdited()