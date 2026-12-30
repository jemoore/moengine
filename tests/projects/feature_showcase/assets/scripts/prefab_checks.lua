local area = require("scripts.area")
local checks = require("scripts.checks")
local shared = require("scripts.shared")

return area.new(function(self)
  local is, near = checks.is, checks.near

  -- The tower has three crates, which are prefabs too. In the scene, one is
  -- removed and one is turned.
  local tower = Scene.find("tower")
  checks.equal("Scene.find", #tower:children(), 2)
  local turned = tower:children()[2]
  near("Scene.find", turned.Transform.euler, Vec3(0, 30, 0), 0.01)
  is("Scene.find", turned.MeshRenderer.mesh ~= nil)

  local ball = Scene.spawn("prefabs/ball", {
    position = Vec3(1, 5, 0), rotation = Quat.from_euler(0, 90, 0),
    scale = Vec3(2, 2, 2), name = "spawned", properties = { label = "mine" },
  })
  is("Scene.spawn", ball:is_valid() and ball:parent() == nil)
  checks.equal("Scene.spawn", ball.name, "spawned")
  near("Scene.spawn", ball.Transform.position, Vec3(1, 5, 0))
  near("Scene.spawn", ball.Transform.scale, Vec3(2, 2, 2))
  near("Scene.spawn", ball.Transform.euler, Vec3(0, 90, 0), 0.01)
  self:wait_steps(5)
  is("Scene.spawn", ball.Transform.position.y < 5)
  checks.equal("Scene.spawn", ball:script("probe").label, "mine")

  local small = Scene.spawn("prefabs/crate", { parent = self.entity })
  checks.equal("Scene.spawn", small:parent(), self.entity)
  small:destroy()

  shared.events = {}
  ball:destroy()
  area.frame()
  checks.equal("on_destroy", shared.events.on_destroy, "mine")

  -- Many at once, which end again.
  local balls = {}
  for i = 1, 50 do
    balls[i] = Scene.spawn("prefabs/ball", {
      position = Vec3(i % 5 - 2, 3 + i // 5, i % 3 - 1),
    })
  end
  self:wait_steps(60)
  for _, each in ipairs(balls) do each:destroy() end
  area.frame()
  is("Entity:destroy", not balls[1]:is_valid() and not balls[50]:is_valid())
end)
