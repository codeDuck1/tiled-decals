math.randomseed( 0 )

loader.SetCameraHorizontalFoV(math.random() + math.random(30.0, 178.0))
loader.SetPaniniDParameter(math.random())
loader.SetPaniniSParameter(math.random())
loader.SetScreenScale(math.random() + math.random(1.0, 9.0))

loader.SetCounter(5)

local c = 0
if loader.GetSelectAPI ~= nil then
	c = loader.GetSelectAPI()
end
loader.SetScreenshotName("API" .. c .. "_" .. "Test0")
loader.TakeScreenshotOnEdited()