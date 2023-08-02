loader.SetShadowType(2) -- SDF

loader.SetAutomaticSunMovement((loader.GetAutomaticSunMovement()+1) % 2)

math.randomseed( 0 )
loader.SetLightSourceAngle(math.random() + math.random(0.0, 3.0))
--loader.SetDisplaybakedSDFmeshdataonthescreen((loader.GetDisplaybakedSDFmeshdataonthescreen()+1) % 2)

loader.SetCounter(5)

local selectedAPIIndex = 0
if loader.GetSelectAPI ~= nil then
	selectedAPIIndex = loader.GetSelectAPI()
end
loader.SetScreenshotName("API" .. selectedAPIIndex .. "_" .. "SDF")
loader.TakeScreenshotOnEdited()