-- Keeps the camera behind the marble.
local Follow = {
  properties = {
    offset = { type = "vec3", default = Vec3(0, 6, 9), doc = "From the marble." },
    lag = { type = "float", default = 0.12, doc = "In seconds." },
  },
}

function Follow:on_start()
  self.target = Scene.find("ball")
  self.place = self.target.Transform.position
  self:look()
end

function Follow:look()
  local transform = self.entity.Transform
  transform.position = self.place + self.offset
  transform:look_at(self.place + Vec3(0, 0.5, -2))
end

function Follow:on_update(delta)
  local goal = self.target.Transform.position
  -- It does not follow into the depth.
  goal = Vec3(goal.x, math.max(goal.y, self.place.y - 30 * delta, -3), goal.z)
  self.place = self.place:lerp(goal, 1 - math.exp(-delta / self.lag))
  self:look()
end

return Follow
