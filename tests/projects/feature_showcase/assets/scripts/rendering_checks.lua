local area = require("scripts.area")
local checks = require("scripts.checks")

local function camera()
  local near = checks.near
  local entity = Scene.find("camera")
  local lens = entity.Camera
  local size = Ui.screen_size()
  checks.is("Ui.screen_size", size.x >= 1 and size.y >= 1)
  local ray = lens:screen_to_ray(size / 2)
  near("Camera:screen_to_ray", ray.direction, entity.Transform:forward())
  near("Camera:screen_to_ray", ray.origin,
       entity.Transform.position + ray.direction * lens.near, 0.01)
  local point = lens:screen_to_ray(size * 0.25)
  near("Camera:world_to_screen",
       lens:world_to_screen(point.origin + point.direction * 5), size * 0.25,
       0.5)
  local behind = entity.Transform.position - entity.Transform:forward()
  checks.equal("Camera:world_to_screen", lens:world_to_screen(behind), nil)
end

-- Fields of components can be read, changed, and only have valid values.
local function fields()
  local light = Scene.find("lamp").PointLight
  local before = light.intensity
  light.intensity = 5
  checks.equal("Entity:get", light.intensity, 5)
  light.intensity = before
  checks.fails("Entity:get", function() light.intensity = -1 end, "intensity")
  checks.fails("Entity:get", function() light.intensty = 1 end, "intensity")
end

-- A mesh that was made in the editor, for one frame.
local function made_mesh()
  local ring = Scene.create("ring")
  ring.Transform.position = Vec3(0, 3, 0)
  ring:add("MeshRenderer", { mesh = "meshes/ring" })
  checks.is("Entity:add", ring.MeshRenderer.mesh ~= nil)
  area.frame()
  ring:destroy()
end

return area.new(function()
  camera()
  made_mesh()
  fields()
end)
