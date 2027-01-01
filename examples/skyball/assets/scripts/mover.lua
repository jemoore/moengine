-- Moves a kinematic body there and back, and turns it.
local Mover = {
  properties = {
    way = { type = "vec3", default = Vec3.zero, doc = "From the start to the other end." },
    seconds = { type = "float", default = 3, doc = "For one way." },
    wait = { type = "float", default = 1, doc = "Seconds at each end." },
    turn = { type = "float", default = 0, doc = "Degrees per second around the Y axis." },
  },
}

function Mover:on_start()
  self.start = self.entity.Transform.position
  self.rotation = self.entity.Transform.rotation
  self.time = 0
end

function Mover:on_fixed_update(delta)
  self.time = self.time + delta
  local half = self.seconds + self.wait
  local time = self.time % (2 * half)
  local part = time < half and time or 2 * half - time
  part = math.min(math.max((part - self.wait / 2) / self.seconds, 0), 1)
  part = part * part * (3 - 2 * part)
  self.entity.RigidBody:move_kinematic(
      self.start + self.way * part,
      Quat.from_axis_angle(Vec3.up, self.turn * self.time) * self.rotation)
end

return Mover
