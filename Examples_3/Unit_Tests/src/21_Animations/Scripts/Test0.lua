loader.RandomizeClipsTimeOnEdited()

loader.SetNumberofRigs(25)

loader.SetDrawPlane(1)

loader.SetShowBindPose(1)

loader.SetDrawAttachedObject(0)

loader.SetDrawPlane(0)

loader.SetEnableThreading(1)

loader.SetAutomateThreading(1)

loader.SetAimIK(1)

loader.SetTwoBoneIK(1)

loader.SetFoottwoboneIK(0.5)

local c = 0
if loader.GetSelectAPI ~= nil then
	c = loader.GetSelectAPI()
end
loader.SetScreenshotName("API" .. c .. "_" .. "Test0")
loader.TakeScreenshotOnEdited()


