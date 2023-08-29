function random_range(min, max)
    return min + math.random() * (max - min)
end

loader.SetShadowType(3) -- VSM
math.randomseed( 1 )
sun_control_x = random_range(-3.0, 3.0)
sun_control_y = random_range(-3.0, 3.0)

loader.SetSunControl(sun_control_x, sun_control_y)
loader.SetMinVariance(random_range(0.0002, 1.0))

bleeding_reduction_low = random_range(0.0001, 0.9)
bleeding_reduction_high = random_range(bleeding_reduction_low, 1.0)

loader.SetVSMBleedingReduction(bleeding_reduction_low, bleeding_reduction_high)
loader.SetFinalShadowFactor(random_range(0.75, 1.0))
loader.SetGaussianBlurKernelRadius(math.random(1, 16))
loader.SetGaussianBlurSigma(random_range(0.1, 5.0))
loader.SetCounter(5)

local selectedAPIIndex = 0
if loader.GetSelectAPI ~= nil then
	selectedAPIIndex = loader.GetSelectAPI()
end
loader.SetScreenshotName("API" .. selectedAPIIndex .. "_" .. "VSM")
loader.TakeScreenshotOnEdited()