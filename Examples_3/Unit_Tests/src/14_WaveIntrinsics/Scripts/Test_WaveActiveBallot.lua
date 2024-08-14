loader.SetRenderMode(4)
loader.SetCounter(5)

local selectedAPIIndex = 0
if loader.GetSelectAPI ~= nil then
	selectedAPIIndex = loader.GetSelectAPI()
end

if loader.SetScreenshotName ~= nil then
	loader.SetScreenshotName("API" .. selectedAPIIndex .. "_" .. "WaveActiveBallot")
	loader.TakeScreenshotOnEdited()
end