--loader.SetTransparencyType(4)      -- Not handled on every platform if not supported

math.randomseed( 0 )

-- LIGHT POSITION
x = math.random() + math.random(-10.0, 9.0)
y = math.random() + math.random(-10.0, 9.0)
z = math.random() + math.random(-10.0, 9.0)
loader.SetLightPosition(x, y, z)

loader.SetCounter(5)

local c = 0
if loader.GetSelectAPI ~= nil then
	c = loader.GetSelectAPI()
end
loader.SetScreenshotName("API" .. c .. "_" .. "AdaptiveOIT")
loader.TakeScreenshotOnEdited()