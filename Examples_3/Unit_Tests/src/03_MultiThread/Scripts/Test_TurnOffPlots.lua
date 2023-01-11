loader.SetShowthreadsplot(0)

local c = 0
if loader.GetSelectAPI ~= nil then
	c = loader.GetSelectAPI()
end
loader.SetScreenshotName("API" .. c .. "_" .. "TurnOffPlots")
loader.TakeScreenshotOnEdited()