loader.SetMSAA(0) -- MSAA Off
loader.MSAAOnEdited()
loader.SetCounter(2)

local c = 0
if loader.GetSelectAPI ~= nil then
	c = loader.GetSelectAPI()
end
loader.SetScreenshotName("API" .. c .. "_" .. "MSAA0")
loader.TakeScreenshotOnEdited()
