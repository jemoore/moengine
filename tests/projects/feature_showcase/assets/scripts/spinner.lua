-- Turns an entity.
local Spinner = {
  properties = {
    speed = { type = "float", default = 90, min = 0, max = 720,
              doc = "In degrees per second." },
  },
}

function Spinner:on_update(delta)
  self.entity.Transform:rotate(Vec3.up, self.speed * delta)
end

return Spinner
