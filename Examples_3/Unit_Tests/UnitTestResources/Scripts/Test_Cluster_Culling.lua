loader.SetClusterCulling((loader.GetClusterCulling()+1) % 2)
loader.SetCounter(2)

local c = 0
if loader.GetSelectAPI ~= nil then
	c = loader.GetSelectAPI()
end
loader.SetScreenshotName("API" .. c .. "_" .. "ClusterCulling")
loader.TakeScreenshotOnEdited()