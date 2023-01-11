loader.SetTransparencyType(0)
loader.SetSortObjects((loader.GetSortObjects()+1) % 2)
loader.SetSortParticles((loader.GetSortParticles()+1) % 2)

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
loader.SetScreenshotName("API" .. c .. "_" .. "AlphaBlend")
loader.TakeScreenshotOnEdited()