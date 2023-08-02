--[[ Use test frame count to set counter, adjust when script is not read after switching --]]
if loader.SizeSelectAPI ~= nil then
	local testingFrameCount = 120
	local apiCount = loader.SizeSelectAPI()
	local selectedAPIIndex = loader.GetSelectAPI()

	local newIndex = (selectedAPIIndex + 1) % apiCount
	if newIndex ~= 0 then
		loader.SetSelectAPI(newIndex)
		loader.SelectAPIOnEdited()
		loader.SetCounter(testingFrameCount / apiCount)
	end

	loader.SetScreenshotName("API" .. selectedAPIIndex)
	loader.TakeScreenshotOnEdited()
end